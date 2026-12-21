/*! @file spatial.c

*  @brief Wavelet tools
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
#include <memory.h>


//TODO: Replace uses of _bswap with SwapInt32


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

#if 0
static void PrescaleRow16s(PIXEL *rowptr, int width, int prescale)
{
	int column;

	// Return now if no prescaling is needed
	if (prescale == 0) return;

	// Start at the first column
	column = 0;


	for (; column < width; column++)
		rowptr[column] = (rowptr[column] >> prescale);
}
#endif
#if 0
static void PrescaleRow8s(PIXEL8S *rowptr, int width, int prescale)
{
	int column;

	// Return now if no prescaling is needed
	if (prescale == 0) return;

	// Start at the first column
	column = 0;


	for (; column < width; column++)
		rowptr[column] = rowptr[column] >> prescale;
}
#endif
#if 0
static void PrescaleLowpassRow16s(PIXEL *input, PIXEL *output, int width)
{

	// Start at the first column
	int column = 0;


	for (; column < width; column++)
	{
		//DAN 9/12/02 Fix for chroma/luma shift
		output[column] = ((input[column]) >> _LOWPASS_PRESCALE) + 1;
	}
}
#endif







#if 1

// Apply the lowpass and highpass horizontal filters to one row
// Original version with the loop unrolled to allow use of prefetched loads
void FilterHorizontalRow16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width)
{
	int last_column = width - 2;
	int32_t sum;
	PIXEL *lowptr = lowpass;
	PIXEL *highptr = highpass;
	int column = 0;
	int highpass_value;
	sum = 0;
	sum +=  5 * input[column + 0];
	sum -= 11 * input[column + 1];
	sum +=  4 * input[column + 2];
	sum +=  4 * input[column + 3];
	sum -=  1 * input[column + 4];
	sum -=  1 * input[column + 5];
	sum += ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);
	highpass_value = SATURATE(sum);
	sum = input[column] + input[column + 1];
	*(lowptr++) = SATURATE(sum);
	*(highptr++) = SATURATE(highpass_value);
	column += 2;
	for (; column < last_column; column += 2)
	{
		sum = input[column] + input[column + 1];
		*(lowptr++) = SATURATE(sum);
		sum = 0;
		sum -= input[column - 2];
		sum -= input[column - 1];
		sum += input[column + 2];
		sum += input[column + 3];
		sum += ROUNDING(sum,8);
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
	sum += ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);
	*(highptr++) = SATURATE(sum);
}

void FilterHorizontalRow16s(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width)
{
	g_cfhd_simd.filter_horizontal_row_16s(input, lowpass, highpass, width);
}

#elif 1

// Apply the lowpass and highpass horizontal filters to one row
// New version that uses shorter shift operations
void FilterHorizontalRow16s(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width)
{
	int column_step = 16;				// Number of input pixels processed per loop iteration
	int last_column = width - 2;		// Column at which right border processing is done

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	int32_t sum;

	// Start at the left end of the row
	PIXEL *lowptr = lowpass;
	PIXEL *highptr = highpass;
	int column = 0;


	int highpass_value;

	// The highpass filter on the left border uses different coefficients
	sum = 0;
	sum +=  5 * input[column + 0];
	sum -= 11 * input[column + 1];
	sum +=  4 * input[column + 2];
	sum +=  4 * input[column + 3];
	sum -=  1 * input[column + 4];
	sum -=  1 * input[column + 5];
	sum += ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);
	highpass_value = SATURATE(sum);

	sum = input[column] + input[column + 1];
	*(lowptr++) = SATURATE(sum);
	*(highptr++) = SATURATE(highpass_value);
	column+=2;

	// Process the last group of columns as a special case to handle the border
	for (; column < last_column; column += 2)
	{
		// Compute the lowpass sum
		sum = input[column] + input[column + 1];

		// Store the lowpass sum
		*(lowptr++) = SATURATE(sum);

		// Compute the highpass sum
		sum = 0;
		sum -= input[column - 2];
		sum -= input[column - 1];
		sum += input[column + 2];
		sum += input[column + 3];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		sum += input[column + 0];
		sum -= input[column + 1];

		// Store the highpass sum
		*(highptr++) = SATURATE(sum);
	}

	// Should be at the last column
	assert(column == last_column);

	// Compute the last lowpass value
	sum = input[column] + input[column + 1];

	*(lowptr++) = SATURATE(sum);

	// Compute the last highpass value using the special border coefficients
	sum = 0;
	sum += 11 * input[column + 0];
	sum -=  5 * input[column + 1];
	sum -=  4 * input[column - 1];
	sum -=  4 * input[column - 2];
	sum +=  1 * input[column - 3];
	sum +=  1 * input[column - 4];
	sum +=  ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);

	*(highptr++) = SATURATE(sum);
}

#else

// Apply the lowpass and highpass horizontal filters to one row
// Version that replaces shift operations with extract and insert operations
void FilterHorizontalRow16s(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width)
{
	int column_step = 16;				// Number of input pixels processed per loop iteration
	int last_column = width - 2;		// Column at which right border processing is done

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	int32_t sum;

	// Start at the left end of the row
	PIXEL *lowptr = lowpass;
	PIXEL *highptr = highpass;
	int column = 0;


	int highpass_value;

	// The highpass filter on the left border uses different coefficients
	sum = 0;
	sum +=  5 * input[column + 0];
	sum -= 11 * input[column + 1];
	sum +=  4 * input[column + 2];
	sum +=  4 * input[column + 3];
	sum -=  1 * input[column + 4];
	sum -=  1 * input[column + 5];
	sum += ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);
	highpass_value = SATURATE(sum);

	sum = input[column] + input[column + 1];
	*(lowptr++) = SATURATE(sum);
	*(highptr++) = SATURATE(highpass_value);
	column+=2;

	// Process the last group of columns as a special case to handle the border
	for (; column < last_column; column += 2)
	{
		// Compute the lowpass sum
		sum = input[column] + input[column + 1];

		// Store the lowpass sum
		*(lowptr++) = SATURATE(sum);

		// Compute the highpass sum
		sum = 0;
		sum -= input[column - 2];
		sum -= input[column - 1];
		sum += input[column + 2];
		sum += input[column + 3];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		sum += input[column + 0];
		sum -= input[column + 1];

		// Store the highpass sum
		*(highptr++) = SATURATE(sum);
	}

	// Should be at the last column
	assert(column == last_column);

	// Compute the last lowpass value
	sum = input[column] + input[column + 1];

	*(lowptr++) = SATURATE(sum);

	// Compute the last highpass value using the special border coefficients
	sum = 0;
	sum += 11 * input[column + 0];
	sum -=  5 * input[column + 1];
	sum -=  4 * input[column - 1];
	sum -=  4 * input[column - 2];
	sum +=  1 * input[column - 3];
	sum +=  1 * input[column - 4];
	sum +=  ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);

	*(highptr++) = SATURATE(sum);
}

#endif



// Apply the lowpass and highpass horizontal filters to one row
void FilterHorizontalRowBYR3_16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width)
{
	int column_step = 16;				// Number of input pixels processed per loop iteration
	int last_column = width - 2;		// Column at which right border processing is done

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	int32_t g,g2,sumGG,sumRG,sumBG,sumDG;
	PIXEL *lineR,*lineG;
	PIXEL *lineg,*lineB;

	// Start at the left end of the row
	PIXEL *lowptrGG;  //GG =  Green1 + Green2
	PIXEL *highptrGG;
	PIXEL *lowptrRG;  //RG =  Red - GG;
	PIXEL *highptrRG;
	PIXEL *lowptrBG;  //BG =  Blue - GG;
	PIXEL *highptrBG;
	PIXEL *lowptrDG;  //DG (difference G) =  Green1 - Green2
	PIXEL *highptrDG;
	int column = 0;


	int highpass_valueGG;
	int highpass_valueRG;
	int highpass_valueBG;
	int highpass_valueDG;

	lineR = input;
	lineG = input + (width);
	lineg = input + (width)*2;
	lineB = input + (width)*3;
	lowptrGG = lowpass;
	lowptrRG = lowpass + (width>>1);
	lowptrBG = lowpass + (width>>1)*2;
	lowptrDG = lowpass + (width>>1)*3;
	highptrGG = highpass;
	highptrRG = highpass + (width>>1);
	highptrBG = highpass + (width>>1)*2;
	highptrDG = highpass + (width>>1)*3;

	// The highpass filter on the left border uses different coefficients
	sumGG=sumRG=sumBG=sumDG = 0;

	//sum +=  5 * lineR[column + 0];
	g = (lineG[column + 0] + lineg[column + 0]) >> 1;
	sumGG +=  5 * g;
	sumRG +=  5 * (((lineR[column + 0]-g)>>1)+512);
	sumBG +=  5 * (((lineB[column + 0]-g)>>1)+512);
	sumDG +=  5 * ((lineG[column + 0] - lineg[column + 0]+1024)>>1);

	//sum -= 11 * lineR[column + 1];
	g = (lineG[column + 1] + lineg[column + 1]) >> 1;
	sumGG -=  11 * g;
	sumRG -=  11 * (((lineR[column + 1]-g)>>1)+512);
	sumBG -=  11 * (((lineB[column + 1]-g)>>1)+512);
	sumDG -=  11 * ((lineG[column + 1] - lineg[column + 1]+1024)>>1);

	//sum +=  4 * lineR[column + 2];
	g = (lineG[column + 2] + lineg[column + 2]) >> 1;
	sumGG +=  4 * g;
	sumRG +=  4 * (((lineR[column + 2]-g)>>1)+512);
	sumBG +=  4 * (((lineB[column + 2]-g)>>1)+512);
	sumDG +=  4 * ((lineG[column + 2] - lineg[column + 2]+1024)>>1);

	//sum +=  4 * lineR[column + 3];
	g = (lineG[column + 3] + lineg[column + 3]) >> 1;
	sumGG +=  4 * g;
	sumRG +=  4 * (((lineR[column + 3]-g)>>1)+512);
	sumBG +=  4 * (((lineB[column + 3]-g)>>1)+512);
	sumDG +=  4 * ((lineG[column + 3] - lineg[column + 3]+1024)>>1);

	//sum -=  1 * lineR[column + 4];
	g = (lineG[column + 4] + lineg[column + 4]) >> 1;
	sumGG -=  1 * g;
	sumRG -=  1 * (((lineR[column + 4]-g)>>1)+512);
	sumBG -=  1 * (((lineB[column + 4]-g)>>1)+512);
	sumDG -=  1 * ((lineG[column + 4] - lineg[column + 4]+1024)>>1);

	//sum -=  1 * lineR[column + 5];
	g = (lineG[column + 5] + lineg[column + 5]) >> 1;
	sumGG -=  1 * g;
	sumRG -=  1 * (((lineR[column + 5]-g)>>1)+512);
	sumBG -=  1 * (((lineB[column + 5]-g)>>1)+512);
	sumDG -=  1 * ((lineG[column + 5] - lineg[column + 5]+1024)>>1);

	//sum += ROUNDING(sum,8);
	sumGG += ROUNDING(sumGG,8);
	sumRG += ROUNDING(sumRG,8);
	sumBG += ROUNDING(sumBG,8);
	sumDG += ROUNDING(sumDG,8);

	//sum = DivideByShift(sum, 3);
	sumGG = DivideByShift(sumGG,3);
	sumRG = DivideByShift(sumRG,3);
	sumBG = DivideByShift(sumBG,3);
	sumDG = DivideByShift(sumDG,3);

	//highpass_value = SATURATE(sum);
	highpass_valueGG = SATURATE(sumGG);
	highpass_valueRG = SATURATE(sumRG);
	highpass_valueBG = SATURATE(sumBG);
	highpass_valueDG = SATURATE(sumDG);

	g = (lineG[column + 0] + lineg[column + 0]) >> 1;
	g2 = (lineG[column + 1] + lineg[column + 1]) >> 1;
	sumGG = g + g2;
	sumRG = (((lineR[column + 0]-g)>>1)+512) + (((lineR[column + 1]-g2)>>1)+512);
	sumBG = (((lineB[column + 0]-g)>>1)+512) + (((lineB[column + 1]-g2)>>1)+512);
	sumDG = ((lineG[column + 0] - lineg[column + 0]+1024)>>1) + ((lineG[column + 1] - lineg[column + 1]+1024)>>1);
	*(lowptrGG++) = SATURATE(sumGG);
	*(lowptrRG++) = SATURATE(sumRG);
	*(lowptrBG++) = SATURATE(sumBG);
	*(lowptrDG++) = SATURATE(sumDG);
	*(highptrGG++) = SATURATE(highpass_valueGG);
	*(highptrRG++) = SATURATE(highpass_valueRG);
	*(highptrBG++) = SATURATE(highpass_valueBG);
	*(highptrDG++) = SATURATE(highpass_valueDG);
	column += 2;
	// Process the last group of columns as a special case to handle the border
	for (; column < last_column; column += 2)
	{
		// Compute the lowpass sum
		//sum = input[column] + input[column + 1];
		g = (lineG[column + 0] + lineg[column + 0]) >> 1;
		g2 = (lineG[column + 1] + lineg[column + 1]) >> 1;
		sumGG = g + g2;
		sumRG = (((lineR[column + 0]-g)>>1)+512) + (((lineR[column + 1]-g2)>>1)+512);
		sumBG = (((lineB[column + 0]-g)>>1)+512) + (((lineB[column + 1]-g2)>>1)+512);
		sumDG = ((lineG[column + 0] - lineg[column + 0]+1024)>>1) + ((lineG[column + 1] - lineg[column + 1]+1024)>>1);

		// Store the lowpass sum
		*(lowptrGG++) = SATURATE(sumGG);
		*(lowptrRG++) = SATURATE(sumRG);
		*(lowptrBG++) = SATURATE(sumBG);
		*(lowptrDG++) = SATURATE(sumDG);

		// Compute the highpass sum
		//sum = 0;
		sumGG=sumRG=sumBG=sumDG = 0;

		//sum -= input[column - 2];
		g = (lineG[column - 2] + lineg[column - 2]) >> 1;
		sumGG -= g;
		sumRG -= (((lineR[column - 2]-g)>>1)+512);
		sumBG -= (((lineB[column - 2]-g)>>1)+512);
		sumDG -= ((lineG[column - 2] - lineg[column - 2]+1024)>>1);

		//sum -= input[column - 1];
		g = (lineG[column - 1] + lineg[column - 1]) >> 1;
		sumGG -= g;
		sumRG -= (((lineR[column - 1]-g)>>1)+512);
		sumBG -= (((lineB[column - 1]-g)>>1)+512);
		sumDG -= ((lineG[column - 1] - lineg[column - 1]+1024)>>1);

		//sum += input[column + 2];
		g = (lineG[column + 2] + lineg[column + 2]) >> 1;
		sumGG += g;
		sumRG += (((lineR[column + 2]-g)>>1)+512);
		sumBG += (((lineB[column + 2]-g)>>1)+512);
		sumDG += ((lineG[column + 2] - lineg[column + 2]+1024)>>1);

		//sum += input[column + 3];
		g = (lineG[column + 3] + lineg[column + 3]) >> 1;
		sumGG += g;
		sumRG += (((lineR[column + 3]-g)>>1)+512);
		sumBG += (((lineB[column + 3]-g)>>1)+512);
		sumDG += ((lineG[column + 3] - lineg[column + 3]+1024)>>1);

		//sum += ROUNDING(sum,8);
		sumGG += ROUNDING(sumGG,8);
		sumRG += ROUNDING(sumRG,8);
		sumBG += ROUNDING(sumBG,8);
		sumDG += ROUNDING(sumDG,8);

		//sum = DivideByShift(sum, 3);
		sumGG = DivideByShift(sumGG,3);
		sumRG = DivideByShift(sumRG,3);
		sumBG = DivideByShift(sumBG,3);
		sumDG = DivideByShift(sumDG,3);

		//sum += input[column + 0];
		g = (lineG[column + 0] + lineg[column + 0]) >> 1;
		sumGG += g;
		sumRG += (((lineR[column + 0]-g)>>1)+512);
		sumBG += (((lineB[column + 0]-g)>>1)+512);
		sumDG += ((lineG[column + 0] - lineg[column + 0]+1024)>>1);

		//sum -= input[column + 1];
		g = (lineG[column + 1] + lineg[column + 1]) >> 1;
		sumGG -= g;
		sumRG -= (((lineR[column + 1]-g)>>1)+512);
		sumBG -= (((lineB[column + 1]-g)>>1)+512);
		sumDG -= ((lineG[column + 1] - lineg[column + 1]+1024)>>1);

		// Store the highpass sum
		//*(highptr++) = SATURATE(sum);
		*(highptrGG++) = SATURATE(sumGG);
		*(highptrRG++) = SATURATE(sumRG);
		*(highptrBG++) = SATURATE(sumBG);
		*(highptrDG++) = SATURATE(sumDG);
	}

	// Should be at the last column
	assert(column == last_column);

	// Compute the last lowpass value
	//sum = input[column] + input[column + 1];
	g = (lineG[column + 0] + lineg[column + 0]) >> 1;
	g2 = (lineG[column + 1] + lineg[column + 1]) >> 1;
	sumGG = g + g2;
	sumRG = (((lineR[column + 0]-g)>>1)+512) + (((lineR[column + 1]-g2)>>1)+512);
	sumBG = (((lineB[column + 0]-g)>>1)+512) + (((lineB[column + 1]-g2)>>1)+512);
	sumDG = ((lineG[column + 0] - lineg[column + 0]+1024)>>1) + ((lineG[column + 1] - lineg[column + 1]+1024)>>1);

	// Store the lowpass sum
	*(lowptrGG++) = SATURATE(sumGG);
	*(lowptrRG++) = SATURATE(sumRG);
	*(lowptrBG++) = SATURATE(sumBG);
	*(lowptrDG++) = SATURATE(sumDG);

	// Compute the last highpass value using the special border coefficients
	//sum = 0;
	sumGG=sumRG=sumBG=sumDG = 0;

	//sum += 11 * input[column + 0];
	g = (lineG[column + 0] + lineg[column + 0]) >> 1;
	sumGG += 11 * g;
	sumRG += 11 * (((lineR[column + 0]-g)>>1)+512);
	sumBG += 11 * (((lineB[column + 0]-g)>>1)+512);
	sumDG += 11 * ((lineG[column + 0] - lineg[column + 0]+1024)>>1);

	//sum -=  5 * input[column + 1];
	g = (lineG[column + 1] + lineg[column + 1]) >> 1;
	sumGG -= 5 * g;
	sumRG -= 5 * (((lineR[column + 1]-g)>>1)+512);
	sumBG -= 5 * (((lineB[column + 1]-g)>>1)+512);
	sumDG -= 5 * ((lineG[column + 1] - lineg[column + 1]+1024)>>1);

	//sum -=  4 * input[column - 1];
	g = (lineG[column - 1] + lineg[column - 1]) >> 1;
	sumGG -= 4 * g;
	sumRG -= 4 * (((lineR[column - 1]-g)>>1)+512);
	sumBG -= 4 * (((lineB[column - 1]-g)>>1)+512);
	sumDG -= 4 * ((lineG[column - 1] - lineg[column - 1]+1024)>>1);

	//sum -=  4 * input[column - 2];
	g = (lineG[column - 2] + lineg[column - 2]) >> 1;
	sumGG -= 4 * g;
	sumRG -= 4 * (((lineR[column - 2]-g)>>1)+512);
	sumBG -= 4 * (((lineB[column - 2]-g)>>1)+512);
	sumDG -= 4 * ((lineG[column - 2] - lineg[column - 2]+1024)>>1);

	//sum +=  1 * input[column - 3];
	g = (lineG[column - 3] + lineg[column - 3]) >> 1;
	sumGG += 1 * g;
	sumRG += 1 * (((lineR[column - 3]-g)>>1)+512);
	sumBG += 1 * (((lineB[column - 3]-g)>>1)+512);
	sumDG += 1 * ((lineG[column - 3] - lineg[column - 3]+1024)>>1);

	//sum +=  1 * input[column - 4];
	g = (lineG[column - 4] + lineg[column - 4]) >> 1;
	sumGG += 1 * g;
	sumRG += 1 * (((lineR[column - 4]-g)>>1)+512);
	sumBG += 1 * (((lineB[column - 4]-g)>>1)+512);
	sumDG += 1 * ((lineG[column - 4] - lineg[column - 4]+1024)>>1);

	//sum +=  ROUNDING(sum,8);
	sumGG += ROUNDING(sumGG,8);
	sumRG += ROUNDING(sumRG,8);
	sumBG += ROUNDING(sumBG,8);
	sumDG += ROUNDING(sumDG,8);

	//sum = DivideByShift(sum, 3);
	sumGG = DivideByShift(sumGG,3);
	sumRG = DivideByShift(sumRG,3);
	sumBG = DivideByShift(sumBG,3);
	sumDG = DivideByShift(sumDG,3);

	//*(highptr++) = SATURATE(sum);
	*(highptrGG++) = SATURATE(sumGG);
	*(highptrRG++) = SATURATE(sumRG);
	*(highptrBG++) = SATURATE(sumBG);
	*(highptrDG++) = SATURATE(sumDG);
}

void FilterHorizontalRowBYR3_16s(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width)
{
	g_cfhd_simd.filter_horizontal_row_byr3_16s(input, lowpass, highpass, width);
}




// Apply the lowpass and highpass horizontal filters to one row
void FilterHorizontalRowRGB30_16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int precision, int format)
{
	int column_step = 16;				// Number of input pixels processed per loop iteration
	int last_column = width - 2;		// Column at which right border processing is done

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	int32_t sumGG,sumRR,sumBB;
	unsigned int *pixelptr = (unsigned int *)input;
	int shift = precision-10;

	// Start at the left end of the row
	PIXEL *lowptrGG;
	PIXEL *highptrGG;
	PIXEL *lowptrRR;
	PIXEL *highptrRR;
	PIXEL *lowptrBB;
	PIXEL *highptrBB;
	int column = 0;


	int highpass_valueGG;
	int highpass_valueRR;
	int highpass_valueBB;

	lowptrGG = lowpass;
	lowptrRR = lowpass + (width>>1);
	lowptrBB = lowpass + (width>>1)*2;
	highptrGG = highpass;
	highptrRR = highpass + (width>>1);
	highptrBB = highpass + (width>>1)*2;

	// The highpass filter on the left border uses different coefficients
	sumGG=sumRR=sumBB=0;

	switch(format)
	{
	case DECODED_FORMAT_AB10:
	case DECODED_FORMAT_RG30:
		//sum +=  5 * lineR[column + 0];
		sumRR +=  5 * ((pixelptr[column + 0]) & 0x3ff);
		sumGG +=  5 * ((pixelptr[column + 0]>>10) & 0x3ff);
		sumBB +=  5 * ((pixelptr[column + 0]>>20) & 0x3ff);

		//sum -= 11 * lineR[column + 1];
		sumRR -=  11 * ((pixelptr[column + 1]) & 0x3ff);
		sumGG -=  11 * ((pixelptr[column + 1]>>10) & 0x3ff);
		sumBB -=  11 * ((pixelptr[column + 1]>>20) & 0x3ff);

		//sum +=  4 * lineR[column + 2];
		sumRR +=  4 * ((pixelptr[column + 2]) & 0x3ff);
		sumGG +=  4 * ((pixelptr[column + 2]>>10) & 0x3ff);
		sumBB +=  4 * ((pixelptr[column + 2]>>20) & 0x3ff);

		//sum +=  4 * lineR[column + 3];
		sumRR +=  4 * ((pixelptr[column + 3]) & 0x3ff);
		sumGG +=  4 * ((pixelptr[column + 3]>>10) & 0x3ff);
		sumBB +=  4 * ((pixelptr[column + 3]>>20) & 0x3ff);

		//sum -=  1 * lineR[column + 4];
		sumRR -=  1 * ((pixelptr[column + 4]) & 0x3ff);
		sumGG -=  1 * ((pixelptr[column + 4]>>10) & 0x3ff);
		sumBB -=  1 * ((pixelptr[column + 4]>>20) & 0x3ff);

		//sum -=  1 * lineR[column + 5];
		sumRR -=  1 * ((pixelptr[column + 5]) & 0x3ff);
		sumGG -=  1 * ((pixelptr[column + 5]>>10) & 0x3ff);
		sumBB -=  1 * ((pixelptr[column + 5]>>20) & 0x3ff);
		break;

	case DECODED_FORMAT_AR10:
		//sum +=  5 * lineR[column + 0];
		sumRR +=  5 * ((pixelptr[column + 0]>>20) & 0x3ff);
		sumGG +=  5 * ((pixelptr[column + 0]>>10) & 0x3ff);
		sumBB +=  5 * ((pixelptr[column + 0]) & 0x3ff);

		//sum -= 11 * lineR[column + 1];
		sumRR -=  11 * ((pixelptr[column + 1]>>20) & 0x3ff);
		sumGG -=  11 * ((pixelptr[column + 1]>>10) & 0x3ff);
		sumBB -=  11 * ((pixelptr[column + 1]) & 0x3ff);

		//sum +=  4 * lineR[column + 2];
		sumRR +=  4 * ((pixelptr[column + 2]>>20) & 0x3ff);
		sumGG +=  4 * ((pixelptr[column + 2]>>10) & 0x3ff);
		sumBB +=  4 * ((pixelptr[column + 2]) & 0x3ff);

		//sum +=  4 * lineR[column + 3];
		sumRR +=  4 * ((pixelptr[column + 3]>>20) & 0x3ff);
		sumGG +=  4 * ((pixelptr[column + 3]>>10) & 0x3ff);
		sumBB +=  4 * ((pixelptr[column + 3]) & 0x3ff);

		//sum -=  1 * lineR[column + 4];
		sumRR -=  1 * ((pixelptr[column + 4]>>20) & 0x3ff);
		sumGG -=  1 * ((pixelptr[column + 4]>>10) & 0x3ff);
		sumBB -=  1 * ((pixelptr[column + 4]) & 0x3ff);

		//sum -=  1 * lineR[column + 5];
		sumRR -=  1 * ((pixelptr[column + 5]>>20) & 0x3ff);
		sumGG -=  1 * ((pixelptr[column + 5]>>10) & 0x3ff);
		sumBB -=  1 * ((pixelptr[column + 5]) & 0x3ff);
		break;

	case DECODED_FORMAT_R210:
		{
		unsigned int swap = _bswap(pixelptr[column + 0]);
		//sum +=  5 * lineR[column + 0];
		sumRR +=  5 * ((swap>>20) & 0x3ff);
		sumGG +=  5 * ((swap>>10) & 0x3ff);
		sumBB +=  5 * ((swap>>0) & 0x3ff);

		swap = _bswap(pixelptr[column + 1]);
		//sum -= 11 * lineR[column + 1];
		sumRR -=  11 * ((swap>>20)& 0x3ff);
		sumGG -=  11 * ((swap>>10) & 0x3ff);
		sumBB -=  11 * ((swap>>0)  & 0x3ff);

		swap = _bswap(pixelptr[column + 2]);
		//sum +=  4 * lineR[column + 2];
		sumRR +=  4 * ((swap>>20)& 0x3ff);
		sumGG +=  4 * ((swap>>10) & 0x3ff);
		sumBB +=  4 * ((swap>>0)  & 0x3ff);

		swap = _bswap(pixelptr[column + 3]);
		//sum +=  4 * lineR[column + 3];
		sumRR +=  4 * ((swap>>20)& 0x3ff);
		sumGG +=  4 * ((swap>>10) & 0x3ff);
		sumBB +=  4 * ((swap>>0)  & 0x3ff);

		swap = _bswap(pixelptr[column + 4]);
		//sum -=  1 * lineR[column + 4];
		sumRR -=  1 * ((swap>>20)& 0x3ff);
		sumGG -=  1 * ((swap>>10) & 0x3ff);
		sumBB -=  1 * ((swap>>0)  & 0x3ff);

		swap = _bswap(pixelptr[column + 5]);
		//sum -=  1 * lineR[column + 5];
		sumRR -=  1 * ((swap>>20)& 0x3ff);
		sumGG -=  1 * ((swap>>10) & 0x3ff);
		sumBB -=  1 * ((swap>>0)  & 0x3ff);
		}
		break;

	case DECODED_FORMAT_DPX0:
		{
		unsigned int swap = _bswap(pixelptr[column + 0]);
		//sum +=  5 * lineR[column + 0];
		sumRR +=  5 * ((swap>>22) & 0x3ff);
		sumGG +=  5 * ((swap>>12) & 0x3ff);
		sumBB +=  5 * ((swap>>2) & 0x3ff);

		swap = _bswap(pixelptr[column + 1]);
		//sum -= 11 * lineR[column + 1];
		sumRR -=  11 * ((swap>>22) & 0x3ff);
		sumGG -=  11 * ((swap>>12) & 0x3ff);
		sumBB -=  11 * ((swap>>2) & 0x3ff);

		swap = _bswap(pixelptr[column + 2]);
		//sum +=  4 * lineR[column + 2];
		sumRR +=  4 * ((swap>>22) & 0x3ff);
		sumGG +=  4 * ((swap>>12) & 0x3ff);
		sumBB +=  4 * ((swap>>2) & 0x3ff);

		swap = _bswap(pixelptr[column + 3]);
		//sum +=  4 * lineR[column + 3];
		sumRR +=  4 * ((swap>>22) & 0x3ff);
		sumGG +=  4 * ((swap>>12) & 0x3ff);
		sumBB +=  4 * ((swap>>2) & 0x3ff);

		swap = _bswap(pixelptr[column + 4]);
		//sum -=  1 * lineR[column + 4];
		sumRR -=  1 * ((swap>>22) & 0x3ff);
		sumGG -=  1 * ((swap>>12) & 0x3ff);
		sumBB -=  1 * ((swap>>2) & 0x3ff);

		swap = _bswap(pixelptr[column + 5]);
		//sum -=  1 * lineR[column + 5];
		sumRR -=  1 * ((swap>>22) & 0x3ff);
		sumGG -=  1 * ((swap>>12) & 0x3ff);
		sumBB -=  1 * ((swap>>2) & 0x3ff);
		}
		break;
	}


	sumRR <<= shift;
	sumGG <<= shift;
	sumBB <<= shift;

	//sum += ROUNDING(sum,8);
	sumRR += ROUNDING(sumRR,8);
	sumGG += ROUNDING(sumGG,8);
	sumBB += ROUNDING(sumBB,8);

	//sum = DivideByShift(sum, 3);
	sumRR = DivideByShift(sumRR,3);
	sumGG = DivideByShift(sumGG,3);
	sumBB = DivideByShift(sumBB,3);

	//highpass_value = SATURATE(sum);
	highpass_valueRR = SATURATE(sumRR);
	highpass_valueGG = SATURATE(sumGG);
	highpass_valueBB = SATURATE(sumBB);



	switch(format)
	{
	case DECODED_FORMAT_AB10:
	case DECODED_FORMAT_RG30:
		sumRR = ((((pixelptr[column + 0]) & 0x3ff) + ((pixelptr[column + 1]) & 0x3ff))<<shift);
		sumGG = ((((pixelptr[column + 0]>>10) & 0x3ff) + ((pixelptr[column + 1]>>10) & 0x3ff))<<shift);
		sumBB = ((((pixelptr[column + 0]>>20) & 0x3ff) + ((pixelptr[column + 1]>>20) & 0x3ff))<<shift);
		break;

	case DECODED_FORMAT_AR10:
		sumRR = ((((pixelptr[column + 0]>>20) & 0x3ff) + ((pixelptr[column + 1]>>20) & 0x3ff))<<shift);
		sumGG = ((((pixelptr[column + 0]>>10) & 0x3ff) + ((pixelptr[column + 1]>>10) & 0x3ff))<<shift);
		sumBB = ((((pixelptr[column + 0]) & 0x3ff) + ((pixelptr[column + 1]) & 0x3ff))<<shift);
		break;

	case DECODED_FORMAT_R210:
		{
		unsigned int swap = _bswap(pixelptr[column + 0]);
		unsigned int swap1 = _bswap(pixelptr[column + 1]);

		sumRR = ((((swap>>20) & 0x3ff) + ((swap1>>20) & 0x3ff))<<shift);
		sumGG = ((((swap>>10) & 0x3ff) + ((swap1>>10) & 0x3ff))<<shift);
		sumBB = ((((swap>>0 ) & 0x3ff) + ((swap1>> 0) & 0x3ff))<<shift);
		}
		break;

	case DECODED_FORMAT_DPX0:
		{
		unsigned int swap = _bswap(pixelptr[column + 0]);
		unsigned int swap1 = _bswap(pixelptr[column + 1]);

		sumRR = ((((swap>>22) & 0x3ff) + ((swap1>>22) & 0x3ff))<<shift);
		sumGG = ((((swap>>12) & 0x3ff) + ((swap1>>12) & 0x3ff))<<shift);
		sumBB = ((((swap>>2) & 0x3ff) + ((swap1>>2) & 0x3ff))<<shift);
		}
		break;
	}


	// Store the lowpass sum
	*(lowptrGG++) = SATURATE(sumGG);
	*(lowptrRR++) = SATURATE(sumRR);
	*(lowptrBB++) = SATURATE(sumBB);

	//*(highptr++) = SATURATE(sum);
	*(highptrGG++) = highpass_valueGG;
	*(highptrRR++) = highpass_valueRR;
	*(highptrBB++) = highpass_valueBB;

	column += 2;

	// Process the last group of columns as a special case to handle the border
	for (; column < last_column; column += 2)
	{
		// Compute the lowpass sum
		//sum = input[column] + input[column + 1];

		switch(format)
		{
		case DECODED_FORMAT_AB10:
		case DECODED_FORMAT_RG30:
			sumRR = ((((pixelptr[column + 0]) & 0x3ff) + ((pixelptr[column + 1]) & 0x3ff))<<shift);
			sumGG = ((((pixelptr[column + 0]>>10) & 0x3ff) + ((pixelptr[column + 1]>>10) & 0x3ff))<<shift);
			sumBB = ((((pixelptr[column + 0]>>20) & 0x3ff) + ((pixelptr[column + 1]>>20) & 0x3ff))<<shift);

			// Store the lowpass sum
			*(lowptrGG++) = SATURATE(sumGG);
			*(lowptrRR++) = SATURATE(sumRR);
			*(lowptrBB++) = SATURATE(sumBB);

			// Compute the highpass sum
			//sum = 0;
			sumGG=sumRR=sumBB = 0;

			//sum -= input[column - 2];
			sumRR -= ((pixelptr[column - 2]) & 0x3ff);
			sumGG -= ((pixelptr[column - 2]>>10) & 0x3ff);
			sumBB -= ((pixelptr[column - 2]>>20) & 0x3ff);

			//sum -= input[column - 1];
			sumRR -= ((pixelptr[column - 1]) & 0x3ff);
			sumGG -= ((pixelptr[column - 1]>>10) & 0x3ff);
			sumBB -= ((pixelptr[column - 1]>>20) & 0x3ff);

			//sum += input[column + 2];
			sumRR += ((pixelptr[column + 2]) & 0x3ff);
			sumGG += ((pixelptr[column + 2]>>10) & 0x3ff);
			sumBB += ((pixelptr[column + 2]>>20) & 0x3ff);

			//sum += input[column + 3];
			sumRR += ((pixelptr[column + 3]) & 0x3ff);
			sumGG += ((pixelptr[column + 3]>>10) & 0x3ff);
			sumBB += ((pixelptr[column + 3]>>20) & 0x3ff);

			sumRR <<= shift;
			sumGG <<= shift;
			sumBB <<= shift;

			//sum += ROUNDING(sum,8);
			sumRR += ROUNDING(sumRR,8);
			sumGG += ROUNDING(sumGG,8);
			sumBB += ROUNDING(sumBB,8);

			//sum = DivideByShift(sum, 3);
			sumRR = DivideByShift(sumRR,3);
			sumGG = DivideByShift(sumGG,3);
			sumBB = DivideByShift(sumBB,3);

			//sum += input[column + 0];
			sumRR += ((pixelptr[column + 0]) & 0x3ff)<<shift;
			sumGG += ((pixelptr[column + 0]>>10) & 0x3ff)<<shift;
			sumBB += ((pixelptr[column + 0]>>20) & 0x3ff)<<shift;

			//sum -= input[column + 1];
			sumRR -= ((pixelptr[column + 1]) & 0x3ff)<<shift;
			sumGG -= ((pixelptr[column + 1]>>10) & 0x3ff)<<shift;
			sumBB -= ((pixelptr[column + 1]>>20) & 0x3ff)<<shift;
			break;

		case DECODED_FORMAT_AR10:
			sumBB = ((((pixelptr[column + 0]) & 0x3ff) + ((pixelptr[column + 1]) & 0x3ff))<<shift);
			sumGG = ((((pixelptr[column + 0]>>10) & 0x3ff) + ((pixelptr[column + 1]>>10) & 0x3ff))<<shift);
			sumRR = ((((pixelptr[column + 0]>>20) & 0x3ff) + ((pixelptr[column + 1]>>20) & 0x3ff))<<shift);

			// Store the lowpass sum
			*(lowptrGG++) = SATURATE(sumGG);
			*(lowptrRR++) = SATURATE(sumRR);
			*(lowptrBB++) = SATURATE(sumBB);

			// Compute the highpass sum
			//sum = 0;
			sumGG=sumRR=sumBB = 0;

			//sum -= input[column - 2];
			sumBB -= ((pixelptr[column - 2]) & 0x3ff);
			sumGG -= ((pixelptr[column - 2]>>10) & 0x3ff);
			sumRR -= ((pixelptr[column - 2]>>20) & 0x3ff);

			//sum -= input[column - 1];
			sumBB -= ((pixelptr[column - 1]) & 0x3ff);
			sumGG -= ((pixelptr[column - 1]>>10) & 0x3ff);
			sumRR -= ((pixelptr[column - 1]>>20) & 0x3ff);

			//sum += input[column + 2];
			sumBB += ((pixelptr[column + 2]) & 0x3ff);
			sumGG += ((pixelptr[column + 2]>>10) & 0x3ff);
			sumRR += ((pixelptr[column + 2]>>20) & 0x3ff);

			//sum += input[column + 3];
			sumBB += ((pixelptr[column + 3]) & 0x3ff);
			sumGG += ((pixelptr[column + 3]>>10) & 0x3ff);
			sumRR += ((pixelptr[column + 3]>>20) & 0x3ff);

			sumRR <<= shift;
			sumGG <<= shift;
			sumBB <<= shift;

			//sum += ROUNDING(sum,8);
			sumRR += ROUNDING(sumRR,8);
			sumGG += ROUNDING(sumGG,8);
			sumBB += ROUNDING(sumBB,8);

			//sum = DivideByShift(sum, 3);
			sumRR = DivideByShift(sumRR,3);
			sumGG = DivideByShift(sumGG,3);
			sumBB = DivideByShift(sumBB,3);

			//sum += input[column + 0];
			sumBB += ((pixelptr[column + 0]) & 0x3ff)<<shift;
			sumGG += ((pixelptr[column + 0]>>10) & 0x3ff)<<shift;
			sumRR += ((pixelptr[column + 0]>>20) & 0x3ff)<<shift;

			//sum -= input[column + 1];
			sumBB -= ((pixelptr[column + 1]) & 0x3ff)<<shift;
			sumGG -= ((pixelptr[column + 1]>>10) & 0x3ff)<<shift;
			sumRR -= ((pixelptr[column + 1]>>20) & 0x3ff)<<shift;
			break;

		case DECODED_FORMAT_R210:
			{
			unsigned int swap = _bswap(pixelptr[column + 0]);
			unsigned int swap1 = _bswap(pixelptr[column + 1]);
			unsigned int swap2 = _bswap(pixelptr[column + 2]);
			unsigned int swap3 = _bswap(pixelptr[column + 3]);
			unsigned int swap1n = _bswap(pixelptr[column - 1]);
			unsigned int swap2n = _bswap(pixelptr[column - 2]);
			sumRR = ((((swap>>20) & 0x3ff) + ((swap1>>20) & 0x3ff))<<shift);
			sumGG = ((((swap>>10) & 0x3ff) + ((swap1>>10) & 0x3ff))<<shift);
			sumBB = ((((swap>>0) & 0x3ff) + ((swap1>>0) & 0x3ff))<<shift);

			// Store the lowpass sum
			*(lowptrGG++) = SATURATE(sumGG);
			*(lowptrRR++) = SATURATE(sumRR);
			*(lowptrBB++) = SATURATE(sumBB);

			// Compute the highpass sum
			//sum = 0;
			sumGG=sumRR=sumBB = 0;

			//sum -= input[column - 2];
			sumRR -= ((swap2n>>20) & 0x3ff);
			sumGG -= ((swap2n>>10) & 0x3ff);
			sumBB -= ((swap2n>>0 ) & 0x3ff);

			//sum -= input[column - 1];
			sumRR -= ((swap1n>>20) & 0x3ff);
			sumGG -= ((swap1n>>10) & 0x3ff);
			sumBB -= ((swap1n>>0 ) & 0x3ff);

			//sum += input[column + 2];
			sumRR += ((swap2>>20) & 0x3ff);
			sumGG += ((swap2>>10) & 0x3ff);
			sumBB += ((swap2>>0 ) & 0x3ff);

			//sum += input[column + 3];
			sumRR += ((swap3>>20) & 0x3ff);
			sumGG += ((swap3>>10) & 0x3ff);
			sumBB += ((swap3>>0 ) & 0x3ff);

			sumRR <<= shift;
			sumGG <<= shift;
			sumBB <<= shift;

			//sum += ROUNDING(sum,8);
			sumRR += ROUNDING(sumRR,8);
			sumGG += ROUNDING(sumGG,8);
			sumBB += ROUNDING(sumBB,8);

			//sum = DivideByShift(sum, 3);
			sumRR = DivideByShift(sumRR,3);
			sumGG = DivideByShift(sumGG,3);
			sumBB = DivideByShift(sumBB,3);

			//sum += input[column + 0];
			sumRR += ((swap>>20) & 0x3ff)<<shift;
			sumGG += ((swap>>10) & 0x3ff)<<shift;
			sumBB += ((swap>>0 ) & 0x3ff)<<shift;

			//sum -= input[column + 1];
			sumRR -= ((swap1>>20) & 0x3ff)<<shift;
			sumGG -= ((swap1>>10) & 0x3ff)<<shift;
			sumBB -= ((swap1>>0 ) & 0x3ff)<<shift;

			}
			break;

		case DECODED_FORMAT_DPX0:
			{
			unsigned int swap = _bswap(pixelptr[column + 0]);
			unsigned int swap1 = _bswap(pixelptr[column + 1]);
			unsigned int swap2 = _bswap(pixelptr[column + 2]);
			unsigned int swap3 = _bswap(pixelptr[column + 3]);
			unsigned int swap1n = _bswap(pixelptr[column - 1]);
			unsigned int swap2n = _bswap(pixelptr[column - 2]);
			sumRR = ((((swap>>22) & 0x3ff) + ((swap1>>22) & 0x3ff))<<shift);
			sumGG = ((((swap>>12) & 0x3ff) + ((swap1>>12) & 0x3ff))<<shift);
			sumBB = ((((swap>>2) & 0x3ff) + ((swap1>>2) & 0x3ff))<<shift);

			// Store the lowpass sum
			*(lowptrGG++) = SATURATE(sumGG);
			*(lowptrRR++) = SATURATE(sumRR);
			*(lowptrBB++) = SATURATE(sumBB);

			// Compute the highpass sum
			//sum = 0;
			sumGG=sumRR=sumBB = 0;

			//sum -= input[column - 2];
			sumRR -= ((swap2n>>22) & 0x3ff);
			sumGG -= ((swap2n>>12) & 0x3ff);
			sumBB -= ((swap2n>>2 ) & 0x3ff);

			//sum -= input[column - 1];
			sumRR -= ((swap1n>>22) & 0x3ff);
			sumGG -= ((swap1n>>12) & 0x3ff);
			sumBB -= ((swap1n>>2 ) & 0x3ff);

			//sum += input[column + 2];
			sumRR += ((swap2>>22) & 0x3ff);
			sumGG += ((swap2>>12) & 0x3ff);
			sumBB += ((swap2>>2 ) & 0x3ff);

			//sum += input[column + 3];
			sumRR += ((swap3>>22) & 0x3ff);
			sumGG += ((swap3>>12) & 0x3ff);
			sumBB += ((swap3>>2 ) & 0x3ff);

			sumRR <<= shift;
			sumGG <<= shift;
			sumBB <<= shift;

			//sum += ROUNDING(sum,8);
			sumRR += ROUNDING(sumRR,8);
			sumGG += ROUNDING(sumGG,8);
			sumBB += ROUNDING(sumBB,8);

			//sum = DivideByShift(sum, 3);
			sumRR = DivideByShift(sumRR,3);
			sumGG = DivideByShift(sumGG,3);
			sumBB = DivideByShift(sumBB,3);

			//sum += input[column + 0];
			sumRR += ((swap>>22) & 0x3ff)<<shift;
			sumGG += ((swap>>12) & 0x3ff)<<shift;
			sumBB += ((swap>>2 ) & 0x3ff)<<shift;

			//sum -= input[column + 1];
			sumRR -= ((swap1>>22) & 0x3ff)<<shift;
			sumGG -= ((swap1>>12) & 0x3ff)<<shift;
			sumBB -= ((swap1>>2 ) & 0x3ff)<<shift;

			}
			break;
		}

		// Store the highpass sum
		//*(highptr++) = SATURATE(sum);
		*(highptrGG++) = SATURATE(sumGG);
		*(highptrRR++) = SATURATE(sumRR);
		*(highptrBB++) = SATURATE(sumBB);
	}

	// Should be at the last column
	assert(column == last_column);


	switch(format)
	{
	case DECODED_FORMAT_AB10:
	case DECODED_FORMAT_RG30:
		// Compute the last lowpass value
		//sum = input[column] + input[column + 1];
		sumRR = ((((pixelptr[column + 0]) & 0x3ff) + ((pixelptr[column + 1]) & 0x3ff))<<shift);
		sumGG = ((((pixelptr[column + 0]>>10) & 0x3ff) + ((pixelptr[column + 1]>>10) & 0x3ff))<<shift);
		sumBB = ((((pixelptr[column + 0]>>20) & 0x3ff) + ((pixelptr[column + 1]>>20) & 0x3ff))<<shift);

		// Store the lowpass sum
		*(lowptrGG++) = SATURATE(sumGG);
		*(lowptrRR++) = SATURATE(sumRR);
		*(lowptrBB++) = SATURATE(sumBB);

		// Compute the last highpass value using the special border coefficients
		//sum = 0;
		sumGG=sumRR=sumBB = 0;

		//sum += 11 * input[column + 0];
		sumRR += 11 * ((pixelptr[column + 0]) & 0x3ff);
		sumGG += 11 * ((pixelptr[column + 0]>>10) & 0x3ff);
		sumBB += 11 * ((pixelptr[column + 0]>>20) & 0x3ff);

		//sum -=  5 * input[column + 1];
		sumRR -= 5 * ((pixelptr[column + 1]) & 0x3ff);
		sumGG -= 5 * ((pixelptr[column + 1]>>10) & 0x3ff);
		sumBB -= 5 * ((pixelptr[column + 1]>>20) & 0x3ff);

		//sum -=  4 * input[column - 1];
		sumRR -= 4 * ((pixelptr[column - 1]) & 0x3ff);
		sumGG -= 4 * ((pixelptr[column - 1]>>10) & 0x3ff);
		sumBB -= 4 * ((pixelptr[column - 1]>>20) & 0x3ff);

		//sum -=  4 * input[column - 2];
		sumRR -= 4 * ((pixelptr[column - 2]) & 0x3ff);
		sumGG -= 4 * ((pixelptr[column - 2]>>10) & 0x3ff);
		sumBB -= 4 * ((pixelptr[column - 2]>>20) & 0x3ff);

		//sum +=  1 * input[column - 3];
		sumRR += 1 * ((pixelptr[column - 3]) & 0x3ff);
		sumGG += 1 * ((pixelptr[column - 3]>>10) & 0x3ff);
		sumBB += 1 * ((pixelptr[column - 3]>>20) & 0x3ff);

		//sum +=  1 * input[column - 4];
		sumRR += 1 * ((pixelptr[column - 4]) & 0x3ff);
		sumGG += 1 * ((pixelptr[column - 4]>>10) & 0x3ff);
		sumBB += 1 * ((pixelptr[column - 4]>>20) & 0x3ff);
		break;

	case DECODED_FORMAT_AR10:
		// Compute the last lowpass value
		//sum = input[column] + input[column + 1];
		sumBB = ((((pixelptr[column + 0]) & 0x3ff) + ((pixelptr[column + 1]) & 0x3ff))<<shift);
		sumGG = ((((pixelptr[column + 0]>>10) & 0x3ff) + ((pixelptr[column + 1]>>10) & 0x3ff))<<shift);
		sumRR = ((((pixelptr[column + 0]>>20) & 0x3ff) + ((pixelptr[column + 1]>>20) & 0x3ff))<<shift);

		// Store the lowpass sum
		*(lowptrGG++) = SATURATE(sumGG);
		*(lowptrRR++) = SATURATE(sumRR);
		*(lowptrBB++) = SATURATE(sumBB);

		// Compute the last highpass value using the special border coefficients
		//sum = 0;
		sumGG=sumRR=sumBB = 0;

		//sum += 11 * input[column + 0];
		sumBB += 11 * ((pixelptr[column + 0]) & 0x3ff);
		sumGG += 11 * ((pixelptr[column + 0]>>10) & 0x3ff);
		sumRR += 11 * ((pixelptr[column + 0]>>20) & 0x3ff);

		//sum -=  5 * input[column + 1];
		sumBB -= 5 * ((pixelptr[column + 1]) & 0x3ff);
		sumGG -= 5 * ((pixelptr[column + 1]>>10) & 0x3ff);
		sumRR -= 5 * ((pixelptr[column + 1]>>20) & 0x3ff);

		//sum -=  4 * input[column - 1];
		sumBB -= 4 * ((pixelptr[column - 1]) & 0x3ff);
		sumGG -= 4 * ((pixelptr[column - 1]>>10) & 0x3ff);
		sumRR -= 4 * ((pixelptr[column - 1]>>20) & 0x3ff);

		//sum -=  4 * input[column - 2];
		sumBB -= 4 * ((pixelptr[column - 2]) & 0x3ff);
		sumGG -= 4 * ((pixelptr[column - 2]>>10) & 0x3ff);
		sumRR -= 4 * ((pixelptr[column - 2]>>20) & 0x3ff);

		//sum +=  1 * input[column - 3];
		sumBB += 1 * ((pixelptr[column - 3]) & 0x3ff);
		sumGG += 1 * ((pixelptr[column - 3]>>10) & 0x3ff);
		sumRR += 1 * ((pixelptr[column - 3]>>20) & 0x3ff);

		//sum +=  1 * input[column - 4];
		sumBB += 1 * ((pixelptr[column - 4]) & 0x3ff);
		sumGG += 1 * ((pixelptr[column - 4]>>10) & 0x3ff);
		sumRR += 1 * ((pixelptr[column - 4]>>20) & 0x3ff);
		break;

	case DECODED_FORMAT_R210:
		{
		unsigned int swap = _bswap(pixelptr[column + 0]);
		unsigned int swap1 = _bswap(pixelptr[column + 1]);
		unsigned int swap1n = _bswap(pixelptr[column - 1]);
		unsigned int swap2n = _bswap(pixelptr[column - 2]);
		unsigned int swap3n = _bswap(pixelptr[column - 3]);
		unsigned int swap4n = _bswap(pixelptr[column - 4]);

		// Compute the last lowpass value
		//sum = input[column] + input[column + 1];
		sumRR = ((((swap>>20) & 0x3ff) + ((swap1>>20) & 0x3ff))<<shift);
		sumGG = ((((swap>>10) & 0x3ff) + ((swap1>>10) & 0x3ff))<<shift);
		sumBB = ((((swap>>0 ) & 0x3ff) + ((swap1>>0 ) & 0x3ff))<<shift);

		// Store the lowpass sum
		*(lowptrGG++) = SATURATE(sumGG);
		*(lowptrRR++) = SATURATE(sumRR);
		*(lowptrBB++) = SATURATE(sumBB);

		// Compute the last highpass value using the special border coefficients
		//sum = 0;
		sumGG=sumRR=sumBB = 0;

		//sum += 11 * input[column + 0];
		sumRR += 11 * ((swap>>20) & 0x3ff);
		sumGG += 11 * ((swap>>10) & 0x3ff);
		sumBB += 11 * ((swap>>0 ) & 0x3ff);

		//sum -=  5 * input[column + 1];
		sumRR -= 5 * ((swap1>>20) & 0x3ff);
		sumGG -= 5 * ((swap1>>10) & 0x3ff);
		sumBB -= 5 * ((swap1>>0 ) & 0x3ff);

		//sum -=  4 * input[column - 1];
		sumRR -= 4 * ((swap1n>>20) & 0x3ff);
		sumGG -= 4 * ((swap1n>>10) & 0x3ff);
		sumBB -= 4 * ((swap1n>>0 ) & 0x3ff);

		//sum -=  4 * input[column - 2];
		sumRR -= 4 * ((swap2n>>20) & 0x3ff);
		sumGG -= 4 * ((swap2n>>10) & 0x3ff);
		sumBB -= 4 * ((swap2n>>0 ) & 0x3ff);

		//sum +=  1 * input[column - 3];
		sumRR += 1 * ((swap3n>>20) & 0x3ff);
		sumGG += 1 * ((swap3n>>10) & 0x3ff);
		sumBB += 1 * ((swap3n>>0 ) & 0x3ff);

		//sum +=  1 * input[column - 4];
		sumRR += 1 * ((swap4n>>20) & 0x3ff);
		sumGG += 1 * ((swap4n>>10) & 0x3ff);
		sumBB += 1 * ((swap4n>>0 ) & 0x3ff);
		}
		break;
	case DECODED_FORMAT_DPX0:
		{
		unsigned int swap = _bswap(pixelptr[column + 0]);
		unsigned int swap1 = _bswap(pixelptr[column + 1]);
		unsigned int swap1n = _bswap(pixelptr[column - 1]);
		unsigned int swap2n = _bswap(pixelptr[column - 2]);
		unsigned int swap3n = _bswap(pixelptr[column - 3]);
		unsigned int swap4n = _bswap(pixelptr[column - 4]);

		// Compute the last lowpass value
		//sum = input[column] + input[column + 1];
		sumRR = ((((swap>>22) & 0x3ff) + ((swap1>>22) & 0x3ff))<<shift);
		sumGG = ((((swap>>12) & 0x3ff) + ((swap1>>12) & 0x3ff))<<shift);
		sumBB = ((((swap>>2 ) & 0x3ff) + ((swap1>>2 ) & 0x3ff))<<shift);

		// Store the lowpass sum
		*(lowptrGG++) = SATURATE(sumGG);
		*(lowptrRR++) = SATURATE(sumRR);
		*(lowptrBB++) = SATURATE(sumBB);

		// Compute the last highpass value using the special border coefficients
		//sum = 0;
		sumGG=sumRR=sumBB = 0;

		//sum += 11 * input[column + 0];
		sumRR += 11 * ((swap>>22) & 0x3ff);
		sumGG += 11 * ((swap>>12) & 0x3ff);
		sumBB += 11 * ((swap>>2 ) & 0x3ff);

		//sum -=  5 * input[column + 1];
		sumRR -= 5 * ((swap1>>22) & 0x3ff);
		sumGG -= 5 * ((swap1>>12) & 0x3ff);
		sumBB -= 5 * ((swap1>>2 ) & 0x3ff);

		//sum -=  4 * input[column - 1];
		sumRR -= 4 * ((swap1n>>22) & 0x3ff);
		sumGG -= 4 * ((swap1n>>12) & 0x3ff);
		sumBB -= 4 * ((swap1n>>2 ) & 0x3ff);

		//sum -=  4 * input[column - 2];
		sumRR -= 4 * ((swap2n>>22) & 0x3ff);
		sumGG -= 4 * ((swap2n>>12) & 0x3ff);
		sumBB -= 4 * ((swap2n>>2 ) & 0x3ff);

		//sum +=  1 * input[column - 3];
		sumRR += 1 * ((swap3n>>22) & 0x3ff);
		sumGG += 1 * ((swap3n>>12) & 0x3ff);
		sumBB += 1 * ((swap3n>>2 ) & 0x3ff);

		//sum +=  1 * input[column - 4];
		sumRR += 1 * ((swap4n>>22) & 0x3ff);
		sumGG += 1 * ((swap4n>>12) & 0x3ff);
		sumBB += 1 * ((swap4n>>2 ) & 0x3ff);
		}
		break;
	}

	sumRR <<= shift;
	sumGG <<= shift;
	sumBB <<= shift;

	//sum +=  ROUNDING(sum,8);
	sumGG += ROUNDING(sumGG,8);
	sumRR += ROUNDING(sumRR,8);
	sumBB += ROUNDING(sumBB,8);

	//sum = DivideByShift(sum, 3);
	sumGG = DivideByShift(sumGG,3);
	sumRR = DivideByShift(sumRR,3);
	sumBB = DivideByShift(sumBB,3);

	//*(highptr++) = SATURATE(sum);
	*(highptrGG++) = SATURATE(sumGG);
	*(highptrRR++) = SATURATE(sumRR);
	*(highptrBB++) = SATURATE(sumBB);
}

void FilterHorizontalRowRGB30_16s(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int precision, int format)
{
	g_cfhd_simd.filter_horizontal_row_rgb30_16s(input, lowpass, highpass, width, precision, format);
}






#define CONVOLVE_SHIFT	1


void FilterHorizontalRow10bit16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, PIXEL *buffer)
{
	int column_step = 16;				// Number of input pixels processed per loop iteration
	int last_column = width - 2;		// Column at which right border processing is done

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	int32_t sum;

	// Start at the left end of the row
	PIXEL *lowptr = lowpass;
	PIXEL *highptr = highpass;
	int column = 0;


	int highpass_value;

	// The highpass filter on the left border uses different coefficients
	sum = 0;
	sum +=  5 * ((input[column + 0]+3)>>V210_HORIZONTAL_SHIFT);
	sum -= 11 * ((input[column + 1]+3)>>V210_HORIZONTAL_SHIFT);
	sum +=  4 * ((input[column + 2]+3)>>V210_HORIZONTAL_SHIFT);
	sum +=  4 * ((input[column + 3]+3)>>V210_HORIZONTAL_SHIFT);
	sum -=  1 * ((input[column + 4]+3)>>V210_HORIZONTAL_SHIFT);
	sum -=  1 * ((input[column + 5]+3)>>V210_HORIZONTAL_SHIFT);
	sum += ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);
	highpass_value = SATURATE(sum);

	sum = input[column] + input[column + 1];
	*(lowptr++) = SATURATE(sum);
	*(highptr++) = SATURATE(highpass_value);
	column+=2;

	// Process the last group of columns as a special case to handle the border
	for (; column < last_column; column += 2)
	{
		// Compute the lowpass sum
		sum = (input[column] + input[column + 1] + 3) >> V210_HORIZONTAL_SHIFT;

		// Store the lowpass sum
		*(lowptr++) = SATURATE(sum);

		// Compute the highpass sum
		sum = 0;
		sum -= (input[column - 2]+3) >> V210_HORIZONTAL_SHIFT;
		sum -= (input[column - 1]+3) >> V210_HORIZONTAL_SHIFT;
		sum += (input[column + 2]+3) >> V210_HORIZONTAL_SHIFT;
		sum += (input[column + 3]+3) >> V210_HORIZONTAL_SHIFT;
		sum += 4;
		sum >>= 3;
		sum += (input[column + 0]+3) >> V210_HORIZONTAL_SHIFT;
		sum -= (input[column + 1]+3) >> V210_HORIZONTAL_SHIFT;

		// Store the highpass sum
		*(highptr++) = SATURATE(sum);
	}

	// Should be at the last column
	assert(column == last_column);

	// Compute the last lowpass value
	sum = (input[column] + input[column + 1] + 3) >> V210_HORIZONTAL_SHIFT;

	*(lowptr++) = SATURATE(sum);

	// Compute the last highpass value using the special border coefficients
	sum = 0;
	sum += 11 * ((input[column + 0]+3) >> V210_HORIZONTAL_SHIFT);
	sum -=  5 * ((input[column + 1]+3) >> V210_HORIZONTAL_SHIFT);
	sum -=  4 * ((input[column - 1]+3) >> V210_HORIZONTAL_SHIFT);
	sum -=  4 * ((input[column - 2]+3) >> V210_HORIZONTAL_SHIFT);
	sum +=  1 * ((input[column - 3]+3) >> V210_HORIZONTAL_SHIFT);
	sum +=  1 * ((input[column - 4]+3) >> V210_HORIZONTAL_SHIFT);
	sum +=  ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);

	*(highptr++) = SATURATE(sum);
}

void FilterHorizontalRow10bit16s(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, PIXEL *buffer)
{
	g_cfhd_simd.filter_horizontal_row10bit16s(input, lowpass, highpass, width, buffer);
}



// Apply the lowpass and highpass horizontal filters to one row of packed data
void FilterHorizontalRowYUV16s(uint8_t *input, PIXEL *lowpass, PIXEL *highpass,
							   int width, int channel, PIXEL *buffer, size_t buffer_size,
							   FRAME_INFO *frame, int precision, int limit_yuv, int conv_601_709)
{
	size_t row_size = width * sizeof(PIXEL);
	PIXEL *unpacking_buffer;
	//PIXEL *prescaling_buffer;
	int shift = precision - 8;

//	assert(shift == 0 || shift == 2);

	// Round up the row size to an integral number of cache lines
	row_size = ALIGN(row_size, _CACHE_LINE_SIZE);

	// Check that the buffer is large enough to unpack and prescale the pixels
	//assert(2 * row_size <= buffer_size);
	assert(row_size <= buffer_size);

	//buffer_width = row_size/sizeof(PIXEL);

	// Allocate buffer space for unpacking and prescaling
	unpacking_buffer = buffer;
	//prescaling_buffer = &buffer[buffer_width];
	//prescaling_buffer = NULL;

	//unpacking_buffer = (PIXEL *)ALIGN16(unpacking_buffer);

	// Unpack the row of pixel values for the specified channel
	UnpackRowYUV16s(input, unpacking_buffer, width, channel, frame->format, shift, limit_yuv, conv_601_709);

	// Apply the horizontal wavelet filter to the row
	//FilterHorizontalRowPrescaled16s(unpacking_buffer, lowpass, highpass, width, prescaling_buffer);
	FilterHorizontalRow16s(unpacking_buffer, lowpass, highpass, width);
}


#if PREFETCH
volatile uint32_t dummy1 = 0;
#endif








//
//
//   WARNING-- maybe not revisible
//
//
// Apply the lowpass and highpass horizontal filters to one row and scale the results.
// The lowpass and highpass scale factors are either zero or the frame prescale and
// are not used if the compile-time constant for the frame prescale is zero.
void FilterHorizontalRowScaled16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass,
								  int width, int lowpass_scale, int highpass_scale)
{
	int column_step = 16;				// Number of input pixels processed per loop iteration
	int last_column = width - 2;		// Column at which right border processing is done

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	int32_t sum;
	//int32_t lsb;

	// Start at the left end of the row
	PIXEL *lowptr = lowpass;
	PIXEL *highptr = highpass;
	int column = 0;


	int highpass_value;

	// Prescaling is performed by quantization
	assert(lowpass_scale == 0 && highpass_scale == 0);

	sum = 0;
	sum +=  5 * input[column + 0];
	sum -= 11 * input[column + 1];
	sum +=  4 * input[column + 2];
	sum +=  4 * input[column + 3];
	sum -=  1 * input[column + 4];
	sum -=  1 * input[column + 5];
	sum += ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);
	highpass_value = SATURATE(sum);
	sum = input[column] + input[column + 1];
	*(lowptr++) = SATURATE(sum);
	*(highptr++) = SATURATE(highpass_value);
	column += 2;

#if !_PREROLL
	// The lowpass results are behind by one column
	sum = input[column] + input[column + 1];

#if 0
	if (lowpass_scale > 0)
	{
		// Scale the lowpass results
		sum += (1 << (lowpass_scale - 1));
		sum >>= lowpass_scale;
	}
#endif

	*(lowptr++) = SATURATE(sum);

	// The fast processing loop is out of phase by two columns
	if (column < last_column) column += 2;
	else highptr--;

#endif

	// Process the last group of columns as a special case to handle the border
	for (; column < last_column; column += 2)
	{
		// Compute the lowpass sum
		sum = input[column] + input[column + 1];

#if 0
		if (lowpass_scale > 0)
		{
			// Scale the lowpass results
			sum += (1 << (lowpass_scale - 1));
			sum >>= lowpass_scale;
		}
#endif
		// Store the lowpass sum
		*(lowptr++) = SATURATE(sum);

		// Compute the highpass sum
		sum = 0;
		sum -= input[column - 2];
		sum -= input[column - 1];
		sum += input[column + 2];
		sum += input[column + 3];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		sum += input[column + 0];
		sum -= input[column + 1];
#if 0
		if (highpass_scale > 0)
		{
			// Scale the highpass results
			sum += (1 << (highpass_scale - 1));
			sum >>= highpass_scale;
		}
#endif
		// Store the highpass sum
		*(highptr++) = SATURATE(sum);
	}

	// Should be at the last column
	assert(column == last_column);

	// Compute the last lowpass value
	sum = input[column] + input[column + 1];

#if 0
	if (lowpass_scale > 0)
	{
		// Scale the lowpass results
		sum += (1 << (lowpass_scale - 1));
		sum >>= lowpass_scale;
	}
#endif

	*(lowptr++) = SATURATE(sum);

	// Compute the last highpass value using the special border coefficients
	sum = 0;
	sum += 11 * input[column + 0];
	sum -=  5 * input[column + 1];
	sum -=  4 * input[column - 1];
	sum -=  4 * input[column - 2];
	sum +=  1 * input[column - 3];
	sum +=  1 * input[column - 4];
	sum +=  ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);

#if 0
	if (highpass_scale > 0)
	{
		// Scale the highpass results
		sum += (1 << (highpass_scale - 1));
		sum >>= highpass_scale;
	}
#endif

	*(highptr++) = SATURATE(sum);
}

void FilterHorizontalRowScaled16s(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lowpass_scale, int highpass_scale)
{
	g_cfhd_simd.filter_horizontal_row_scaled16s(input, lowpass, highpass, width, lowpass_scale, highpass_scale);
}













void FilterHorizontalRowScaled16sDifferenceFiltered_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass,
								  int width, int lowpass_scale, int highpass_scale, int lp_divisor,
					  int midpoint_prequant)
{
	int column_step = 16;				// Number of input pixels processed per loop iteration
	int last_column = width;			// Column at which right border processing is done

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	int32_t sum,lastsum;
	//int32_t lsb;

	// Start at the left end of the row
	PIXEL *lowptr = lowpass;
	PIXEL *highptr = highpass;
	int column = 0;

	int lastsumvalue = 0;

	int highpass_value;

	int multiplier;

#if MIDPOINT_PREQUANT
	int prequant_midpoint = 0;// divisor/2;
	if(midpoint_prequant >= 2 && midpoint_prequant < 9)
		prequant_midpoint = lp_divisor / midpoint_prequant;
#endif

	// Change division to multiplication by a fraction
	multiplier = (uint32_t)(1 << 16) / lp_divisor;


	// Prescaling is performed by quantization
	assert(lowpass_scale == 0 && highpass_scale == 0);

	// Preprocess the first lowpass and highpass columns for memory alignment

	// The first highpass column is a special case
	sum = 0;
	sum +=  5 * input[column + 0];
	sum -= 11 * input[column + 1];
	sum +=  4 * input[column + 2];
	sum +=  4 * input[column + 3];
	sum -=  1 * input[column + 4];
	sum -=  1 * input[column + 5];
	sum += ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);
	//*(highptr++) = SATURATE(sum);
	highpass_value = SATURATE(sum);



#if !_PREROLL
	// The lowpass results are behind by one column
	sum = input[column] + input[column + 1];

	*(lowptr++) = SATURATE(sum);

	// The fast processing loop is out of phase by two columns
	if (column < last_column)
		column += 2;
	else
		highptr--;
#endif

/* // used for test non-MMX
	if(column == 0)
	{
		sum = input[column] + input[column + 1];

		*(lowptr++) = SATURATE(sum);
		*(highptr++) = SATURATE(highpass_value);

		column += 2;
	}
*/

	if (column < last_column)
	{
		int tmp,lastsum = 0;

		if(column > 0)
		{
			lastsum = input[column-2] + input[column-1];// previous sum
			if(lastsum < 0)
			{
				lastsum = -lastsum;
				#if MIDPOINT_PREQUANT
				lastsum += prequant_midpoint;
				#endif
				lastsum *= multiplier; // quantize
				lastsum >>= 16;
				lastsum = -lastsum;
			}
			else
			{
				#if MIDPOINT_PREQUANT
				lastsum += prequant_midpoint;
				#endif
				lastsum *= multiplier; // quantize
				lastsum >>= 16;
			}
		}

		// Process the last group of columns as a special case to handle the border
		for (; column < last_column; column += 2)
		{
			// Compute the lowpass sum
			sum = input[column] + input[column + 1];

			if(sum < 0)
			{
				sum = -sum;
				#if MIDPOINT_PREQUANT
				sum += prequant_midpoint;
				#endif
				sum *= multiplier; // quantize
				sum >>= 16;
				sum = -sum;
			}
			else
			{
				#if MIDPOINT_PREQUANT
				sum += prequant_midpoint;
				#endif
				sum *= multiplier; // quantize
				sum >>= 16;
			}

			tmp = sum;
			sum -= lastsum;
			lastsum = tmp;

			// Store the lowpass sum
			*(lowptr++) = SATURATE(sum);

			// Compute the highpass sum
			sum = 0;
			sum -= input[column - 2];
			sum -= input[column - 1];
			sum += input[column + 2];
			sum += input[column + 3];
			sum += 4;
			sum >>= 3;
			sum += input[column + 0];
			sum -= input[column + 1];

			// Store the highpass sum
			*(highptr++) = SATURATE(sum);
		}
	}

	// Should be at the last column
	assert(column == last_column);

	//DAN20050503 this the point should was missing for for fix the end condition so that is would over right other buffer data.
	// if is only require when push the SSE/MMX to process the very last pixel in the row (like this version.)
	column = last_column - 2; // Redo the last two pixels for the edge
	highptr--;
	lowptr--;

	// Compute the last lowpass value
	lastsum = (input[column-2] + input[column + 1-2]);
	if(lastsum < 0)
	{
		lastsum = -lastsum;
		#if MIDPOINT_PREQUANT
		lastsum += prequant_midpoint;
		#endif
		lastsum *= multiplier; // quantize
		lastsum >>= 16;
		lastsum = -lastsum;
	}
	else
	{
		#if MIDPOINT_PREQUANT
		lastsum += prequant_midpoint;
		#endif
		lastsum *= multiplier; // quantize
		lastsum >>= 16;
	}


	sum = (input[column] + input[column + 1]);
	if(sum < 0)
	{
		sum = -sum;
		#if MIDPOINT_PREQUANT
		sum += prequant_midpoint;
		#endif
		sum *= multiplier; // quantize
		sum >>= 16;
		sum = -sum;
	}
	else
	{
		#if MIDPOINT_PREQUANT
		sum += prequant_midpoint;
		#endif
		sum *= multiplier; // quantize
		sum >>= 16;
	}

	sum -= lastsum;

	*(lowptr++) = SATURATE(sum);

	// Compute the last highpass value using the special border coefficients
	sum = 0;
	sum += 11 * input[column + 0];
	sum -=  5 * input[column + 1];
	sum -=  4 * input[column - 1];
	sum -=  4 * input[column - 2];
	sum +=  1 * input[column - 3];
	sum +=  1 * input[column - 4];
	sum +=  ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);

	*(highptr++) = SATURATE(sum);
}

void FilterHorizontalRowScaled16sDifferenceFiltered(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lowpass_scale, int highpass_scale, int lp_divisor, int midpoint_prequant)
{
	g_cfhd_simd.filter_horizontal_row_scaled16s_difference_filtered(input, lowpass, highpass, width, lowpass_scale, highpass_scale, lp_divisor, midpoint_prequant);
}




void FilterHorizontalRowQuant16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass,
								  int width, int lp_div, int hp_div)
{
	int column_step = 16;				// Number of input pixels processed per loop iteration
	int last_column = width;//DAN08092004  - 2;		// Column at which right border processing is done
	int sign = 1;

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	int32_t sum;
	//int32_t lsb;

	// Start at the left end of the row
	PIXEL *lowptr = lowpass;
	PIXEL *highptr = highpass;
	int column = 0;

	int highpass_value;

	// Prescaling is performed by quantization

	uint32_t lp_multiplier = (uint32_t)(1 << 16) / lp_div;
	uint32_t hp_multiplier = (uint32_t)(1 << 16) / hp_div;



	// Preprocess the first lowpass and highpass columns for memory alignment

	// The first highpass column is a special case
	sum = 0;
	sum +=  5 * input[column + 0];
	sum -= 11 * input[column + 1];
	sum +=  4 * input[column + 2];
	sum +=  4 * input[column + 3];
	sum -=  1 * input[column + 4];
	sum -=  1 * input[column + 5];
	sum += ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);
	//*(highptr++) = SATURATE(sum);
	highpass_value = SATURATE(sum);


	sum = input[column] + input[column + 1];
	sum *= lp_multiplier;
	sum >>= 16;
	*(lowptr++) = SATURATE(sum);
	sign = (highpass_value < 0) ? -1 : 1;
	sum = (highpass_value < 0) ? -highpass_value : highpass_value;
	sum *= hp_multiplier;
	sum >>= 16;
	*(highptr++) = SATURATE(sum * sign);
	column += 2;

#if !_PREROLL
	// The lowpass results are behind by one column
	sum = input[column] + input[column + 1];

	sum *= lp_multiplier;
	sum >>= 16;
	*(lowptr++) = SATURATE(sum);

	// The fast processing loop is out of phase by two columns
	if (column < last_column) column += 2;
	else highptr--;

#endif

	// Process the last group of columns as a special case to handle the border
	for (; column < last_column; column += 2)
	{
		// Compute the lowpass sum
		sum = input[column] + input[column + 1];

		sum *= lp_multiplier;
		sum >>= 16;
		// Store the lowpass sum
		*(lowptr++) = SATURATE(sum);

		// Compute the highpass sum
		sum = 0;
		sum -= input[column - 2];
		sum -= input[column - 1];
		sum += input[column + 2];
		sum += input[column + 3];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		sum += input[column + 0];
		sum -= input[column + 1];

		sign = 1;
		if(sum < 0)
		{
			sign = -1;
			sum = -sum;
		}

		sum *= hp_multiplier;
		sum >>= 16;

		sum *= sign;

		// Store the highpass sum
		*(highptr++) = SATURATE(sum);
	}

	// Should be at the last column
	assert(column == last_column);


	//DAN20050503 this the point should was missing for for fix the end condition so that is would over right other buffer data.
	// if is only require when push the SSE/MMX to process the very last pixel in the row (like this version.)
	column = last_column - 2; // Redo the last two pixels for the edge
	highptr--;
	lowptr--;


	// Compute the last lowpass value
	sum = input[column] + input[column + 1];

	sum *= lp_multiplier;
	sum >>= 16;
	*(lowptr++) = SATURATE(sum);

	// Compute the last highpass value using the special border coefficients
	sum = 0;
	sum += 11 * input[column + 0];
	sum -=  5 * input[column + 1];
	sum -=  4 * input[column - 1];
	sum -=  4 * input[column - 2];
	sum +=  1 * input[column - 3];
	sum +=  1 * input[column - 4];
	sum +=  ROUNDING(sum,8);
	sum = DivideByShift(sum, 3);

	sign = 1;
	if(sum < 0)
	{
		sign = -1;
		sum = -sum;
	}

	sum *= hp_multiplier;
	sum >>= 16;

	sum *= sign;

	*(highptr++) = SATURATE(sum);
}

void FilterHorizontalRowQuant16s(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lp_div, int hp_div)
{
	g_cfhd_simd.filter_horizontal_row_quant16s(input, lowpass, highpass, width, lp_div, hp_div);
}







#if 0
// Apply the lowpass and highpass horizontal filters to the input image
void FilterHorizontal(PIXEL *input, int input_pitch,
					  PIXEL *lowpass, int lowpass_pitch,
					  PIXEL *highpass, int highpass_pitch,
					  ROI roi, int input_scale)
{
	PIXEL *rowptr = input;
	PIXEL *lowrow = lowpass;
	PIXEL *highrow = highpass;
	PIXEL *lowptr;
	PIXEL *highptr;
	int column_step = 8;							// Number of pixels to process per iteration
	int post_column = roi.width - column_step;		// Last column before post processing
	int last_column = roi.width - 2;
	int row, column;

	bool fastmode = (input_scale < 16) ? true : false;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++)
	{
		int32_t sum;
		int32_t lsb;
		__m128i *colptr = (__m128i *)rowptr;
		__m128i input1_epi16;

		// Start at the left end of the row
		column = 0;
		lowptr = lowrow;
		highptr = highrow;

		// Process the first column as a special case to handle the highpass border

		// Apply the highpass filter to the beginning of the row
		sum = 0;
		sum +=  5 * rowptr[column + 0];
		sum -= 11 * rowptr[column + 1];
		sum +=  4 * rowptr[column + 2];
		sum +=  4 * rowptr[column + 3];
		sum -=  1 * rowptr[column + 4];
		sum -=  1 * rowptr[column + 5];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(highptr++) = SATURATE(sum);

		// Skip a column to downsample the filter output
		column += 2;

		// Does the input data require full range arithmetic?
		if (!fastmode)
		{
			// Perform the lowpass and highpass convolutions using full precision arithmetic
			for (; column < last_column; column += 2) {
				int32_t sum;
				//int32_t lsb;

				// Apply the lowpass filter
				sum = 0;
				sum += rowptr[column + 0];
				sum += rowptr[column + 1];
				*(lowptr++) = SATURATE(sum);

				// Apply the highpass filter
				sum = 0;
				sum -= rowptr[column - 2];
				sum -= rowptr[column - 1];
				sum += rowptr[column + 2];
				sum += rowptr[column + 3];
				sum += ROUNDING(sum,8);
				sum = DivideByShift(sum, 3);
				sum += rowptr[column + 0];
				sum -= rowptr[column + 1];

				*(highptr++) = SATURATE(sum);
			}
		}
		else
		{
			// Check that the pointer to the next group of pixels is properly aligned
			assert(ISALIGNED16(colptr));

			// Preload the first set of eight pixels for fast processing
			//input1_epi16 = *(colptr++);
			input1_epi16 = _mm_load_si128(colptr++);

			// Process two sets of eight input pixels to get one set of four output pixels
			for (; column < post_column; column += column_step)
			{
				__m128i input2_epi16;
				__m128i shift2_epi16;
				__m128i mask_epi16;
				__m128i half_epi16;		// Half of the divisor for rounding
				__m128i lsb_epi16;		// Least significant bit for rounding
				__m128i sum_epi16;
				__m128i low_epi16;

				// Load input eight pixels
				//input1_epi16 = *(colptr++);

				// Compute four lowpass results
				low_epi16 = _mm_srli_epi32(input1_epi16, 16);
				low_epi16 = _mm_adds_epi16(input1_epi16, low_epi16);

				// Combine and store the eight lowpass results
				low_epi16 = _mm_shufflehi_epi16(low_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				low_epi16 = _mm_shufflelo_epi16(low_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				low_epi16 = _mm_shuffle_epi32(low_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				_mm_storel_epi64((__m128i *)lowptr, low_epi16);
				lowptr += 4;

				// Initialize the sum for the highpass filter
				sum_epi16 = _mm_setzero_si128();

				// Apply the first filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_subs_epi16(sum_epi16, input1_epi16);

				// Load the next eight pixels
				//input2_epi16 = *(colptr++);
				input2_epi16 = _mm_load_si128(colptr++);

				// Shift the first pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 7*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the second filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_subs_epi16(sum_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 6*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the third filter coefficient to each pixel and sum the result
				sumb_epi16 = input1_epi16;

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 5*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the fourth filter coefficient to each pixel and sum the result
				sumb_epi16 = _mm_subs_epi16(sumb_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 4*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the fifth filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_adds_epi16(sum_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 3*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the sixth (last) filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_adds_epi16(sum_epi16, input1_epi16);

				//  Divide the result by eight
				half_epi16 = _mm_set1_epi16(4);
				sum_epi16 = _mm_adds_epi16(sum_epi16, half_epi16);
				sum_epi16 = _mm_srai_epi16(sum_epi16, 3);

				sum_epi16 = _mm_adds_epi16(sum_epi16, sumb_epi16);


				// Downsample and store the results
				sum_epi16 = _mm_shufflehi_epi16(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				sum_epi16 = _mm_shufflelo_epi16(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				sum_epi16 = _mm_shuffle_epi32(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				_mm_storel_epi64((__m128i *)highptr, sum_epi16);
				highptr += 4;

				// The second set of eight input pixels becomes the working set
				input1_epi16 = input2_epi16;
			}

			// Process the last group of columns as a special case to handle the border
			for (; column < last_column; column += 2)
			{
				// Apply the lowpass filter
				sum = 0;
				sum += rowptr[column + 0];
				sum += rowptr[column + 1];
				*(lowptr++) = SATURATE(sum);

				// Apply the highpass filter
				sum = 0;
				sum -= rowptr[column - 2];
				sum -= rowptr[column - 1];
				sum += rowptr[column + 2];
				sum += rowptr[column + 3];
				sum += ROUNDING(sum,8);
				sum = DivideByShift(sum, 3);
				sum += rowptr[column + 0];
				sum -= rowptr[column + 1];

				*(highptr++) = SATURATE(sum);
			}
		}

		// Process the last column as a special case to handle the highpass border

		// Apply the lowpass filter to the beginning of the row
		sum = 0;
		sum += rowptr[column + 0];
		sum += rowptr[column + 1];
		*(lowptr++) = SATURATE(sum);

		// Apply the highpass filter to the beginning of the row
		sum = 0;
		sum += 11 * rowptr[column + 0];
		sum -=  5 * rowptr[column + 1];
		sum -=  4 * rowptr[column - 1];
		sum -=  4 * rowptr[column - 2];
		sum +=  1 * rowptr[column - 3];
		sum +=  1 * rowptr[column - 4];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(highptr++) = SATURATE(sum);

		// Advance to the next row
		rowptr += input_pitch;
		lowrow += lowpass_pitch;
		highrow += highpass_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}
#endif

#if 0
// This version performs lowpass convolution and downsampling in one pass
// and is optimized for the lowpass coefficients used in the 2/6 wavelet
void FilterLowpassHorizontal(PIXEL *input, int input_pitch, PIXEL *output, int output_pitch, ROI roi, int prescale)
{
	PIXEL *rowptr = input;
	PIXEL *outrow = output;
	int row, column;

	// The input width must be an even number to allow downsampling
	assert((roi.width % 2) == 0);
	roi.width -= (roi.width % 2);

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++)
	{
		// Load eight pixels and produce four output pixels per iteration
		const int column_step = 8;

		// Column at which end of row processing must begin
		const int post_column = roi.width - (roi.width % column_step);

		__m64 *input_ptr = (__m64 *)rowptr;
		__m64 *output_ptr = (__m64 *)outrow;
		PIXEL *outptr;

		// The post processing column must correspond to an integral number of loop iterations
		assert((post_column % column_step) == 0);

		// Read eight pixels and sum adjacent values into four output pixels
		for (column = 0; column < post_column; column += column_step)
		{
			__m64 quad1_pi16;		// First set of four pixels
			__m64 quad2_pi16;		// Second set of four pixels
			__m64 sum1_pi16;		// First sum of pairs of pixels
			__m64 sum2_pi16;		// Second sum of pairs of pixels

			// Load the first four pixels
			quad1_pi16 = *(input_ptr++);

			// Sum the first two pixels and the second two pixels in the quadword
			sum1_pi16 = _mm_shuffle_pi16(quad1_pi16, _MM_SHUFFLE(2, 3, 0, 1));
			sum1_pi16 = _mm_adds_pi16(sum1_pi16, quad1_pi16);

			// Shuffle the pair of sums into adjacent words
			sum1_pi16 = _mm_shuffle_pi16(sum1_pi16, _MM_SHUFFLE(3, 1, 2, 0));

			// Load the next four pixels
			quad2_pi16 = *(input_ptr++);

			// Sum the first two pixels and the second two pixels in the quadword
			sum2_pi16 = _mm_shuffle_pi16(quad2_pi16, _MM_SHUFFLE(2, 3, 0, 1));
			sum2_pi16 = _mm_adds_pi16(sum2_pi16, quad2_pi16);

			// Shuffle the pair of sums into adjacent words
			sum2_pi16 = _mm_shuffle_pi16(sum2_pi16, _MM_SHUFFLE(3, 1, 2, 0));

			// Combine the sums into a single quadword
			sum1_pi16 = _mm_unpacklo_pi32(sum1_pi16, sum2_pi16);

			// Store the four results
			*(output_ptr++) = sum1_pi16;
		}

		// Should have exited the loop at the post processing column
		assert(column == post_column);

		// Process the rest of the row
		outptr = (PIXEL *)output_ptr;
		while (column < roi.width)
		{
			*(outptr++) = rowptr[column++] + rowptr[column++];
		}

		// Advance to the next row
		rowptr += input_pitch;
		outrow += output_pitch;
	}

	//_mm_empty();	// Clear the mmx register state

#if (0 && DEBUG && _WIN32)
	_CrtCheckMemory();
#endif
}
#endif


#if 0






// This version performs highpass convolution and downsampling in one pass
// and is optimized for the highpass coefficients used in the 2/6 wavelet
void FilterHighpassHorizontal(PIXEL *input, int input_pitch,
							  PIXEL *output, int output_pitch,
							  ROI roi, int input_scale, int prescale)
{
	PIXEL *rowptr = input;
	PIXEL *outrow = output;
	PIXEL *outptr;
	int row, column;
	int column_step = 8;				// Number of pixels processed per loop iteration
	int last_column = roi.width - 2;	// Column at which right border processing is done

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	// Cannot use 16-bit arithmetic if the input scale is too large
	bool fastmode = (input_scale < 16) ? true : FALSE;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++)
	{
		int32_t sum;
		int32_t lsb;
		__m128i *colptr = (__m128i *)rowptr;
		__m128i input1_epi16;

		// Start at the left end of the row
		outptr = outrow;
		column = 0;

		// Process the first column as a special case
		sum = 0;
		sum +=  5 * rowptr[column + 0];
		sum -= 11 * rowptr[column + 1];
		sum +=  4 * rowptr[column + 2];
		sum +=  4 * rowptr[column + 3];
		sum -=  1 * rowptr[column + 4];
		sum -=  1 * rowptr[column + 5];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(outptr++) = SATURATE(sum);

		// Does the input data require full range arithmetic?
		if (!fastmode)
		{
			// Already processed the first two columns using the left border formulas
			column += 2;

			// Perform the convolution using full precision arithmetic
			for (; column < last_column; column += 2) {
				int32_t sum = 0;
				int32_t lsb;
				sum -= rowptr[column - 2];
				sum -= rowptr[column - 1];
				sum += rowptr[column + 2];
				sum += rowptr[column + 3];
				sum += ROUNDING(sum,8);
				sum = DivideByShift(sum, 3);
				sum += rowptr[column + 0];
				sum -= rowptr[column + 1];

				*(outptr++) = SATURATE(sum);
			}
		}
		else
		{
			// Check that the pointer to the next group of pixels is properly aligned
			assert(ISALIGNED16(colptr));

			// Preload the first set of eight pixels for fast processing
			input1_epi16 = _mm_load_si128(colptr++);

			// Process two sets of eight input pixels to get one set of four output pixels
			for (; column < post_column; column += column_step)
			{
				__m128i input2_epi16;
				__m128i shift2_epi16;
				__m128i mask_epi16;
				__m128i sign_epi16;
				__m128i half_epi16;		// Half of the divisor for rounding
				__m128i lsb_epi16;		// Least significant bit for rounding
				__m128i sum_epi16;

				// Initialize the sum
				sum_epi16 = _mm_setzero_si128();

				// Apply the first filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_subs_epi16(sum_epi16, input1_epi16);

				// Load the next eight pixels
				//input2_epi16 = *(colptr++);
				input2_epi16 = _mm_load_si128(colptr++);

				// Shift the first pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 7*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the second filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_subs_epi16(sum_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 6*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the third filter coefficient to each pixel and sum the result
				sumb_epi16 = input1_epi16;

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 5*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the fourth filter coefficient to each pixel and sum the result
				sumb_epi16 = _mm_subs_epi16(sumb_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 4*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the fifth filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_adds_epi16(sum_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 3*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the sixth (last) filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_adds_epi16(sum_epi16, input1_epi16);

				half_epi16 = _mm_set1_epi16(4);
				sum_epi16 = _mm_adds_epi16(sum_epi16, half_epi16);
				sum_epi16 = _mm_srai_epi16(sum_epi16, 3);

				sum_epi16 = _mm_adds_epi16(sum_epi16, sumb_epi16);


				// Downsample and store the results
				sum_epi16 = _mm_shufflehi_epi16(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				sum_epi16 = _mm_shufflelo_epi16(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				sum_epi16 = _mm_shuffle_epi32(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				_mm_storel_epi64((__m128i *)outptr, sum_epi16);
				outptr += 4;

				// The second set of eight input pixels becomes the working set
				input1_epi16 = input2_epi16;
			}

			// Should have exited the loop at the post processing column
			assert(column == post_column);

			// The fast processing loop is out of phase by two columns
			if (column < last_column) column += 2;
			else outptr--;

			// Process the last group of columns as a special case to handle the border
			for (; column < last_column; column += 2)
			{
				sum = 0;
				sum -= rowptr[column - 2];
				sum -= rowptr[column - 1];
				sum += rowptr[column + 2];
				sum += rowptr[column + 3];
				sum += ROUNDING(sum,8);
				sum = DivideByShift(sum, 3);
				sum += rowptr[column + 0];
				sum -= rowptr[column + 1];

				*(outptr++) = SATURATE(sum);
			}
		}

		// Should be at the last column
		assert(column == last_column);

		// Process the last column using the special border coefficients
		sum = 0;
		sum += 11 * rowptr[column + 0];
		sum -=  5 * rowptr[column + 1];
		sum -=  4 * rowptr[column - 1];
		sum -=  4 * rowptr[column - 2];
		sum +=  1 * rowptr[column - 3];
		sum +=  1 * rowptr[column - 4];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(outptr++) = SATURATE(sum);

		// Advance to the next column
		rowptr += input_pitch;
		outrow += output_pitch;
	}

	//_mm_empty();	// Clear the mmx register state

#if (0 && DEBUG && _WIN32)
	_CrtCheckMemory();
#endif
}

#endif


#if 0
// This version performs lowpass convolution and downsampling in one pass
// and is optimized for the lowpass coefficients used in the 2/6 wavelet
void FilterLowpassHorizontal8s(PIXEL8S *input, int input_pitch, PIXEL *output, int output_pitch, ROI roi, int prescale)
{
	PIXEL8S *rowptr = input;
	PIXEL *outrow = output;
	int row, column;

	// The input width must be an even number to allow downsampling
	assert((roi.width % 2) == 0);
	roi.width -= (roi.width % 2);

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL8S);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++) {
		// Load eight pixels and produce four output pixels per iteration
		const int column_step = 8;

		// Column at which end of row processing must begin
		const int post_column = roi.width - (roi.width % column_step);

		__m64 *input_ptr = (__m64 *)rowptr;
		__m64 *output_ptr = (__m64 *)outrow;
		PIXEL *outptr;

		// The post processing column must correspond to an integral number loop iterations
		assert((post_column % column_step) == 0);

		// Read eight pixels and sum adjacent values into four output pixels
		for (column = 0; column < post_column; column += column_step)
		{
			__m64 quad_pi8;			// Set of eight pixels
			__m64 sign_pi8;
			__m64 quad1_pi16;		// First set of four pixels
			__m64 quad2_pi16;		// Second set of four pixels
			__m64 sum1_pi16;		// First sum of pairs of pixels
			__m64 sum2_pi16;		// Second sum of pairs of pixels

			// Load eight pixels
			quad_pi8 = *(input_ptr++);

			// Unpack the first four pixels
			sign_pi8 = _mm_cmpgt_pi8(_mm_setzero_si64(), quad_pi8);
			quad1_pi16 = _mm_unpacklo_pi8(quad_pi8, sign_pi8);

			// Prescale the input
			quad1_pi16 = _mm_srai_pi16(quad1_pi16, prescale);

			// Sum the first two pixels and the second two pixels in the quadword
			sum1_pi16 = _mm_shuffle_pi16(quad1_pi16, _MM_SHUFFLE(2, 3, 0, 1));
			sum1_pi16 = _mm_adds_pi16(sum1_pi16, quad1_pi16);

			// Shuffle the pair of sums into adjacent words
			sum1_pi16 = _mm_shuffle_pi16(sum1_pi16, _MM_SHUFFLE(3, 1, 2, 0));

			// Unpack the next four pixels
			quad2_pi16 = _mm_unpackhi_pi8(quad_pi8, sign_pi8);

			// Prescale the input
			quad2_pi16 = _mm_srai_pi16(quad2_pi16, prescale);

			// Sum the first two pixels and the second two pixels in the quadword
			sum2_pi16 = _mm_shuffle_pi16(quad2_pi16, _MM_SHUFFLE(2, 3, 0, 1));
			sum2_pi16 = _mm_adds_pi16(sum2_pi16, quad2_pi16);

			// Shuffle the pair of sums into adjacent words
			sum2_pi16 = _mm_shuffle_pi16(sum2_pi16, _MM_SHUFFLE(3, 1, 2, 0));

			// Combine the sums into a single quadword
			sum1_pi16 = _mm_unpacklo_pi32(sum1_pi16, sum2_pi16);

			// Store the four results
			*(output_ptr++) = sum1_pi16;
		}

		// Should have exited the loop at the post processing column
		assert(column == post_column);

		// Process the rest of the row
		outptr = (PIXEL *)output_ptr;
		while (column < roi.width)
			*(outptr++) = (rowptr[column++] >> prescale) + (rowptr[column++] >> prescale);

		rowptr += input_pitch;
		outrow += output_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}
#endif


#if 0






// This version performs highpass convolution and downsampling in one pass
// and is optimized for the highpass coefficients used in the 2/6 wavelet
void FilterHighpassHorizontal8s(PIXEL8S *input, int input_pitch,
							    PIXEL *output, int output_pitch,
							    ROI roi, int input_scale, int prescale)
{
	PIXEL8S *rowptr = input;
	PIXEL *outrow = output;
	PIXEL *outptr;
	int row, column;
	int column_step = 16;				// Number of pixels processed per loop iteration
	int last_column = roi.width - 2;	// Column at which right border processing is done

	// The post column is the column at which end of column processing must begin
	int post_column = last_column - (last_column % column_step);

	// Cannot use 16-bit arithmetic if the input scale is too large
	bool fastmode = (input_scale < 16) ? true : FALSE;

//	post_column -= column_step;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL8S);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++)
	{
		int32_t sum;
		int32_t lsb;
		__m128i *colptr = (__m128i *)rowptr;
		__m128i input_epi8;
		__m128i sign_epi8;
		__m128i input1_epi16;

		// Start at the left end of the row
		outptr = outrow;
		column = 0;

		// Prescale the row of input data
		PrescaleRow8s(rowptr, roi.width, prescale);

		// Process the first column as a special case
		sum = 0;
		sum +=  5 * rowptr[column + 0];
		sum -= 11 * rowptr[column + 1];
		sum +=  4 * rowptr[column + 2];
		sum +=  4 * rowptr[column + 3];
		sum -=  1 * rowptr[column + 4];
		sum -=  1 * rowptr[column + 5];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(outptr++) = SATURATE(sum);

		// Does the input data require full range arithmetic?
		if (!fastmode)
		{
			// Already processed the first two columns using the left border formulas
			column += 2;

			// Perform the convolution using full precision arithmetic
			for (; column < last_column; column += 2) {
				int32_t sum = 0;
				int32_t lsb;
				sum -= rowptr[column - 2];
				sum -= rowptr[column - 1];
				sum += rowptr[column + 2];
				sum += rowptr[column + 3];
				sum += ROUNDING(sum,8);
				sum = DivideByShift(sum, 3);
				sum += rowptr[column + 0];
				sum -= rowptr[column + 1];

				*(outptr++) = SATURATE(sum);
			}
		}
		else
		{
			// Check that the pointer to the next group of pixels is properly aligned
			assert(ISALIGNED16(colptr));

			// Preload the first set of sixteen pixels for fast processing
			input_epi8 = _mm_load_si128(colptr++);
			sign_epi8 = _mm_cmpgt_epi8(_mm_setzero_si128(), input_epi8);

			// Unpack the first eight pixels
			input1_epi16 = _mm_unpacklo_epi8(input_epi8, sign_epi8);

			// Process four sets of eight input pixels to get two sets of four output pixels
			for (; column < post_column; column += column_step)
			{
				__m128i input2_epi16;
				__m128i shift2_epi16;
				__m128i mask_epi16;
				__m128i sign_epi16;
				__m128i half_epi16;		// Half of the divisor for rounding
				__m128i lsb_epi16;		// Least significant bit for rounding
				__m128i sum_epi16;

				// Calculate the first set of outputs //

				// Initialize the sum
				sum_epi16 = _mm_setzero_si128();

				// Apply the first filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_subs_epi16(sum_epi16, input1_epi16);

				// Unpack the next eight pixels
				//input2_epi16 = *(colptr++);
				input2_epi16 = _mm_unpackhi_epi8(input_epi8, sign_epi8);

				// Shift the first pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 7*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the second filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_subs_epi16(sum_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 6*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the third filter coefficient to each pixel and sum the result
				sumb_epi16 = input1_epi16;

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 5*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the fourth filter coefficient to each pixel and sum the result
				sumb_epi16 = _mm_subs_epi16(sumb_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 4*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the fifth filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_adds_epi16(sum_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 3*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the sixth (last) filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_adds_epi16(sum_epi16, input1_epi16);

			//	mask_epi16 = _mm_cmplt_epi16(sum_epi16, _mm_setzero_si128());
				half_epi16 = _mm_set1_epi16(4);
				sum_epi16 = _mm_adds_epi16(sum_epi16, half_epi16);
				sum_epi16 = _mm_srai_epi16(sum_epi16, 3);

				sum_epi16 = _mm_adds_epi16(sum_epi16, sumb_epi16);

				// Downsample and store the results
				sum_epi16 = _mm_shufflehi_epi16(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				sum_epi16 = _mm_shufflelo_epi16(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				sum_epi16 = _mm_shuffle_epi32(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				_mm_storel_epi64((__m128i *)outptr, sum_epi16);
				outptr += 4;

				// The second set of eight input pixels becomes the working set
				input1_epi16 = input2_epi16;


				// Calculate the second set of outputs //


				// Preload the next set of sixteen pixels for fast processing
				input_epi8 = _mm_load_si128(colptr++);
				sign_epi8 = _mm_cmpgt_epi8(_mm_setzero_si128(), input_epi8);


				// Initialize the sum
				sum_epi16 = _mm_setzero_si128();

				// Apply the first filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_subs_epi16(sum_epi16, input1_epi16);

				// Unpack the first eight pixels
				input2_epi16 = _mm_unpacklo_epi8(input_epi8, sign_epi8);

				// Shift the first pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 7*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the second filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_subs_epi16(sum_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 6*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the third filter coefficient to each pixel and sum the result
				sumb_epi16 = input1_epi16;

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 5*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the fourth filter coefficient to each pixel and sum the result
				sumb_epi16 = _mm_subs_epi16(sumb_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 4*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the fifth filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_adds_epi16(sum_epi16, input1_epi16);

				// Shift the next pixel from the second set into the working set
				shift2_epi16 = _mm_slli_si128(input2_epi16, 3*2);
				input1_epi16 = _mm_srli_si128(input1_epi16, 1*2);
				input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);

				// Apply the sixth (last) filter coefficient to each pixel and sum the result
				sum_epi16 = _mm_adds_epi16(sum_epi16, input1_epi16);

			//	mask_epi16 = _mm_cmplt_epi16(sum_epi16, _mm_setzero_si128());
				half_epi16 = _mm_set1_epi16(4);
				sum_epi16 = _mm_adds_epi16(sum_epi16, half_epi16);
				sum_epi16 = _mm_srai_epi16(sum_epi16, 3);

				sum_epi16 = _mm_adds_epi16(sum_epi16, sumb_epi16);

				// Downsample and store the results
				sum_epi16 = _mm_shufflehi_epi16(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				sum_epi16 = _mm_shufflelo_epi16(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				sum_epi16 = _mm_shuffle_epi32(sum_epi16, _MM_SHUFFLE(3, 1, 2, 0));
				_mm_storel_epi64((__m128i *)outptr, sum_epi16);
				outptr += 4;

				// The second set of eight input pixels becomes the working set
				input1_epi16 = input2_epi16;
			}

			// Should have exited the loop at the post processing column
			assert(column == post_column);

			// The fast processing loop is out of phase by two columns
			if (column < last_column) column += 2;
			else outptr--;

			// Process the last group of columns as a special case to handle the border
			for (; column < last_column; column += 2)
			{
				sum = 0;
				sum -= rowptr[column - 2];
				sum -= rowptr[column - 1];
				sum += rowptr[column + 2];
				sum += rowptr[column + 3];
				sum += ROUNDING(sum,8);
				sum = DivideByShift(sum, 3);
				sum += rowptr[column + 0];
				sum -= rowptr[column + 1];

				*(outptr++) = SATURATE(sum);
			}
		}

		// Should be at the last column
		assert(column == last_column);

		// Process the last column using the special border coefficients
		sum = 0;
		sum += 11 * rowptr[column + 0];
		sum -=  5 * rowptr[column + 1];
		sum -=  4 * rowptr[column - 1];
		sum -=  4 * rowptr[column - 2];
		sum +=  1 * rowptr[column - 3];
		sum +=  1 * rowptr[column - 4];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(outptr++) = SATURATE(sum);

		// Advance to the next column
		rowptr += input_pitch;
		outrow += output_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}

#endif


#if 0
// Apply the lowpass and highpass vertical filters in one pass
void FilterVertical(PIXEL *input, int input_pitch,
					PIXEL *lowpass, int lowpass_pitch,
					PIXEL *highpass, int highpass_pitch,
					ROI roi)
{
	PIXEL *rowptr = input;
	PIXEL *lowpass_row_ptr = lowpass;
	PIXEL *highpass_row_ptr = highpass;
	PIXEL *lowptr;
	PIXEL *highptr;
	int last_row = roi.height - 2;
	int row, column;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);

	// Must have an even number of rows
	assert((roi.height % 2) == 0);

	// Need to optimize the first and last rows //

	// Use border filters for the first row
	row = 0;
	lowptr = lowpass_row_ptr;
	highptr = highpass_row_ptr;

	for (column = 0; column < roi.width; column++)
	{
		int32_t sum;

		// Apply the lowpass filter
		sum  = rowptr[column + 0 * input_pitch];
		sum += rowptr[column + 1 * input_pitch];
		*(lowptr++) = SATURATE(sum);

		// Apply the highpass filter
		sum  =  5 * rowptr[column + 0 * input_pitch];
		sum -= 11 * rowptr[column + 1 * input_pitch];
		sum +=  4 * rowptr[column + 2 * input_pitch];
		sum +=  4 * rowptr[column + 3 * input_pitch];
		sum -=  1 * rowptr[column + 4 * input_pitch];
		sum -=  1 * rowptr[column + 5 * input_pitch];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(highptr++) = SATURATE(sum);
	}

	lowpass_row_ptr += lowpass_pitch;		// Advance to the next lowpass row
	highpass_row_ptr += highpass_pitch;		// Advance to the next highpass row
	row += 2;								// Advance the row being processed

	for (; row < last_row; row += 2)
	{
		// Start at the first column
		column = 0;


		// Process the remaining pixels to the end of the column
		lowptr = &lowpass_row_ptr[column];
		highptr = &highpass_row_ptr[column];

		for (; column < roi.width; column++)
		{
			int32_t sum;

			// Compute the lowpass result
			sum  = rowptr[column + 0 * input_pitch];
			sum += rowptr[column + 1 * input_pitch];
			*(lowptr++) = SATURATE(sum);

			// Compute the highpass result
			sum  = rowptr[column + 0 * input_pitch];
			sum -= rowptr[column + 1 * input_pitch];
			sum += rowptr[column + 4 * input_pitch];
			sum += rowptr[column + 5 * input_pitch];
			sum += ROUNDING(sum,8);
			sum = DivideByShift(sum, 3);
			sum += rowptr[column + 2 * input_pitch];
			sum -= rowptr[column + 3 * input_pitch];
			*(highptr++) = SATURATE(sum);
		}

		// Advance to the next input and output row
		rowptr += 2 * input_pitch;
		lowpass_row_ptr += lowpass_pitch;
		highpass_row_ptr += highpass_pitch;
	}

	// Should have left the loop at the last row
	assert(row == last_row);


	// Use the border filters for the last row
	lowptr = lowpass_row_ptr;
	highptr = highpass_row_ptr;

	for (column = 0; column < roi.width; column++)
	{
		int32_t sum;

		// Compute the lowpass result
		sum  = rowptr[column + 0 * input_pitch];
		sum += rowptr[column + 1 * input_pitch];
		*(lowptr++) = SATURATE(sum);

		// Compute the highpass result
		sum  = 11 * rowptr[column + 0 * input_pitch];
		sum -=  5 * rowptr[column + 1 * input_pitch];
		sum -=  4 * rowptr[column - 1 * input_pitch];
		sum -=  4 * rowptr[column - 2 * input_pitch];
		sum +=  1 * rowptr[column - 3 * input_pitch];
		sum +=  1 * rowptr[column - 4 * input_pitch];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(highptr++) = SATURATE(sum);
	}

	//_mm_empty();	// Clear the mmx register state
}
#endif


#if 0

// This version performs lowpass convolution and downsampling in one pass
// and is optimized for the lowpass coefficients used in the 2/6 wavelet
void FilterLowpassVertical(PIXEL *input, int input_pitch, PIXEL *output, int output_pitch, ROI roi)
{
	PIXEL *rowptr = input;
	PIXEL *outrow = output;
	int row, column;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row += 2)
	{
		PIXEL *outptr = outrow;
		for (column = 0; column < roi.width; column++)
			*(outptr++) = rowptr[column] + rowptr[column + input_pitch];
		rowptr += 2 * input_pitch;		// Skip the next row of input pixels
		outrow += output_pitch;			// Advance to the next output row
	}

	//_mm_empty();	// Clear the mmx register state
}
#endif

#if 0

// Apply the lowpass vertical filter and quantize the results to eight bit pixels
void FilterLowpassVerticalQuant(PIXEL *input, int input_pitch, PIXEL8S *output, int output_pitch,
								ROI roi, int quantization)
{
	PIXEL *rowptr = input;
	PIXEL8S *outrow = output;
	int row;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL8S);

	for (row = 0; row < roi.height; row += 2)
	{
		int column = 0;


		// Process the rest of the output row
		for (; column < roi.width; column++)
		{
			outrow[column] = rowptr[column] + rowptr[column + input_pitch];
		}

		rowptr += 2 * input_pitch;		// Skip the next row of input pixels
		outrow += output_pitch;			// Advance to the next output row
	}
}
#endif


#if 0






// This version performs highpass convolution and downsampling in one pass
// and is optimized for the highpass coefficients used in the 2/6 wavelet
void FilterHighpassVertical(PIXEL *input, int input_pitch, PIXEL *output, int output_pitch, ROI roi)
{
	PIXEL *rowptr = input;
	PIXEL *outrow = output;
	PIXEL *outptr;
	int last_row = roi.height - 2;
	int row, column;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Must have an even number of rows
	assert((roi.height % 2) == 0);

	// Use border filters for the first row
	row = 0;
	outptr = outrow;
	for (column = 0; column < roi.width; column++) {
		int32_t sum = 0;
		sum +=  5 * rowptr[column + 0 * input_pitch];
		sum -= 11 * rowptr[column + 1 * input_pitch];
		sum +=  4 * rowptr[column + 2 * input_pitch];
		sum +=  4 * rowptr[column + 3 * input_pitch];
		sum -=  1 * rowptr[column + 4 * input_pitch];
		sum -=  1 * rowptr[column + 5 * input_pitch];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(outptr++) = SATURATE(sum);
	}

#if 0
	// Advance to the second input row if not using the SIMD version below since
	// the SIMD version reads the previous (in this case the first) row again
	rowptr += 2 * input_pitch;
#endif
	outrow += output_pitch;		// Advance to the next output row
	row += 2;					// Advance the row being processed

	for (; row < last_row; row += 2)
	{
		// Start at the first column
		column = 0;

		// Process the remaining pixels to the end of the column
		outptr = (PIXEL *)output_ptr;
		for (; column < roi.width; column++)
		{
			int32_t sum = 0;
			//int32_t lsb;
			sum -= rowptr[column + 0 * input_pitch];
			sum -= rowptr[column + 1 * input_pitch];
			sum += rowptr[column + 4 * input_pitch];
			sum += rowptr[column + 5 * input_pitch];
			sum += ROUNDING(sum,8);
			sum = DivideByShift(sum, 3);
			sum += rowptr[column + 2 * input_pitch];
			sum -= rowptr[column + 3 * input_pitch];

			*(outptr++) = SATURATE(sum);
		}

		rowptr += 2 * input_pitch;
		outrow += output_pitch;
	}

	// Should have left the loop at the last row
	assert(row == last_row);

#if 1
	// Need to advance the row pointer if using SIMD instructions
	rowptr += 2 * input_pitch;
#endif

	// Use the border filters for the last row
	outptr = outrow;
	for (column = 0; column < roi.width; column++) {
		int32_t sum = 0;
		sum += 11 * rowptr[column + 0 * input_pitch];
		sum -=  5 * rowptr[column + 1 * input_pitch];
		sum -=  4 * rowptr[column - 1 * input_pitch];
		sum -=  4 * rowptr[column - 2 * input_pitch];
		sum +=  1 * rowptr[column - 3 * input_pitch];
		sum +=  1 * rowptr[column - 4 * input_pitch];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(outptr++) = SATURATE(sum);
	}

	//_mm_empty();	// Clear the mmx register state
}

#endif


#if 0

// This version performs lowpass convolution and downsampling in one pass
// and is optimized for the lowpass coefficients used in the 2/6 wavelet
void FilterLowpassVerticalScaled(PIXEL *input, int input_pitch, PIXEL *output, int output_pitch, ROI roi)
{
//	Ipp32s kernel[2] = {1, 1};
	int kernel_length = 2;
	int scale = 1;
	PIXEL *rowptr = input;
	PIXEL *outrow = output;
	int anchor = kernel_length - 1;
	int row, column;
	int half = scale/2;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row += 2) {
		__m64 *quad1_ptr = (__m64 *)rowptr;
		__m64 *quad2_ptr = (__m64 *)&rowptr[input_pitch];
		__m64 *outptr = (__m64 *)outrow;

		// Process four pixels per iteration
		int column_step = 4;

		// Read four pixels from two rows and sum into four output pixels
		for (column = 0; column < roi.width; column += column_step)
		{
			__m64 quad_pi16;		// Quadword of four pixels
			__m64 sum_pi16;			// Sum of four of pixels

			// Load four pixels and advance to the next four pixels in the row
			sum_pi16 = *(quad1_ptr++);

			// Load four pixels from the next row and advance along that row
			quad_pi16 = *(quad2_ptr++);

			// Sum the two sets of four pixels
			sum_pi16 = _mm_adds_pi16(sum_pi16, quad_pi16);

			// Store the four sums
			*(outptr++) = sum_pi16;
		}
		rowptr += 2 * input_pitch;		// Skip the next row of input pixels
		outrow += output_pitch;			// Advance to the next output row
	}

	//_mm_empty();	// Clear the mmx register state
}
#endif

#if 0

// Apply the highpass vertical filter and quantize the results to eight bit pixels
void FilterHighpassVerticalQuant(PIXEL *input, int input_pitch, PIXEL8S *output, int output_pitch,
								 ROI roi, int quantization)
{
	PIXEL *rowptr = input;
	PIXEL8S *outrow = output;
	PIXEL8S *outptr;
	int last_row = roi.height - 2;
	int row, column;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL8S);

	// Must have an even number of rows
	assert((roi.height % 2) == 0);

	// Use border filters for the first row
	row = 0;
	outptr = outrow;
	for (column = 0; column < roi.width; column++) {
		int32_t sum = 0;
		sum +=  5 * rowptr[column + 0 * input_pitch];
		sum -= 11 * rowptr[column + 1 * input_pitch];
		sum +=  4 * rowptr[column + 2 * input_pitch];
		sum +=  4 * rowptr[column + 3 * input_pitch];
		sum -=  1 * rowptr[column + 4 * input_pitch];
		sum -=  1 * rowptr[column + 5 * input_pitch];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		sum /= quantization;
		*(outptr++) = HIGHPASS(sum);
	}

#if 0
	// Advance to the second input row if not using the SIMD version below since
	// the SIMD version reads the previous (in this case the first) row again
	rowptr += 2 * input_pitch;
#endif
	outrow += output_pitch;		// Advance to the next output row
	row += 2;					// Advance the row being processed

	for (; row < last_row; row += 2)
	{
		// Start at the first column
		column = 0;


		// Process the remaining pixels to the end of the column
		outptr = &outrow[column];
		for (; column < roi.width; column++)
		{
			int32_t sum = 0;
			sum -= rowptr[column + 0 * input_pitch];
			sum -= rowptr[column + 1 * input_pitch];
			sum += rowptr[column + 4 * input_pitch];
			sum += rowptr[column + 5 * input_pitch];
			sum += ROUNDING(sum,8);
			sum = DivideByShift(sum, 3);
			sum += rowptr[column + 2 * input_pitch];
			sum -= rowptr[column + 3 * input_pitch];
			*(outptr++) = SATURATE(sum);
		}

		// Add call to row quantization here //

		// Advance to the next input and output row
		rowptr += 2 * input_pitch;
		outrow += output_pitch;
	}

	// Should have left the loop at the last row
	assert(row == last_row);


	// Use the border filters for the last row
	outptr = outrow;
	for (column = 0; column < roi.width; column++) {
		int32_t sum = 0;
		sum += 11 * rowptr[column + 0 * input_pitch];
		sum -=  5 * rowptr[column + 1 * input_pitch];
		sum -=  4 * rowptr[column - 1 * input_pitch];
		sum -=  4 * rowptr[column - 2 * input_pitch];
		sum +=  1 * rowptr[column - 3 * input_pitch];
		sum +=  1 * rowptr[column - 4 * input_pitch];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		*(outptr++) = SATURATE(sum);
	}

	//_mm_empty();	// Clear the mmx register state
}
#endif



// Apply the horizontal inverse wavelet filter to 8-bit signed coefficients
void InvertHorizontal8s(PIXEL *lowpass, int lowpass_pitch,
						PIXEL *highpass, int highpass_pitch,
						PIXEL *output, int output_pitch,
						ROI roi, bool fastmode)
{
	// Need to implement this routine for 8-bit decoding

#if _DECODE_LOWPASS_16S

	// Call the routine: InvertHorizontalRow8s()

#else
#error Have not implemented 8-bit lowpass coefficients
#endif
}

#if 0
// Optimized even reconstruction filter
void FilterEvenHorizontal(PIXEL *input, int input_pitch, PIXEL *output, int output_pitch, ROI roi)
{
	PIXEL *rowptr = input;
	PIXEL *outrow = output;
	PIXEL *outptr;
	//int half = scale/2;
	int row, column;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++) {
		outptr = outrow;

		for (column = 0; column < roi.width; column++) {
			int32_t sum = 0;
			sum += rowptr[column + 0];
			sum -= rowptr[column + 2];
			sum += 4;
			sum >>= 3;
			sum += rowptr[column + 1];

			*(outptr++) = SATURATE(sum);
		}
		rowptr += input_pitch;
		outrow += output_pitch;
	}
}
#endif

#if 0
// Optimized odd reconstruction filter
void FilterOddHorizontal(PIXEL *input, int input_pitch, PIXEL *output, int output_pitch, ROI roi)
{
	PIXEL *rowptr = input;
	PIXEL *outrow = output;
	PIXEL *outptr;
	//int half = scale/2;
	int row, column;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++) {
		outptr = outrow;

		for (column = 0; column < roi.width; column++) {
			int32_t sum = 0;
			sum -= rowptr[column + 0];
			sum += rowptr[column + 2];
			sum += 4;
			sum >>= 3;
			sum += rowptr[column + 1];
			*(outptr++) = SATURATE(sum);
		}
		rowptr += input_pitch;
		outrow += output_pitch;
	}
}
#endif

#if 0
void FilterEvenLowHigh(PIXEL *lowpass, int lowpass_pitch,
					   PIXEL *highpass, int highpass_pitch, int highpass_border,
					   PIXEL *output, int output_pitch, ROI roi)
{
	int row, column;

	// Convert pitch from bytes to pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++)
	{
		for (column = 0; column < roi.width; column++)
		{
			// Apply the even reconstruction filter to the lowpass band
			int32_t sum = 0;
			sum += lowpass[column + 0];
			sum -= lowpass[column + 2];
			sum += 4;
			sum >>= 3;
			sum += lowpass[column + 1];

			// Add the highpass correction
			sum += highpass[column];
			sum /= 2;

			// Place the result in an even column
			output[2 * column] = SATURATE(sum);
		}
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}
#endif

#if 0
void FilterOddLowHigh(PIXEL *lowpass, int lowpass_pitch,
					  PIXEL *highpass, int highpass_pitch, int highpass_border,
					  PIXEL *output, int output_pitch, ROI roi)
{
	int row, column;

	// Convert pitch from bytes to pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++)
	{
		for (column = 0; column < roi.width; column++)
		{
			// Apply the odd reconstruction filter to the lowpass band
			int32_t sum = 0;
			sum -= lowpass[column + 0];
			sum += lowpass[column + 2];
			sum += ROUNDING(sum,8);
			sum >>= 3;
			sum += lowpass[column + 1];

			// Subtract the highpass correction
			sum -= highpass[column];
			sum /= 2;

			// Place the result in an odd column
			output[2 * column + 1] = SATURATE(sum);
		}
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}
#endif

#if 0
#if 1

// Optimized version using MMX instructions

// Apply the vertical inverse wavelet filter
void InvertVertical16s(PIXEL *lowpass, int lowpass_pitch,
					   PIXEL *highpass, int highpass_pitch,
					   PIXEL *output, int output_pitch,
					   ROI roi)
{
	int cache_width = _CACHE_LINE_SIZE/sizeof(PIXEL);
	int last_row = roi.height - 1;
	int row, column;

	// Convert pitch from bytes to pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Apply the border filter to the first row
	row = 0;

	for (column = 0; column < roi.width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0 * lowpass_pitch];
		even -=  4 * lowpass[column + 1 * lowpass_pitch];
		even +=  1 * lowpass[column + 2 * lowpass_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		output[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0 * lowpass_pitch];
		odd += 4 * lowpass[column + 1 * lowpass_pitch];
		odd -= 1 * lowpass[column + 2 * lowpass_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		output[column + output_pitch] = SATURATE(odd);
	}

#if 0
	// Advance to the next input row if not using SIMD
	lowpass += lowpass_pitch;
#endif
	highpass += highpass_pitch;

	// Skip two output rows
	output += 2 * output_pitch;

	// Advance the row index
	row++;

	// Process the middle rows using the ordinary reconstruction filters
	for (; row < last_row; row++)
	{

		column = 0;


		// Process the rest of the row
		for (; column < roi.width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += lowpass[column - 1 * lowpass_pitch];
			even -= lowpass[column + 1 * lowpass_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += lowpass[column + 0 * lowpass_pitch];

			// Add the highpass correction
			even += highpass[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			output[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1 * lowpass_pitch];
			odd += lowpass[column + 1 * lowpass_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += lowpass[column + 0 * lowpass_pitch];

			// Subtract the highpass correction
			odd -= highpass[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			output[column + output_pitch] = SATURATE(odd);
		}

		// Advance to the next input rows and skip the next output row
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += 2 * output_pitch;
	}

	//_mm_empty();	// Clear the mmx register state

#if 1
	// Need to advance the lowpass pointer if using SIMD instructions
	lowpass += lowpass_pitch;
#endif

	// Should have exited the loop at the last row
	assert(row == (roi.height - 1));

	// Apply the border filter to the last row
	for (column = 0; column < roi.width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0 * lowpass_pitch];
		even += 4 * lowpass[column - 1 * lowpass_pitch];
		even -= 1 * lowpass[column - 2 * lowpass_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		output[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0 * lowpass_pitch];
		odd -=  4 * lowpass[column - 1 * lowpass_pitch];
		odd +=  1 * lowpass[column - 2 * lowpass_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		output[column + output_pitch] = SATURATE(odd);
	}
}

#else

// Optimized version that processes the image by columns of cache lines

// Apply the vertical inverse wavelet filter
void InvertVertical16s(PIXEL *lowpass_array, int lowpass_pitch,
					   PIXEL *highpass_array, int highpass_pitch,
					   PIXEL *output_array, int output_pitch,
					   ROI roi)
{
	int cache_line_width = _CACHE_LINE_SIZE/sizeof(PIXEL);
	int last_row = roi.height - 1;
	int last_column = roi.width - 1;
	int start_column;
	int row, column;

	// Convert pitch from bytes to pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Process the image by columns of cache lines
	for (start_column = 0; start_column < roi.width; start_column += cache_line_width)
	{
		// Compute pointers to the start of the cache line of coefficients
		PIXEL *lowpass = &lowpass_array[0];
		PIXEL *highpass = &highpass_array[0];
		PIXEL *output = &output_array[0];

		// Compute the last column in the current cache line
		int end_column = start_column + cache_line_width - 1;

		// May process fewer columns in last cache line
		if (end_column > last_column) end_column = last_column;

		// Apply the border filter to the first row
		row = 0;

		for (column = start_column; column <= end_column; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += 11 * lowpass[column + 0 * lowpass_pitch];
			even -=  4 * lowpass[column + 1 * lowpass_pitch];
			even +=  1 * lowpass[column + 2 * lowpass_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highpass[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			output[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 5 * lowpass[column + 0 * lowpass_pitch];
			odd += 4 * lowpass[column + 1 * lowpass_pitch];
			odd -= 1 * lowpass[column + 2 * lowpass_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highpass[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			output[column + output_pitch] = SATURATE(odd);
		}

#if 0
		// Advance to the next input row if not using SIMD
		lowpass += lowpass_pitch;
#endif
		highpass += highpass_pitch;

		// Skip two output rows
		output += 2 * output_pitch;

		// Advance the row index
		row++;

		// Process the middle rows using the ordinary reconstruction filters
		for (; row < last_row; row++)
		{
#if 0
			// Use the unoptimized version of the inverse vertical filter code
			for (column = start_column; column <= end_column; column++)
			{
				int32_t even = 0;		// Result of convolution with even filter
				int32_t odd = 0;		// Result of convolution with odd filter

				// Apply the even reconstruction filter to the lowpass band
				even += lowpass[column - 1 * lowpass_pitch];
				even -= lowpass[column + 1 * lowpass_pitch];
				even += ROUNDING(even,8);
				even = DivideByShift(even, 3);
				even += lowpass[column + 0 * lowpass_pitch];

				// Add the highpass correction
				even += highpass[column];
				even = DivideByShift(even, 1);

				// Place the even result in the even row
				output[column] = SATURATE(even);

				// Apply the odd reconstruction filter to the lowpass band
				odd -= lowpass[column - 1 * lowpass_pitch];
				odd += lowpass[column + 1 * lowpass_pitch];
				odd += ROUNDING(odd,8);
				odd = DivideByShift(odd, 3);
				odd += lowpass[column + 0 * lowpass_pitch];

				// Subtract the highpass correction
				odd -= highpass[column];
				odd = DivideByShift(odd, 1);

				// Place the odd result in the odd row
				output[column + output_pitch] = SATURATE(odd);
			}
#else
			// Use the optimized version of the inverse vertical filter code

			int column_step = 4;
			int quad_pitch = (lowpass_pitch * sizeof(PIXEL))/sizeof(__m64);
			__m64 *even_ptr = (__m64 *)&output[start_column];
			__m64 *odd_ptr = (__m64 *)&output[start_column + output_pitch];

			// Check that the cache line can be processed in an integral number of iterations
			assert((cache_line_width % column_step) == 0);

			// Process groups of four coefficients along the row
			for (column = start_column; column <= end_column; column += column_step)
			{
				__m64 *quad_ptr = (__m64 *)&lowpass[column];
				__m64 *high_ptr = (__m64 *)&highpass[column];
				__m64 quad_pi16;
				__m64 even_pi16;
				__m64 odd_pi16;

				// Accumulate parallel sums for the even and odd filters

				quad_pi16 = *quad_ptr;		// Get four lowpass coefficients
				quad_ptr += quad_pitch;		// Advance to the next row

				even_pi16 = quad_pi16;
				odd_pi16 = _mm_subs_pi16(_mm_setzero_si64(), quad_pi16);

				quad_pi16 = *quad_ptr;		// Get four lowpass coefficients
				quad_ptr += quad_pitch;		// Advance to the next row

				// Multiply the lowpass coefficients by eight
//DAN031304 -- wrong inverse filter
				assert(0); //fix filter
				quad_pi16 = _mm_slli_pi16(quad_pi16, 3);

				even_pi16 = _mm_adds_pi16(even_pi16, quad_pi16);
				odd_pi16 = _mm_adds_pi16(odd_pi16, quad_pi16);

				quad_pi16 = *quad_ptr;		// Get four lowpass coefficients

				even_pi16 = _mm_subs_pi16(even_pi16, quad_pi16);
				odd_pi16 = _mm_adds_pi16(odd_pi16, quad_pi16);

				// Apply the rounding adjustment
				even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
				// Divide by eight
				even_pi16 = _mm_srai_pi16(even_pi16, 3);

				// Apply the rounding adjustment
				odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
				// Divide by eight
				odd_pi16 = _mm_srai_pi16(odd_pi16, 3);

				// Add the highpass correction to the even result and divide by two
				quad_pi16 = *high_ptr;
				even_pi16 = _mm_adds_pi16(even_pi16, quad_pi16);
				even_pi16 = _mm_srai_pi16(even_pi16, 1);

				// Subtract the highpass correction from the odd result and divide by two
				odd_pi16 = _mm_subs_pi16(odd_pi16, quad_pi16);
				odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

				// Place the even result in the even row and the odd result in the odd row
				*(even_ptr++) = even_pi16;
				*(odd_ptr++) = odd_pi16;
			}
#endif
			// Advance to the next input rows and skip the next output row
			lowpass += lowpass_pitch;
			highpass += highpass_pitch;
			output += 2 * output_pitch;
		}

#if 1
		// Need to advance the lowpass pointer if using SIMD instructions
		lowpass += lowpass_pitch;
#endif

		// Should have exited the loop at the last row
		assert(row == (roi.height - 1));

		// Apply the border filter to the last row
		for (column = start_column; column <= end_column; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += 5 * lowpass[column + 0 * lowpass_pitch];
			even += 4 * lowpass[column - 1 * lowpass_pitch];
			even -= 1 * lowpass[column - 2 * lowpass_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highpass[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			output[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 11 * lowpass[column + 0 * lowpass_pitch];
			odd -=  4 * lowpass[column - 1 * lowpass_pitch];
			odd +=  1 * lowpass[column - 2 * lowpass_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highpass[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			output[column + output_pitch] = SATURATE(odd);
		}
	}

	//_mm_empty();	// Clear the mmx register state
}

#endif
#endif








// Apply the forward spatial (horizontal and vertical) transform with quantization
void FilterSpatialQuant16s_scalar(PIXEL *input_image, int input_pitch,
						   PIXEL *lowlow_band, int lowlow_pitch,
						   PIXEL *lowhigh_band, int lowhigh_pitch,
						   PIXEL *highlow_band, int highlow_pitch,
						   PIXEL *highhigh_band, int highhigh_pitch,
						   PIXEL *buffer, size_t buffer_size,
						   ROI roi, int quantization[4],
						   int midpoint_prequant)
{
	PIXEL *rowptr = input_image;

	// Six rows of lowpass and highpass horizontal results
	PIXEL *lowpass[6];
	PIXEL *highpass[6];

	PIXEL *lowlow_buffer;
	PIXEL *lowhigh_buffer;
	PIXEL *highlow_buffer;
	PIXEL *highhigh_buffer;

	int lowlow_quantization;
	int lowhigh_quantization;
	int highlow_quantization;
	int highhigh_quantization;

	// Change the highpass output bands to be 8-bit pixels //

#if _HIGHPASS_8S
	PIXEL16S *lowlow_row_ptr = lowlow_band;
	PIXEL8S *lowhigh_row_ptr = (PIXEL8S *)lowhigh_band;
	PIXEL8S *highlow_row_ptr = (PIXEL8S *)highlow_band;
	PIXEL8S *highhigh_row_ptr = (PIXEL8S *)highhigh_band;
#else
	PIXEL *lowlow_row_ptr = lowlow_band;
	PIXEL *lowhigh_row_ptr = lowhigh_band;
	PIXEL *highlow_row_ptr = highlow_band;
	PIXEL *highhigh_row_ptr = highhigh_band;
#endif

	int last_row = roi.height - 2;
	int output_width;
	size_t output_buffer_size;
	int output_buffer_width;
	int row, column;
	PIXEL *bufptr;
	const int buffer_row_count = sizeof(lowpass)/sizeof(lowpass[0]);
	//const int prescale = 2;
	int k;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	lowlow_pitch /= sizeof(PIXEL);
#if _HIGHPASS_8S
	lowhigh_pitch /= sizeof(PIXEL8S);
	highlow_pitch /= sizeof(PIXEL8S);
	highhigh_pitch /= sizeof(PIXEL8S);
#else
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
#endif

	if (quantization != NULL)
	{
		lowlow_quantization = quantization[0];
		lowhigh_quantization = quantization[1];
		highlow_quantization = quantization[2];
		highhigh_quantization = quantization[3];
	}
	else
	{
		lowlow_quantization = 1;
		lowhigh_quantization = 1;
		highlow_quantization = 1;
		highhigh_quantization = 1;
	}

	// Must have an even number of rows
	assert((roi.height % 2) == 0);

	// Must have an even number of columns
	assert((roi.width % 2) == 0);

	// Compute the width of each row of horizontal filter output
	output_width = roi.width/2;
	//output_width = ALIGN16(output_width);

	// Compute the size of each row of horizontal filter output in bytes
	output_buffer_size = output_width * sizeof(PIXEL);

	// Round up the buffer size to an integer number of cache lines
	output_buffer_size = ALIGN(output_buffer_size, _CACHE_LINE_SIZE);

	if (lowlow_quantization > 1) {
		// The buffer must be large enough for twelve rows
		assert(buffer_size >= (12 * output_buffer_size));
	}
	else {
		// The buffer must be large enough for eleven rows
		assert(buffer_size >= (11 * output_buffer_size));
	}

	// Compute the allocated width of each buffer
	output_buffer_width = (int)output_buffer_size / sizeof(PIXEL);

	// Allocate space in the buffer for the horizontal filter results
	bufptr = buffer;
	for (k = 0; k < buffer_row_count; k++) {
		lowpass[k] = bufptr;		bufptr += output_buffer_width;
		highpass[k] = bufptr;		bufptr += output_buffer_width;
	}

	// Allocate space in the buffer for the pre-quantized coefficients
	if (lowlow_quantization > 1) {
		lowlow_buffer = bufptr;		bufptr += output_buffer_width;
	}
	lowhigh_buffer = bufptr;		bufptr += output_buffer_width;
	highlow_buffer = bufptr;		bufptr += output_buffer_width;
	highhigh_buffer = bufptr;		bufptr += output_buffer_width;

	// Compute the first six rows of horizontal filter output
	for (k = 0; k < buffer_row_count; k++) {
		//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
		//FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, NULL);
		FilterHorizontalRow16s(rowptr, lowpass[k], highpass[k], roi.width);
		rowptr += input_pitch;
	}


	// Need to optimize the first and last row calculations //

	// Use border filters for the first row
	row = 0;

	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[0][column];
		sum += lowpass[1][column];

		// The lowpass prescale should be zero
		//assert(lowscale == 0);

		if (lowlow_quantization > 1) {
			lowlow_buffer[column] = SATURATE(sum);
		}
		else {
			lowlow_row_ptr[column] = SATURATE(sum);
		}

		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  =  5 * lowpass[0][column];
		sum -= 11 * lowpass[1][column];
		sum +=  4 * lowpass[2][column];
		sum +=  4 * lowpass[3][column];
		sum -=  1 * lowpass[4][column];
		sum -=  1 * lowpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[0][column];
		sum += highpass[1][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  =  5 * highpass[0][column];
		sum -= 11 * highpass[1][column];
		sum +=  4 * highpass[2][column];
		sum +=  4 * highpass[3][column];
		sum -=  1 * highpass[4][column];
		sum -=  1 * highpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

#if _HIGHPASS_8S
	if (lowlow_quantization > 1) {
		// Quantize the first row of 16-bit lowpass coefficients
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
	}
	// Quantize the first row of 8-bit highpass coefficients
	QuantizeRow16sTo8s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
	QuantizeRow16sTo8s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
	QuantizeRow16sTo8s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#else
	// Quantize the first row of results for each 16-bit output band
	if (lowlow_quantization > 1)
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
#endif

#if 0
	// Advance to the next pair of input rows if not using the SIMD code since the
	// SIMD version uses the first two rows again to compute the second output row

	{
		// Rotate the horizontal filter results by two rows
		PIXEL *temp0 = lowpass[0];
		PIXEL *temp1 = lowpass[1];
		PIXEL *high0 = highpass[0];
		PIXEL *high1 = highpass[1];

		for (k = 0; k < buffer_row_count - 2; k++) {
			lowpass[k] = lowpass[k+2];
			highpass[k] = highpass[k+2];
		}

		lowpass[buffer_row_count - 2] = temp0;
		lowpass[buffer_row_count - 1] = temp1;
		highpass[buffer_row_count - 2] = high0;
		highpass[buffer_row_count - 1] = high1;

		// Compute the next two rows of horizontal filter results
		for (; k < buffer_row_count; k++) {
			//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
			//FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, input_scale, NULL);
			FilterHorizontalRow16s(rowptr, lowpass[k], highpass[k], roi.width, input_scale);
			rowptr += input_pitch;
		}
	}
#endif

	// Advance to the next output rows
	lowlow_row_ptr += lowlow_pitch;
	highlow_row_ptr += highlow_pitch;
	lowhigh_row_ptr += lowhigh_pitch;
	highhigh_row_ptr += highhigh_pitch;

	row += 2;								// Advance the row being processed

	for (; row < last_row; row += 2)
	{
		// Start at the first column
		column = 0;


		// Process the remaining pixels to the end of the row
		for (; column < output_width; column++)
		{
			int32_t sum;

			// Apply the lowpass vertical filter to the lowpass horizontal results
			sum  = lowpass[2][column];
			sum += lowpass[3][column];

			if (lowlow_quantization > 1) {
				lowlow_buffer[column] = SATURATE(sum);
			}
			else {
				lowlow_row_ptr[column] = SATURATE(sum);
			}
			// Apply the highpass vertical filter to the lowpass horizontal results
			sum  = -1 * lowpass[0][column];
			sum += -1 * lowpass[1][column];
			sum +=  1 * lowpass[4][column];
			sum +=  1 * lowpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * lowpass[2][column];
			sum += -1 * lowpass[3][column];

			highlow_buffer[column] = (sum);

			// Apply the lowpass vertical filter to the highpass horizontal results
			sum  = highpass[2][column];
			sum += highpass[3][column];
			lowhigh_buffer[column] = (sum);

			// Apply the highpass vertical filter to the highpass horizontal results
			sum  = -1 * highpass[0][column];
			sum += -1 * highpass[1][column];
			sum +=  1 * highpass[4][column];
			sum +=  1 * highpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * highpass[2][column];
			sum += -1 * highpass[3][column];
			highhigh_buffer[column] = (sum);
		}

		if (row < (last_row - 2))
		{
			// Rotate the horizontal filter results by two rows
			PIXEL *temp0 = lowpass[0];
			PIXEL *temp1 = lowpass[1];
			PIXEL *high0 = highpass[0];
			PIXEL *high1 = highpass[1];

			for (k = 0; k < buffer_row_count - 2; k++) {
				lowpass[k] = lowpass[k+2];
				highpass[k] = highpass[k+2];
			}

			lowpass[buffer_row_count - 2] = temp0;
			lowpass[buffer_row_count - 1] = temp1;
			highpass[buffer_row_count - 2] = high0;
			highpass[buffer_row_count - 1] = high1;

			// Compute the next two rows of horizontal filter results
			for (; k < buffer_row_count; k++) {
				//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
				//FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, NULL);
				FilterHorizontalRow16s(rowptr, lowpass[k], highpass[k], roi.width);
				rowptr += input_pitch;
			}
		}

#if _HIGHPASS_8S
		if (lowlow_quantization > 1) {
			// Quantize the current row of 16-bit lowpass coefficients
			QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
		}
		// Quantize the current row of 8-bit highpass coefficients
		QuantizeRow16sTo8s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
		QuantizeRow16sTo8s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
		QuantizeRow16sTo8s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#else
		// Quantize the current row of results for each 16-bit output band
		if (lowlow_quantization > 1)
			QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
#endif

		// Advance to the next output rows
		lowlow_row_ptr += lowlow_pitch;
		highlow_row_ptr += highlow_pitch;
		lowhigh_row_ptr += lowhigh_pitch;
		highhigh_row_ptr += highhigh_pitch;
	}

	// Should have left the loop at the last row
	assert(row == last_row);

	// Use the border filters for the last row
	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[4][column];
		sum += lowpass[5][column];

		// The lowpass prescale should be zero
		//assert(lowscale == 0);

		if (lowlow_quantization > 1) {
			lowlow_buffer[column] = SATURATE(sum);
		}
		else {
			lowlow_row_ptr[column] = SATURATE(sum);
		}

		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  = 11 * lowpass[4][column];
		sum -=  5 * lowpass[5][column];
		sum -=  4 * lowpass[3][column];
		sum -=  4 * lowpass[2][column];
		sum +=  1 * lowpass[1][column];
		sum +=  1 * lowpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[4][column];
		sum += highpass[5][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  = 11 * highpass[4][column];
		sum -=  5 * highpass[5][column];
		sum -=  4 * highpass[3][column];
		sum -=  4 * highpass[2][column];
		sum +=  1 * highpass[1][column];
		sum +=  1 * highpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

#if _HIGHPASS_8S
		if (lowlow_quantization > 1) {
			// Quantize the 16-bit lowpass coefficients
			QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
		}
		// Quantize the 8-bit highpass coefficients
		QuantizeRow16sTo8s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
		QuantizeRow16sTo8s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
		QuantizeRow16sTo8s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#else
		// Quantize the first row of results for each 16-bit output band
		if (lowlow_quantization > 1)
			QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
#endif
}

void FilterSpatialQuant16s(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant)
{
	g_cfhd_simd.filter_spatial_quant16s(input_image, input_pitch, lowlow_band, lowlow_pitch, lowhigh_band, lowhigh_pitch, highlow_band, highlow_pitch, highhigh_band, highhigh_pitch, buffer, buffer_size, roi, quantization, midpoint_prequant);
}










// Apply the forward spatial (horizontal and vertical) transform with quantization
void FilterSpatialQuantDifferenceLL16s_scalar(PIXEL *input_image, int input_pitch,
						   PIXEL *lowlow_band, int lowlow_pitch,
						   PIXEL *lowhigh_band, int lowhigh_pitch,
						   PIXEL *highlow_band, int highlow_pitch,
						   PIXEL *highhigh_band, int highhigh_pitch,
						   PIXEL *buffer, size_t buffer_size,
						   ROI roi, int quantization[4],
						   int midpoint_prequant)
{
	PIXEL *rowptr = input_image;

	// Six rows of lowpass and highpass horizontal results
	PIXEL *lowpass[6];
	PIXEL *highpass[6];

	PIXEL *lowhigh_buffer;
	PIXEL *highlow_buffer;
	PIXEL *highhigh_buffer;

	int lowlow_quantization;
	int lowhigh_quantization;
	int highlow_quantization;
	int highhigh_quantization;

	// Change the highpass output bands to be 8-bit pixels //

	PIXEL *lowlow_row_ptr = lowlow_band;
	PIXEL *lowhigh_row_ptr = lowhigh_band;
	PIXEL *highlow_row_ptr = highlow_band;
	PIXEL *highhigh_row_ptr = highhigh_band;

	int last_row = roi.height - 2;
	int output_width;
	size_t output_buffer_size;
	int output_buffer_width;
	int row, column;
	PIXEL *bufptr;
	const int buffer_row_count = sizeof(lowpass)/sizeof(lowpass[0]);
	//const int prescale = 2;
	int k;



	int lastsum;
	int multiplier;

	// Setup for differencing pre-quantization
	int prequant_midpoint = 0;// divisor/2;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);

	if (quantization != NULL)
	{
		lowlow_quantization = quantization[0];
		lowhigh_quantization = quantization[1];
		highlow_quantization = quantization[2];
		highhigh_quantization = quantization[3];
	}
	else
	{
		lowlow_quantization = 1;
		lowhigh_quantization = 1;
		highlow_quantization = 1;
		highhigh_quantization = 1;
	}

#if MIDPOINT_PREQUANT
	if(midpoint_prequant >= 2 && midpoint_prequant < 9)
		prequant_midpoint = lowlow_quantization / midpoint_prequant;
#endif

	// Change division to multiplication by a fraction
	multiplier = (uint32_t)(1 << 16) / lowlow_quantization;


	// Must have an even number of rows
	assert((roi.height % 2) == 0);

	// Must have an even number of columns
	assert((roi.width % 2) == 0);

	// Compute the width of each row of horizontal filter output
	output_width = roi.width/2;
	//output_width = ALIGN16(output_width);

	// Compute the size of each row of horizontal filter output in bytes
	output_buffer_size = output_width * sizeof(PIXEL);

	// Round up the buffer size to an integer number of cache lines
	output_buffer_size = ALIGN(output_buffer_size, _CACHE_LINE_SIZE);


	// The buffer must be large enough for eleven rows
	assert(buffer_size >= (11 * output_buffer_size));


	// Compute the allocated width of each buffer
	output_buffer_width = (int)output_buffer_size / sizeof(PIXEL);

	// Allocate space in the buffer for the horizontal filter results
	bufptr = buffer;
	for (k = 0; k < buffer_row_count; k++) {
		lowpass[k] = bufptr;		bufptr += output_buffer_width;
		highpass[k] = bufptr;		bufptr += output_buffer_width;
	}

	// Allocate space in the buffer for the pre-quantized coefficients
	lowhigh_buffer = bufptr;		bufptr += output_buffer_width;
	highlow_buffer = bufptr;		bufptr += output_buffer_width;
	highhigh_buffer = bufptr;		bufptr += output_buffer_width;

	// Compute the first six rows of horizontal filter output
	for (k = 0; k < buffer_row_count; k++) {
		//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
		//FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, NULL);
		FilterHorizontalRow16s(rowptr, lowpass[k], highpass[k], roi.width);
		rowptr += input_pitch;
	}


	// Need to optimize the first and last row calculations //

	// Use border filters for the first row
	{
		int tmp;
		row = 0;
		lastsum = 0;

		for (column = 0; column < output_width; column++)
		{
			int32_t sum;

			// Apply the lowpass vertical filter to the lowpass horizontal results
			sum  = lowpass[0][column];
			sum += lowpass[1][column];

			if(sum < 0)
			{
				sum = -sum;
#if MIDPOINT_PREQUANT
				sum += prequant_midpoint;
#endif
				sum *= multiplier; // quantize
				sum >>= 16;
				sum = -sum;
			}
			else
			{
#if MIDPOINT_PREQUANT
				sum += prequant_midpoint;
#endif
				sum *= multiplier; // quantize
				sum >>= 16;
			}

			tmp = sum;
			sum -= lastsum;
			lastsum = tmp;

			// The lowpass prescale should be zero
			//assert(lowscale == 0);

			lowlow_row_ptr[column] = SATURATE(sum);

			// Apply the highpass vertical filter to the lowpass horizontal results
			sum  =  5 * lowpass[0][column];
			sum -= 11 * lowpass[1][column];
			sum +=  4 * lowpass[2][column];
			sum +=  4 * lowpass[3][column];
			sum -=  1 * lowpass[4][column];
			sum -=  1 * lowpass[5][column];
			sum += ROUNDING(sum,8);
			sum = DivideByShift(sum, 3);
			highlow_buffer[column] = SATURATE(sum);

			// Apply the lowpass vertical filter to the highpass horizontal results
			sum  = highpass[0][column];
			sum += highpass[1][column];
			lowhigh_buffer[column] = SATURATE(sum);

			// Apply the highpass vertical filter to the highpass horizontal results
			sum  =  5 * highpass[0][column];
			sum -= 11 * highpass[1][column];
			sum +=  4 * highpass[2][column];
			sum +=  4 * highpass[3][column];
			sum -=  1 * highpass[4][column];
			sum -=  1 * highpass[5][column];
			sum += ROUNDING(sum,8);
			sum = DivideByShift(sum, 3);
			highhigh_buffer[column] = SATURATE(sum);
		}
	}



	// Quantize the first row of results for each 16-bit output band
	QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);


	// Advance to the next output rows
	lowlow_row_ptr += lowlow_pitch;
	highlow_row_ptr += highlow_pitch;
	lowhigh_row_ptr += lowhigh_pitch;
	highhigh_row_ptr += highhigh_pitch;

	row += 2;								// Advance the row being processed

	for (; row < last_row; row += 2)
	{
		int lastsumvalue = 0;

		// Start at the first column
		column = 0;


		lastsum = lowlow_row_ptr[column-1];
		// Process the remaining pixels to the end of the row
		for (; column < output_width; column++)
		{
			int32_t sum,tmp;

			// Apply the lowpass vertical filter to the lowpass horizontal results
			sum  = lowpass[2][column];
			sum += lowpass[3][column];

			if(sum < 0)
			{
				sum = -sum;
#if MIDPOINT_PREQUANT
				sum += prequant_midpoint;
#endif
				sum *= multiplier; // quantize
				sum >>= 16;
				sum = -sum;
			}
			else
			{
#if MIDPOINT_PREQUANT
				sum += prequant_midpoint;
#endif
				sum *= multiplier; // quantize
				sum >>= 16;
			}

			tmp = sum;
			sum -= lastsum;
			lastsum = tmp;

			lowlow_row_ptr[column] = SATURATE(sum);

			// Apply the highpass vertical filter to the lowpass horizontal results
			sum  = -1 * lowpass[0][column];
			sum += -1 * lowpass[1][column];
			sum +=  1 * lowpass[4][column];
			sum +=  1 * lowpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * lowpass[2][column];
			sum += -1 * lowpass[3][column];

			highlow_buffer[column] = (sum);

			// Apply the lowpass vertical filter to the highpass horizontal results
			sum  = highpass[2][column];
			sum += highpass[3][column];
			lowhigh_buffer[column] = (sum);

			// Apply the highpass vertical filter to the highpass horizontal results
			sum  = -1 * highpass[0][column];
			sum += -1 * highpass[1][column];
			sum +=  1 * highpass[4][column];
			sum +=  1 * highpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * highpass[2][column];
			sum += -1 * highpass[3][column];
			highhigh_buffer[column] = (sum);
		}

		if (row < (last_row - 2))
		{
			// Rotate the horizontal filter results by two rows
			PIXEL *temp0 = lowpass[0];
			PIXEL *temp1 = lowpass[1];
			PIXEL *high0 = highpass[0];
			PIXEL *high1 = highpass[1];

			for (k = 0; k < buffer_row_count - 2; k++) {
				lowpass[k] = lowpass[k+2];
				highpass[k] = highpass[k+2];
			}

			lowpass[buffer_row_count - 2] = temp0;
			lowpass[buffer_row_count - 1] = temp1;
			highpass[buffer_row_count - 2] = high0;
			highpass[buffer_row_count - 1] = high1;

			// Compute the next two rows of horizontal filter results
			for (; k < buffer_row_count; k++) {
				//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
				//FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, NULL);
				FilterHorizontalRow16s(rowptr, lowpass[k], highpass[k], roi.width);
				rowptr += input_pitch;
			}
		}


		QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);

		// Advance to the next output rows
		lowlow_row_ptr += lowlow_pitch;
		highlow_row_ptr += highlow_pitch;
		lowhigh_row_ptr += lowhigh_pitch;
		highhigh_row_ptr += highhigh_pitch;
	}

	// Should have left the loop at the last row
	assert(row == last_row);

	// Use the border filters for the last row
	lastsum = 0;
	for (column = 0; column < output_width; column++)
	{
		int32_t sum,tmp;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[4][column];
		sum += lowpass[5][column];

		if(sum < 0)
		{
			sum = -sum;
#if MIDPOINT_PREQUANT
			sum += prequant_midpoint;
#endif
			sum *= multiplier; // quantize
			sum >>= 16;
			sum = -sum;
		}
		else
		{
#if MIDPOINT_PREQUANT
			sum += prequant_midpoint;
#endif
			sum *= multiplier; // quantize
			sum >>= 16;
		}

		tmp = sum;
		sum -= lastsum;
		lastsum = tmp;

		// The lowpass prescale should be zero
		//assert(lowscale == 0);

		lowlow_row_ptr[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  = 11 * lowpass[4][column];
		sum -=  5 * lowpass[5][column];
		sum -=  4 * lowpass[3][column];
		sum -=  4 * lowpass[2][column];
		sum +=  1 * lowpass[1][column];
		sum +=  1 * lowpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[4][column];
		sum += highpass[5][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  = 11 * highpass[4][column];
		sum -=  5 * highpass[5][column];
		sum -=  4 * highpass[3][column];
		sum -=  4 * highpass[2][column];
		sum +=  1 * highpass[1][column];
		sum +=  1 * highpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

	// Quantize the first row of results for each 16-bit output band
	QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
}

void FilterSpatialQuantDifferenceLL16s(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant)
{
	g_cfhd_simd.filter_spatial_quant_difference_ll16s(input_image, input_pitch, lowlow_band, lowlow_pitch, lowhigh_band, lowhigh_pitch, highlow_band, highlow_pitch, highhigh_band, highhigh_pitch, buffer, buffer_size, roi, quantization, midpoint_prequant);
}



#if 0 // FilterSpatialPrescaleQuant16s() removed







void FilterSpatialPrescaleQuant16s(PIXEL *input_image, int input_pitch,
								   PIXEL *lowlow_band, int lowlow_pitch,
								   PIXEL *lowhigh_band, int lowhigh_pitch,
								   PIXEL *highlow_band, int highlow_pitch,
								   PIXEL *highhigh_band, int highhigh_pitch,
								   PIXEL *buffer, size_t buffer_size, ROI roi,
								   int quantization[4])
{
	PIXEL *rowptr = input_image;

	// Six rows of lowpass and highpass horizontal results
	PIXEL *lowpass[6];
	PIXEL *highpass[6];

	PIXEL *lowlow_buffer;
	PIXEL *lowhigh_buffer;
	PIXEL *highlow_buffer;
	PIXEL *highhigh_buffer;

	int lowlow_quantization;
	int lowhigh_quantization;
	int highlow_quantization;
	int highhigh_quantization;

	// Change the highpass output bands to be 8-bit pixels //

#if _HIGHPASS_8S
	PIXEL16S *lowlow_row_ptr = lowlow_band;
	PIXEL8S *lowhigh_row_ptr = (PIXEL8S *)lowhigh_band;
	PIXEL8S *highlow_row_ptr = (PIXEL8S *)highlow_band;
	PIXEL8S *highhigh_row_ptr = (PIXEL8S *)highhigh_band;
#else
	PIXEL *lowlow_row_ptr = lowlow_band;
	PIXEL *lowhigh_row_ptr = lowhigh_band;
	PIXEL *highlow_row_ptr = highlow_band;
	PIXEL *highhigh_row_ptr = highhigh_band;
#endif

	int last_row = roi.height - 2;
	int output_width;
	size_t output_buffer_size;
	int output_buffer_width;
	PIXEL *bufptr;
	const int buffer_row_count = sizeof(lowpass)/sizeof(lowpass[0]);
	PIXEL *prescaling_buffer;
	size_t prescaling_buffer_size;
	int prescaling_buffer_width;
	int row, column;
	int k;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	lowlow_pitch /= sizeof(PIXEL);
#if _HIGHPASS_8S
	lowhigh_pitch /= sizeof(PIXEL8S);
	highlow_pitch /= sizeof(PIXEL8S);
	highhigh_pitch /= sizeof(PIXEL8S);
#else
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
#endif

	if (quantization != NULL)
	{
		lowlow_quantization = quantization[0];
		lowhigh_quantization = quantization[1];
		highlow_quantization = quantization[2];
		highhigh_quantization = quantization[3];
	}
	else
	{
		lowlow_quantization = 1;
		lowhigh_quantization = 1;
		highlow_quantization = 1;
		highhigh_quantization = 1;
	}

	// Must have an even number of rows
	assert((roi.height % 2) == 0);

	// Must have an even number of columns
	assert((roi.width % 2) == 0);

	// Compute the width of each row of horizontal filter output
	output_width = roi.width/2;

	// Compute the size of each row of horizontal filter output in bytes
	output_buffer_size = output_width * sizeof(PIXEL);

	// Round up the buffer size to an integer number of cache lines
	output_buffer_size = ALIGN(output_buffer_size, _CACHE_LINE_SIZE);

	// Compute the size of the buffer for prescaling the input rows to avoid overflow
	prescaling_buffer_size = roi.width * sizeof(PIXEL);

	// Round tp the buffer size to an integer number of cache lines
	prescaling_buffer_size = ALIGN(prescaling_buffer_size, _CACHE_LINE_SIZE);

#if _QUANTIZE_SPATIAL_LOWPASS
	// The buffer must be large enough for 16 output rows plus the prescaling buffer
	assert(buffer_size >= ((16 * output_buffer_size) + prescaling_buffer_size));
#else
	// The buffer must be large enough for 15 output rows plus the prescaling buffer
	assert(buffer_size >= ((15 * output_buffer_size) + prescaling_buffer_size));
#endif

	// Computed the allocated width of each buffer
	output_buffer_width = output_buffer_size / sizeof(PIXEL);

	// Compute the allocated width of the prescaling buffer
	prescaling_buffer_width = prescaling_buffer_size / sizeof(PIXEL);

	// Start allocating intermediate buffers at the beginning of the supplied buffer
	bufptr = buffer;

	// Allocate space in the buffer for prescaling the input coefficients
	prescaling_buffer = bufptr;		bufptr += prescaling_buffer_width;

	// Allocate space in the buffer for the horizontal filter results
	for (k = 0; k < buffer_row_count; k++) {
		lowpass[k] = bufptr;		bufptr += output_buffer_width;
		highpass[k] = bufptr;		bufptr += output_buffer_width;
	}

	// Allocate space in the buffer for the pre-quantized coefficients
#if _QUANTIZE_SPATIAL_LOWPASS
	lowlow_buffer = bufptr;			bufptr += output_buffer_width;
#endif
	lowhigh_buffer = bufptr;		bufptr += output_buffer_width;
	highlow_buffer = bufptr;		bufptr += output_buffer_width;
	highhigh_buffer = bufptr;		bufptr += output_buffer_width;

	// Compute the first six rows of horizontal filter output
	for (k = 0; k < buffer_row_count; k++) {
		FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, prescaling_buffer);
		rowptr += input_pitch;
	}


	// Need to optimize the first and last row calculations //

	// Use border filters for the first row
	row = 0;

	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[0][column];
		sum += lowpass[1][column];
#if _QUANTIZE_SPATIAL_LOWPASS
		lowlow_buffer[column] = SATURATE(sum);
#else
		lowlow_row_ptr[column] = SATURATE(sum);
#endif
		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  =  5 * lowpass[0][column];
		sum -= 11 * lowpass[1][column];
		sum +=  4 * lowpass[2][column];
		sum +=  4 * lowpass[3][column];
		sum -=  1 * lowpass[4][column];
		sum -=  1 * lowpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[0][column];
		sum += highpass[1][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  =  5 * highpass[0][column];
		sum -= 11 * highpass[1][column];
		sum +=  4 * highpass[2][column];
		sum +=  4 * highpass[3][column];
		sum -=  1 * highpass[4][column];
		sum -=  1 * highpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

#if _HIGHPASS_8S
#if _QUANTIZE_SPATIAL_LOWPASS
	// Quantize the 16-bit lowpass coefficients
	QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization);
#endif
	// Quantize the first row of results for each 8-bit output band
	QuantizeRow16sTo8s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
	QuantizeRow16sTo8s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
	QuantizeRow16sTo8s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#else
	// Quantize the first row of results for each 16-bit output band
#if _QUANTIZE_SPATIAL_LOWPASS
	QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization);
#endif
	QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
	QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
	QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#endif

#if 0
	// Advance to the next pair of input rows if not using the SIMD code since the
	// SIMD version uses the first two rows again to compute the second output row

	{
		// Rotate the horizontal filter results by two rows
		PIXEL *temp0 = lowpass[0];
		PIXEL *temp1 = lowpass[1];
		PIXEL *high0 = highpass[0];
		PIXEL *high1 = highpass[1];

		for (k = 0; k < buffer_row_count - 2; k++) {
			lowpass[k] = lowpass[k+2];
			highpass[k] = highpass[k+2];
		}

		lowpass[buffer_row_count - 2] = temp0;
		lowpass[buffer_row_count - 1] = temp1;
		highpass[buffer_row_count - 2] = high0;
		highpass[buffer_row_count - 1] = high1;

		// Compute the next two rows of horizontal filter results
		for (; k < buffer_row_count; k++) {
			//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
			FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, prescaling_buffer);
			rowptr += input_pitch;
		}
	}
#endif

	// Advance to the next output rows
	lowlow_row_ptr += lowlow_pitch;
	highlow_row_ptr += highlow_pitch;
	lowhigh_row_ptr += lowhigh_pitch;
	highhigh_row_ptr += highhigh_pitch;

	row += 2;								// Advance the row being processed

	for (; row < last_row; row += 2)
	{
		// Start at the first column
		column = 0;

		// Check that the input and output addresses are properly aligned
		for (k = 0; k < buffer_row_count; k++) {
			assert(ISALIGNED16(lowpass[k]));
			assert(ISALIGNED16(highpass[k]));
		}
		assert(ISALIGNED16(lowlow_ptr));
		assert(ISALIGNED16(lowhigh_ptr));
		assert(ISALIGNED16(highlow_ptr));
		assert(ISALIGNED16(highhigh_ptr));


		// Process the remaining pixels to the end of the row
		for (; column < output_width; column++)
		{
			int32_t sum;

			// Apply the lowpass vertical filter to the lowpass horizontal results
			sum  = lowpass[2][column];
			sum += lowpass[3][column];
#if _QUANTIZE_SPATIAL_LOWPASS
			lowlow_buffer[column] = SATURATE(sum);
#else
			lowlow_row_ptr[column] = SATURATE(sum);
#endif
			// Apply the highpass vertical filter to the lowpass horizontal results
			sum  = -1 * lowpass[0][column];
			sum += -1 * lowpass[1][column];
			sum +=  1 * lowpass[4][column];
			sum +=  1 * lowpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * lowpass[2][column];
			sum += -1 * lowpass[3][column];

			highlow_buffer[column] = (sum);

			// Apply the lowpass vertical filter to the highpass horizontal results
			sum  = highpass[2][column];
			sum += highpass[3][column];
			lowhigh_buffer[column] = (sum);

			// Apply the highpass vertical filter to the highpass horizontal results
			sum  = -1 * highpass[0][column];
			sum += -1 * highpass[1][column];
			sum +=  1 * highpass[4][column];
			sum +=  1 * highpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * highpass[2][column];
			sum += -1 * highpass[3][column];
			highhigh_buffer[column] = (sum);
		}

		if (row < (last_row - 2))
		{
			// Rotate the horizontal filter results by two rows
			PIXEL *temp0 = lowpass[0];
			PIXEL *temp1 = lowpass[1];
			PIXEL *high0 = highpass[0];
			PIXEL *high1 = highpass[1];

			for (k = 0; k < buffer_row_count - 2; k++) {
				lowpass[k] = lowpass[k+2];
				highpass[k] = highpass[k+2];
			}

			lowpass[buffer_row_count - 2] = temp0;
			lowpass[buffer_row_count - 1] = temp1;
			highpass[buffer_row_count - 2] = high0;
			highpass[buffer_row_count - 1] = high1;

			// Compute the next two rows of horizontal filter results
			for (; k < buffer_row_count; k++) {
				//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
				FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, prescaling_buffer);
				rowptr += input_pitch;
			}
		}

#if _HIGHPASS_8S
#if _QUANTIZE_SPATIAL_LOWPASS
		// Quantize the current row 16-bit lowpass coefficients
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization);
#endif
		// Quantize the current row of results for each 8-bit highpass band
		QuantizeRow16sTo8s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
		QuantizeRow16sTo8s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
		QuantizeRow16sTo8s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#else
		// Quantize the current row of results for each 16-bit output band
#if _QUANTIZE_SPATIAL_LOWPASS
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization);
#endif
		QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
		QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
		QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#endif

		// Advance to the next output rows
		lowlow_row_ptr += lowlow_pitch;
		highlow_row_ptr += highlow_pitch;
		lowhigh_row_ptr += lowhigh_pitch;
		highhigh_row_ptr += highhigh_pitch;
	}

	// Should have left the loop at the last row
	assert(row == last_row);

	// Use the border filters for the last row
	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[4][column];
		sum += lowpass[5][column];
#if _QUANTIZE_SPATIAL_LOWPASS
		lowlow_buffer[column] = SATURATE(sum);
#else
		lowlow_row_ptr[column] = SATURATE(sum);
#endif
		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  = 11 * lowpass[4][column];
		sum -=  5 * lowpass[5][column];
		sum -=  4 * lowpass[3][column];
		sum -=  4 * lowpass[2][column];
		sum +=  1 * lowpass[1][column];
		sum +=  1 * lowpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[4][column];
		sum += highpass[5][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  = 11 * highpass[4][column];
		sum -=  5 * highpass[5][column];
		sum -=  4 * highpass[3][column];
		sum -=  4 * highpass[2][column];
		sum +=  1 * highpass[1][column];
		sum +=  1 * highpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

#if _HIGHPASS_8S
#if _QUANTIZE_SPATIAL_LOWPASS
		// Quantize the last row of 16-bit lowpass coefficients
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization);
#endif
		// Quantize the last row of results for each 8-bit highpass band
		QuantizeRow16sTo8s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
		QuantizeRow16sTo8s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
		QuantizeRow16sTo8s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#else
		// Quantize the last row of results for each 16-bit output band
#if _QUANTIZE_SPATIAL_LOWPASS
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization);
#endif
		QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
		QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
		QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#endif

	//_mm_empty();	// Clear the mmx register state
}


#endif //0  FilterSpatialPrescaleQuant16s() removed



// Forward spatial wavelet transform with prescaling for 10-bit video sources
// (Pentium 4 version only)
//#if BUILD_PROSPECT//10-bit for everyone

void FilterSpatialV210Quant16s_scalar(PIXEL *input_image, int input_pitch,
							   PIXEL *lowlow_band, int lowlow_pitch,
							   PIXEL *lowhigh_band, int lowhigh_pitch,
							   PIXEL *highlow_band, int highlow_pitch,
							   PIXEL *highhigh_band, int highhigh_pitch,
							   PIXEL *buffer, size_t buffer_size, ROI roi,
							   int quantization[4],
							   int midpoint_prequant)
{
	PIXEL *rowptr = input_image;

	// Six rows of lowpass and highpass horizontal results
	PIXEL *lowpass[6];
	PIXEL *highpass[6];

	PIXEL *lowhigh_buffer;
	PIXEL *highlow_buffer;
	PIXEL *highhigh_buffer;

	int lowlow_quantization;
	int lowhigh_quantization;
	int highlow_quantization;
	int highhigh_quantization;

	// Change the highpass output bands to be 8-bit pixels //

#if _HIGHPASS_8S
	PIXEL16S *lowlow_row_ptr = lowlow_band;
	PIXEL8S *lowhigh_row_ptr = (PIXEL8S *)lowhigh_band;
	PIXEL8S *highlow_row_ptr = (PIXEL8S *)highlow_band;
	PIXEL8S *highhigh_row_ptr = (PIXEL8S *)highhigh_band;
#else
	PIXEL *lowlow_row_ptr = lowlow_band;
	PIXEL *lowhigh_row_ptr = lowhigh_band;
	PIXEL *highlow_row_ptr = highlow_band;
	PIXEL *highhigh_row_ptr = highhigh_band;
#endif

	int last_row = roi.height - 2;
	int output_width;
	size_t output_buffer_size;
	int output_buffer_width;
	PIXEL *bufptr;
	const int buffer_row_count = sizeof(lowpass)/sizeof(lowpass[0]);
	PIXEL *prescaling_buffer;
	size_t prescaling_buffer_size;
	int prescaling_buffer_width;
	int row, column;
	int k;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	lowlow_pitch /= sizeof(PIXEL);
#if _HIGHPASS_8S
	lowhigh_pitch /= sizeof(PIXEL8S);
	highlow_pitch /= sizeof(PIXEL8S);
	highhigh_pitch /= sizeof(PIXEL8S);
#else
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
#endif

	if (quantization != NULL)
	{
		lowlow_quantization = quantization[0];
		lowhigh_quantization = quantization[1];
		highlow_quantization = quantization[2];
		highhigh_quantization = quantization[3];
	}
	else
	{
		lowlow_quantization = 1;
		lowhigh_quantization = 1;
		highlow_quantization = 1;
		highhigh_quantization = 1;
	}

	// Must have an even number of rows
	assert((roi.height % 2) == 0);

	// Must have an even number of columns
	assert((roi.width % 2) == 0);

	// Compute the width of each row of horizontal filter output
	output_width = roi.width/2;

	// Compute the size of each row of horizontal filter output in bytes
	output_buffer_size = output_width * sizeof(PIXEL);

	// Round up the buffer size to an integer number of cache lines
	output_buffer_size = ALIGN(output_buffer_size, _CACHE_LINE_SIZE);

	// Compute the size of the buffer for prescaling the input rows to avoid overflow
	prescaling_buffer_size = roi.width * sizeof(PIXEL);

	// Round tp the buffer size to an integer number of cache lines
	prescaling_buffer_size = ALIGN(prescaling_buffer_size, _CACHE_LINE_SIZE);

#if _QUANTIZE_SPATIAL_LOWPASS
	// The buffer must be large enough for twelve rows plus the prescaling buffer
	assert(buffer_size >= ((12 * output_buffer_size) + prescaling_buffer_size));
#else
	// The buffer must be large enough for eleven rows plus the prescaling buffer
	assert(buffer_size >= ((11 * output_buffer_size) + prescaling_buffer_size));
#endif

	// Computed the allocated width of each buffer
	output_buffer_width = (int)output_buffer_size / sizeof(PIXEL);

	// Compute the allocated width of the prescaling buffer
	prescaling_buffer_width = (int)prescaling_buffer_size / sizeof(PIXEL);

	// Start allocating intermediate buffers at the beginning of the supplied buffer
	bufptr = buffer;

	// Allocate space in the buffer for prescaling the input coefficients
	prescaling_buffer = bufptr;		bufptr += prescaling_buffer_width;

	// Allocate space in the buffer for the horizontal filter results
	for (k = 0; k < buffer_row_count; k++) {
		lowpass[k] = bufptr;		bufptr += output_buffer_width;
		highpass[k] = bufptr;		bufptr += output_buffer_width;
	}

	// Allocate space in the buffer for the pre-quantized coefficients
#if _QUANTIZE_SPATIAL_LOWPASS
	lowlow_buffer = bufptr;			bufptr += output_buffer_width;
#endif
	lowhigh_buffer = bufptr;		bufptr += output_buffer_width;
	highlow_buffer = bufptr;		bufptr += output_buffer_width;
	highhigh_buffer = bufptr;		bufptr += output_buffer_width;

	// Compute the first six rows of horizontal filter output
	for (k = 0; k < buffer_row_count; k++) {
		FilterHorizontalRow10bit16s(rowptr, lowpass[k], highpass[k], roi.width, prescaling_buffer);
		rowptr += input_pitch;
	}


	/***** Need to optimize the first and last row calculations *****/

	// Use border filters for the first row
	row = 0;

	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[0][column];
		sum += lowpass[1][column];
#if _QUANTIZE_SPATIAL_LOWPASS
		lowlow_buffer[column] = SATURATE(sum);
#else
		lowlow_row_ptr[column] = SATURATE(sum);
#endif
		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  =  5 * lowpass[0][column];
		sum -= 11 * lowpass[1][column];
		sum +=  4 * lowpass[2][column];
		sum +=  4 * lowpass[3][column];
		sum -=  1 * lowpass[4][column];
		sum -=  1 * lowpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[0][column];
		sum += highpass[1][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  =  5 * highpass[0][column];
		sum -= 11 * highpass[1][column];
		sum +=  4 * highpass[2][column];
		sum +=  4 * highpass[3][column];
		sum -=  1 * highpass[4][column];
		sum -=  1 * highpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

#if _HIGHPASS_8S
#if _QUANTIZE_SPATIAL_LOWPASS
	// Quantize the 16-bit lowpass coefficients
	QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
#endif
	// Quantize the first row of results for each 8-bit output band
	QuantizeRow16sTo8s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
	QuantizeRow16sTo8s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
	QuantizeRow16sTo8s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#else
	// Quantize the first row of results for each 16-bit output band
#if _QUANTIZE_SPATIAL_LOWPASS
	QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
#endif
	QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
#endif

#if 0
	// Advance to the next pair of input rows if not using the SIMD code since the
	// SIMD version uses the first two rows again to compute the second output row

	{
		// Rotate the horizontal filter results by two rows
		PIXEL *temp0 = lowpass[0];
		PIXEL *temp1 = lowpass[1];
		PIXEL *high0 = highpass[0];
		PIXEL *high1 = highpass[1];

		for (k = 0; k < buffer_row_count - 2; k++) {
			lowpass[k] = lowpass[k+2];
			highpass[k] = highpass[k+2];
		}

		lowpass[buffer_row_count - 2] = temp0;
		lowpass[buffer_row_count - 1] = temp1;
		highpass[buffer_row_count - 2] = high0;
		highpass[buffer_row_count - 1] = high1;

		// Compute the next two rows of horizontal filter results
		for (; k < buffer_row_count; k++) {
			//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
			FilterHorizontalRow10bit16s(rowptr, lowpass[k], highpass[k], roi.width, prescaling_buffer);
			rowptr += input_pitch;
		}
	}
#endif

	// Advance to the next output rows
	lowlow_row_ptr += lowlow_pitch;
	highlow_row_ptr += highlow_pitch;
	lowhigh_row_ptr += lowhigh_pitch;
	highhigh_row_ptr += highhigh_pitch;

	row += 2;								// Advance the row being processed

	for (; row < last_row; row += 2)
	{
		// Start at the first column
		column = 0;

		// Check that the input and output addresses are properly aligned
		for (k = 0; k < buffer_row_count; k++) {
			assert(ISALIGNED16(lowpass[k]));
			assert(ISALIGNED16(highpass[k]));
		}


		// Process the remaining pixels to the end of the row
		for (; column < output_width; column++)
		{
			int32_t sum;

			// Apply the lowpass vertical filter to the lowpass horizontal results
			sum  = lowpass[2][column];
			sum += lowpass[3][column];

			// Scale the lowpass result to eliminate overflows in the vertical transform
			sum >>= V210_VERTICAL_SHIFT;

#if _QUANTIZE_SPATIAL_LOWPASS
			lowlow_buffer[column] = SATURATE(sum);
#else
			lowlow_row_ptr[column] = SATURATE(sum);
#endif
			// Apply the highpass vertical filter to the lowpass horizontal results
			sum  = -1 * lowpass[0][column];
			sum += -1 * lowpass[1][column];
			sum +=  1 * lowpass[4][column];
			sum +=  1 * lowpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * lowpass[2][column];
			sum += -1 * lowpass[3][column];

			highlow_buffer[column] = (sum);

			// Apply the lowpass vertical filter to the highpass horizontal results
			sum  = highpass[2][column];
			sum += highpass[3][column];
			lowhigh_buffer[column] = (sum);

			// Apply the highpass vertical filter to the highpass horizontal results
			sum  = -1 * highpass[0][column];
			sum += -1 * highpass[1][column];
			sum +=  1 * highpass[4][column];
			sum +=  1 * highpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * highpass[2][column];
			sum += -1 * highpass[3][column];
			highhigh_buffer[column] = (sum);
		}

		if (row < (last_row - 2))
		{
			// Rotate the horizontal filter results by two rows
			PIXEL *temp0 = lowpass[0];
			PIXEL *temp1 = lowpass[1];
			PIXEL *high0 = highpass[0];
			PIXEL *high1 = highpass[1];

			for (k = 0; k < buffer_row_count - 2; k++) {
				lowpass[k] = lowpass[k+2];
				highpass[k] = highpass[k+2];
			}

			lowpass[buffer_row_count - 2] = temp0;
			lowpass[buffer_row_count - 1] = temp1;
			highpass[buffer_row_count - 2] = high0;
			highpass[buffer_row_count - 1] = high1;

			// Compute the next two rows of horizontal filter results
			for (; k < buffer_row_count; k++) {
				//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
				FilterHorizontalRow10bit16s(rowptr, lowpass[k], highpass[k], roi.width, prescaling_buffer);
				rowptr += input_pitch;
			}
		}

#if _HIGHPASS_8S
#if _QUANTIZE_SPATIAL_LOWPASS
		// Quantize the current row 16-bit lowpass coefficients
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
#endif
		// Quantize the current row of results for each 8-bit highpass band
		QuantizeRow16sTo8s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
		QuantizeRow16sTo8s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
		QuantizeRow16sTo8s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#else
		// Quantize the current row of results for each 16-bit output band
#if _QUANTIZE_SPATIAL_LOWPASS
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
#endif
		QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
#endif

		// Advance to the next output rows
		lowlow_row_ptr += lowlow_pitch;
		highlow_row_ptr += highlow_pitch;
		lowhigh_row_ptr += lowhigh_pitch;
		highhigh_row_ptr += highhigh_pitch;
	}

	// Should have left the loop at the last row
	assert(row == last_row);

	// Use the border filters for the last row
	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[4][column];
		sum += lowpass[5][column];
#if _QUANTIZE_SPATIAL_LOWPASS
		lowlow_buffer[column] = SATURATE(sum);
#else
		lowlow_row_ptr[column] = SATURATE(sum);
#endif
		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  = 11 * lowpass[4][column];
		sum -=  5 * lowpass[5][column];
		sum -=  4 * lowpass[3][column];
		sum -=  4 * lowpass[2][column];
		sum +=  1 * lowpass[1][column];
		sum +=  1 * lowpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[4][column];
		sum += highpass[5][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  = 11 * highpass[4][column];
		sum -=  5 * highpass[5][column];
		sum -=  4 * highpass[3][column];
		sum -=  4 * highpass[2][column];
		sum +=  1 * highpass[1][column];
		sum +=  1 * highpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

#if _HIGHPASS_8S
#if _QUANTIZE_SPATIAL_LOWPASS
		// Quantize the last row of 16-bit lowpass coefficients
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
#endif
		// Quantize the last row of results for each 8-bit highpass band
		QuantizeRow16sTo8s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization);
		QuantizeRow16sTo8s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization);
		QuantizeRow16sTo8s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization);
#else
		// Quantize the last row of results for each 16-bit output band
#if _QUANTIZE_SPATIAL_LOWPASS
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization, midpoint_prequant);
#endif
		QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
#endif
}

void FilterSpatialV210Quant16s(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant)
{
	g_cfhd_simd.filter_spatial_v210_quant16s(input_image, input_pitch, lowlow_band, lowlow_pitch, lowhigh_band, lowhigh_pitch, highlow_band, highlow_pitch, highhigh_band, highhigh_pitch, buffer, buffer_size, roi, quantization, midpoint_prequant);
}
//#endif //p4



#if _HIGHPASS_CODED

// Compute the forward spatial transform, quantize the coefficients, and encode
// the quantized coefficients using runs of zeros and variable length coding.
// Note that this routine is generic MMX, also need to code version for SSE2.
// The routine was adapted from FilterSpatialPrescaleQuant16s and may still include
// prescaling.

void FilterSpatialQuant16sToCoded(ENCODER *encoder,
								  PIXEL *input_image, int input_pitch,
								  PIXEL *lowlow_band, int lowlow_pitch,
								  PIXEL *lowhigh_band, int lowhigh_pitch,
								  PIXEL *highlow_band, int highlow_pitch,
								  PIXEL *highhigh_band, int highhigh_pitch,
								  PIXEL *buffer, size_t buffer_size, ROI roi,
								  int quantization[4], int coded_size[4])
{
	PIXEL *rowptr = input_image;

	// Six rows of lowpass and highpass horizontal results
	PIXEL *lowpass[6];
	PIXEL *highpass[6];

	PIXEL *lowlow_buffer;
	PIXEL *lowhigh_buffer;
	PIXEL *highlow_buffer;
	PIXEL *highhigh_buffer;

	int lowlow_quantization;
	int lowhigh_quantization;
	int highlow_quantization;
	int highhigh_quantization;

	PIXEL *lowlow_row_ptr = lowlow_band;

	BITSTREAM lowhigh_stream;
	BITSTREAM highlow_stream;
	BITSTREAM highhigh_stream;

	int lowhigh_gap;
	int highlow_gap;
	int highhigh_gap;

	int lowhigh_zero_count = 0;
	int highlow_zero_count = 0;
	int highhigh_zero_count = 0;

	int last_row = roi.height - 2;
	int output_width;
	size_t output_buffer_size;
	int output_buffer_width;
	PIXEL *bufptr;
	const int buffer_row_count = sizeof(lowpass)/sizeof(lowpass[0]);
	//PIXEL *prescaling_buffer;
	//size_t prescaling_buffer_size;
	//int prescaling_buffer_width;
	int row, column;
	int k;

	// Compute the size of the highpass bands
	int output_height = roi.height/2;
	size_t lowhigh_band_size = lowhigh_pitch * output_height;
	size_t highlow_band_size = highlow_pitch * output_height;
	size_t highhigh_band_size = highhigh_pitch * output_height;

	// Compute the width of each row of horizontal filter output
	assert((roi.width % 2) == 0);
	output_width = roi.width/2;

	// Convert pitch from bytes to pixels
	input_pitch /= sizeof(PIXEL);
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);

	// Compute the gaps at the end of each band of highpass coefficients
	lowhigh_gap = lowhigh_pitch - output_width;
	highlow_gap = highlow_pitch - output_width;
	highhigh_gap = highhigh_pitch - output_width;

	if (quantization != NULL)
	{
		lowlow_quantization = quantization[0];
		lowhigh_quantization = quantization[1];
		highlow_quantization = quantization[2];
		highhigh_quantization = quantization[3];
	}
	else
	{
		lowlow_quantization = 1;
		lowhigh_quantization = 1;
		highlow_quantization = 1;
		highhigh_quantization = 1;
	}

	// Must have an even number of rows
	assert((roi.height % 2) == 0);

	// Must have an even number of columns
	assert((roi.width % 2) == 0);

	// Compute the size of each row of horizontal filter output in bytes
	output_buffer_size = output_width * sizeof(PIXEL);

	// Round up the buffer size to an integer number of cache lines
	output_buffer_size = ALIGN(output_buffer_size, _CACHE_LINE_SIZE);

	// Compute the size of the buffer for prescaling the input rows to avoid overflow
	prescaling_buffer_size = roi.width * sizeof(PIXEL);

	// Round tp the buffer size to an integer number of cache lines
	//prescaling_buffer_size = ALIGN(prescaling_buffer_size, _CACHE_LINE_SIZE);

#if _QUANTIZE_SPATIAL_LOWPASS
	// The buffer must be large enough for twelve rows plus the prescaling buffer
	assert(buffer_size >= ((12 * output_buffer_size) + prescaling_buffer_size));
#else
	// The buffer must be large enough for eleven rows plus the prescaling buffer
	assert(buffer_size >= ((11 * output_buffer_size) + prescaling_buffer_size));
#endif

	// Computed the allocated width of each buffer
	output_buffer_width = output_buffer_size / sizeof(PIXEL);

	// Compute the allocated width of the prescaling buffer
	//prescaling_buffer_width = prescaling_buffer_size / sizeof(PIXEL);

	// Start allocating intermediate buffers at the beginning of the supplied buffer
	bufptr = buffer;

	// Allocate space in the buffer for prescaling the input coefficients
	//prescaling_buffer = bufptr;		bufptr += prescaling_buffer_width;

	// Allocate space in the buffer for the horizontal filter results
	for (k = 0; k < buffer_row_count; k++) {
		lowpass[k] = bufptr;		bufptr += output_buffer_width;
		highpass[k] = bufptr;		bufptr += output_buffer_width;
	}

	// Allocate space in the buffer for the pre-quantized coefficients
#if _QUANTIZE_SPATIAL_LOWPASS
	lowlow_buffer = bufptr;			bufptr += output_buffer_width;
#endif
	lowhigh_buffer = bufptr;		bufptr += output_buffer_width;
	highlow_buffer = bufptr;		bufptr += output_buffer_width;
	highhigh_buffer = bufptr;		bufptr += output_buffer_width;

	// Initialize bitstream structures for the highpass bands
	InitBitstream(&lowhigh_stream);
	InitBitstream(&highlow_stream);
	InitBitstream(&highhigh_stream);

	// Bind the bitstreams to the highpass bands
	SetBitstreamBuffer(&lowhigh_stream, (uint8_t *)lowhigh_band, lowhigh_band_size, BITSTREAM_ACCESS_WRITE);
	SetBitstreamBuffer(&highlow_stream, (uint8_t *)highlow_band, highlow_band_size, BITSTREAM_ACCESS_WRITE);
	SetBitstreamBuffer(&highhigh_stream, (uint8_t *)highhigh_band, highhigh_band_size, BITSTREAM_ACCESS_WRITE);

	// Compute the first six rows of horizontal filter output
	for (k = 0; k < buffer_row_count; k++) {
		//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
		//FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, prescaling_buffer);
		FilterHorizontalRow16s(rowptr, lowpass[k], highpass[k], roi.width);
		rowptr += input_pitch;
	}


	// Need to optimize the first and last row calculations

	// Use border filters for the first row
	row = 0;

	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[0][column];
		sum += lowpass[1][column];
#if _QUANTIZE_SPATIAL_LOWPASS
		lowlow_buffer[column] = SATURATE(sum);
#else
		lowlow_row_ptr[column] = SATURATE(sum);
#endif
		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  =  5 * lowpass[0][column];
		sum -= 11 * lowpass[1][column];
		sum +=  4 * lowpass[2][column];
		sum +=  4 * lowpass[3][column];
		sum -=  1 * lowpass[4][column];
		sum -=  1 * lowpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[0][column];
		sum += highpass[1][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  =  5 * highpass[0][column];
		sum -= 11 * highpass[1][column];
		sum +=  4 * highpass[2][column];
		sum +=  4 * highpass[3][column];
		sum -=  1 * highpass[4][column];
		sum -=  1 * highpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

	// Quantize the first row of results for each 16-bit output band

#if _QUANTIZE_SPATIAL_LOWPASS
	QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization);
#endif

	QuantizeRow16sToCoded(encoder, &lowhigh_stream, lowhigh_buffer, output_width, lowhigh_gap,
						  lowhigh_quantization, &lowhigh_zero_count, FALSE);

	QuantizeRow16sToCoded(encoder, &highlow_stream, highlow_buffer, output_width, highlow_gap,
						  highlow_quantization, &highlow_zero_count, FALSE);

	QuantizeRow16sToCoded(encoder, &highhigh_stream, highhigh_buffer, output_width, highhigh_gap,
						  highhigh_quantization, &highhigh_zero_count, FALSE);

#if 0
	// Advance to the next pair of input rows if not using the SIMD code since the
	// SIMD version uses the first two rows again to compute the second output row

	{
		// Rotate the horizontal filter results by two rows
		PIXEL *temp0 = lowpass[0];
		PIXEL *temp1 = lowpass[1];
		PIXEL *high0 = highpass[0];
		PIXEL *high1 = highpass[1];

		for (k = 0; k < buffer_row_count - 2; k++) {
			lowpass[k] = lowpass[k+2];
			highpass[k] = highpass[k+2];
		}

		lowpass[buffer_row_count - 2] = temp0;
		lowpass[buffer_row_count - 1] = temp1;
		highpass[buffer_row_count - 2] = high0;
		highpass[buffer_row_count - 1] = high1;

		// Compute the next two rows of horizontal filter results
		for (; k < buffer_row_count; k++) {
			//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
			//FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, prescaling_buffer);
			FilterHorizontalRow16s(rowptr, lowpass[k], highpass[k], roi.width);
			rowptr += input_pitch;
		}
	}
#endif

	// Advance to the next output rows
	lowlow_row_ptr += lowlow_pitch;
	//highlow_row_ptr += highlow_pitch;
	//lowhigh_row_ptr += lowhigh_pitch;
	//highhigh_row_ptr += highhigh_pitch;

	row += 2;								// Advance the row being processed

	for (; row < last_row; row += 2)
	{
		// Start at the first column
		column = 0;


		// Process the remaining pixels to the end of the row
		for (; column < output_width; column++)
		{
			int32_t sum;

			// Apply the lowpass vertical filter to the lowpass horizontal results
			sum  = lowpass[2][column];
			sum += lowpass[3][column];
#if _QUANTIZE_SPATIAL_LOWPASS
			lowlow_buffer[column] = SATURATE(sum);
#else
			lowlow_row_ptr[column] = SATURATE(sum);
#endif
			// Apply the highpass vertical filter to the lowpass horizontal results
			sum  = -1 * lowpass[0][column];
			sum += -1 * lowpass[1][column];
			sum +=  8 * lowpass[2][column];
			sum += -8 * lowpass[3][column];
			sum +=  1 * lowpass[4][column];
			sum +=  1 * lowpass[5][column];
			sum += ROUNDING(sum,8);
			sum = DivideByShift(sum, 3);
			highlow_buffer[column] = SATURATE(sum);

			// Apply the lowpass vertical filter to the highpass horizontal results
			sum  = highpass[2][column];
			sum += highpass[3][column];
			lowhigh_buffer[column] = SATURATE(sum);

			// Apply the highpass vertical filter to the highpass horizontal results
			sum  = -1 * highpass[0][column];
			sum += -1 * highpass[1][column];
			sum +=  8 * highpass[2][column];
			sum += -8 * highpass[3][column];
			sum +=  1 * highpass[4][column];
			sum +=  1 * highpass[5][column];
			sum += ROUNDING(sum,8);
			sum = DivideByShift(sum, 3);
			highhigh_buffer[column] = SATURATE(sum);
		}

		if (row < (last_row - 2))
		{
			// Rotate the horizontal filter results by two rows
			PIXEL *temp0 = lowpass[0];
			PIXEL *temp1 = lowpass[1];
			PIXEL *high0 = highpass[0];
			PIXEL *high1 = highpass[1];

			for (k = 0; k < buffer_row_count - 2; k++) {
				lowpass[k] = lowpass[k+2];
				highpass[k] = highpass[k+2];
			}

			lowpass[buffer_row_count - 2] = temp0;
			lowpass[buffer_row_count - 1] = temp1;
			highpass[buffer_row_count - 2] = high0;
			highpass[buffer_row_count - 1] = high1;

			// Compute the next two rows of horizontal filter results
			for (; k < buffer_row_count; k++) {
				//SplitRow16s(rowptr, roi.width, lowpass[k], highpass[k]);
				//FilterHorizontalRowPrescaled16s(rowptr, lowpass[k], highpass[k], roi.width, prescaling_buffer);
				FilterHorizontalRow16s(rowptr, lowpass[k], highpass[k], roi.width);
				rowptr += input_pitch;
			}
		}

#if _QUANTIZE_SPATIAL_LOWPASS
		QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization);
#endif

		QuantizeRow16sToCoded(encoder, &lowhigh_stream, lowhigh_buffer, output_width, lowhigh_gap,
							  lowhigh_quantization, &lowhigh_zero_count, FALSE);

		QuantizeRow16sToCoded(encoder, &highlow_stream, highlow_buffer, output_width, highlow_gap,
							  highlow_quantization, &highlow_zero_count, FALSE);

		QuantizeRow16sToCoded(encoder, &highhigh_stream, highhigh_buffer, output_width, highhigh_gap,
							  highhigh_quantization, &highhigh_zero_count, FALSE);

		// Advance to the next output rows
		lowlow_row_ptr += lowlow_pitch;
		//highlow_row_ptr += highlow_pitch;
		//lowhigh_row_ptr += lowhigh_pitch;
		//highhigh_row_ptr += highhigh_pitch;
	}

	// Should have left the loop at the last row
	assert(row == last_row);

	// Use the border filters for the last row
	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[4][column];
		sum += lowpass[5][column];
#if _QUANTIZE_SPATIAL_LOWPASS
		lowlow_buffer[column] = SATURATE(sum);
#else
		lowlow_row_ptr[column] = SATURATE(sum);
#endif
		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  = 11 * lowpass[4][column];
		sum -=  5 * lowpass[5][column];
		sum -=  4 * lowpass[3][column];
		sum -=  4 * lowpass[2][column];
		sum +=  1 * lowpass[1][column];
		sum +=  1 * lowpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[4][column];
		sum += highpass[5][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  = 11 * highpass[4][column];
		sum -=  5 * highpass[5][column];
		sum -=  4 * highpass[3][column];
		sum -=  4 * highpass[2][column];
		sum +=  1 * highpass[1][column];
		sum +=  1 * highpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

#if _QUANTIZE_SPATIAL_LOWPASS
	QuantizeRow16sTo16s(lowlow_buffer, lowlow_row_ptr, output_width, lowlow_quantization);
#endif

	QuantizeRow16sToCoded(encoder, &lowhigh_stream, lowhigh_buffer, output_width, lowhigh_gap,
						  lowhigh_quantization, &lowhigh_zero_count, true);

	QuantizeRow16sToCoded(encoder, &highlow_stream, highlow_buffer, output_width, highlow_gap,
						  highlow_quantization, &highlow_zero_count, true);

	QuantizeRow16sToCoded(encoder, &highhigh_stream, highhigh_buffer, output_width, highhigh_gap,
						  highhigh_quantization, &highhigh_zero_count, true);

	// Check that the last runs of zeros has been placed in each stream
	assert(lowhigh_zero_count == 0);
	assert(highlow_zero_count == 0);
	assert(highhigh_zero_count == 0);

	// Append the band end codeword to the encoded coefficients
	FinishEncodeBand(&lowhigh_stream,encoder->band_end_code[encoder->active_codebook],encoder->band_end_size[encoder->active_codebook]);
	FinishEncodeBand(&highlow_stream,encoder->band_end_code[encoder->active_codebook],encoder->band_end_size[encoder->active_codebook]);
	FinishEncodeBand(&highhigh_stream,encoder->band_end_code[encoder->active_codebook],encoder->band_end_size[encoder->active_codebook]);

	// Flush the bitstreams
	FlushBitstream(&lowhigh_stream);
	FlushBitstream(&highlow_stream);
	FlushBitstream(&highhigh_stream);

	// Leave the bitstreams aligned on a tag word boundary
	AlignBitsTag(&lowhigh_stream);
	AlignBitsTag(&highlow_stream);
	AlignBitsTag(&highhigh_stream);

	// Record the size of each encoded band
	coded_size[0] = 0;
	coded_size[1] = BitstreamByteCount(&lowhigh_stream);
	coded_size[2] = BitstreamByteCount(&highlow_stream);
	coded_size[3] = BitstreamByteCount(&highhigh_stream);

	// Check that the encoded bands did not overflow the available space
	assert(coded_size[1] <= lowhigh_band_size);
	assert(coded_size[2] <= highlow_band_size);
	assert(coded_size[3] <= highhigh_band_size);
}

#endif








void FilterSpatialYUVQuant16s_scalar(uint8_t *input_data, int input_pitch,
							  PIXEL *lowlow_band, int lowlow_pitch,
							  PIXEL *lowhigh_band, int lowhigh_pitch,
							  PIXEL *highlow_band, int highlow_pitch,
							  PIXEL *highhigh_band, int highhigh_pitch,
							  PIXEL *buffer, size_t buffer_size, ROI roi,
							  int channel, int quantization[4], FRAME_INFO *frame, 
							  int precision, int limit_yuv, int conv_601_709,
							  int midpoint_prequant)
{
	uint8_t *rowptr = input_data;

	// Six rows of lowpass and highpass horizontal results
	PIXEL *lowpass[6];
	PIXEL *highpass[6];

	//PIXEL *lowlow_buffer;
	PIXEL *lowhigh_buffer;
	PIXEL *highlow_buffer;
	PIXEL *highhigh_buffer;

	int lowlow_quantization;
	int lowhigh_quantization;
	int highlow_quantization;
	int highhigh_quantization;

	// Pointers to the rows of coefficients in the wavelet bands
	PIXEL *lowlow_row_ptr = lowlow_band;
	PIXEL *lowhigh_row_ptr = lowhigh_band;
	PIXEL *highlow_row_ptr = highlow_band;
	PIXEL *highhigh_row_ptr = highhigh_band;

	int last_row = roi.height - 2;
	int output_width;
	size_t output_buffer_size;
	int output_buffer_width;
	PIXEL *bufptr;
	const int buffer_row_count = sizeof(lowpass)/sizeof(lowpass[0]);
	PIXEL *unpacking_buffer;
	size_t unpacking_buffer_size;
	int unpacking_buffer_width;
	int row, column;
	int k;

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);

	if (quantization != NULL)
	{
		lowlow_quantization = quantization[0];
		lowhigh_quantization = quantization[1];
		highlow_quantization = quantization[2];
		highhigh_quantization = quantization[3];
	}
	else
	{
		lowlow_quantization = 1;
		lowhigh_quantization = 1;
		highlow_quantization = 1;
		highhigh_quantization = 1;
	}

	// Must have an even number of rows
	assert((roi.height % 2) == 0);

	// Must have an even number of columns
	assert((roi.width % 2) == 0);

	// Compute the width of each row of horizontal filter output
	output_width = roi.width/2;

	// Compute the size of each row of horizontal filter output in bytes
	output_buffer_size = output_width * sizeof(PIXEL);

	// Round up the buffer size to an integer number of cache lines
	output_buffer_size = ALIGN(output_buffer_size, _CACHE_LINE_SIZE);

	// Compute the size of the buffer for unpacking the input rows
	unpacking_buffer_size = roi.width * sizeof(PIXEL);

	// Round up the buffer size to an integer number of cache lines
	unpacking_buffer_size = ALIGN(unpacking_buffer_size, _CACHE_LINE_SIZE);

	// The buffer must be large enough for fifteen rows plus the unpacking buffer
	assert(buffer_size >= ((15 * output_buffer_size) + unpacking_buffer_size));

	// Compute the allocated width of each wavelet band buffer
	output_buffer_width = (int)output_buffer_size / sizeof(PIXEL);

	// Compute the allocated width of the unpacking buffer
	unpacking_buffer_width = (int)unpacking_buffer_size / sizeof(PIXEL);

	// Start allocating intermediate buffers at the beginning of the supplied buffer
	bufptr = buffer;

	// Allocate space in the buffer for the horizontal filter results
	for (k = 0; k < buffer_row_count; k++) {
		lowpass[k] = bufptr;		bufptr += output_buffer_width;
		highpass[k] = bufptr;		bufptr += output_buffer_width;
	}

	// Allocate space in the buffer for the pre-quantized coefficients
	lowhigh_buffer = bufptr;		bufptr += output_buffer_width;
	highlow_buffer = bufptr;		bufptr += output_buffer_width;
	highhigh_buffer = bufptr;		bufptr += output_buffer_width;

	// Allocate space in the buffer for unpacking the input coefficients
	unpacking_buffer = bufptr;		bufptr += unpacking_buffer_width;

	// Compute the first six rows of horizontal filter output
	for (k = 0; k < buffer_row_count; k++) {
		FilterHorizontalRowYUV16s(rowptr, lowpass[k], highpass[k], roi.width, channel,
								  unpacking_buffer, unpacking_buffer_size, frame, 
								  precision, limit_yuv, conv_601_709);
		rowptr += input_pitch;
	}

#if (0 && PREFETCH)
	// Prefetch the next two rows from the input image
	{
		const int cache_line_size = 64;
		size_t input_row_size = ALIGN(input_pitch, _CACHE_LINE_SIZE);
		int num_cache_lines = 2 * input_row_size / cache_line_size;
		uint8_t *prefetch = rowptr;
		DWORD dummy2 = 0;
		num_cache_lines--;
		for (; num_cache_lines > 0; --num_cache_lines)
		{
			dummy2 += prefetch[num_cache_lines * cache_line_size];
		}
		dummy1 += dummy2;
	}
#endif

	/***** Need to optimize the first and last row calculations *****/

	// Use border filters for the first row
	row = 0;

	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[0][column];
		sum += lowpass[1][column];
		lowlow_row_ptr[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  =  5 * lowpass[0][column];
		sum -= 11 * lowpass[1][column];
		sum +=  4 * lowpass[2][column];
		sum +=  4 * lowpass[3][column];
		sum -=  1 * lowpass[4][column];
		sum -=  1 * lowpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[0][column];
		sum += highpass[1][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  =  5 * highpass[0][column];
		sum -= 11 * highpass[1][column];
		sum +=  4 * highpass[2][column];
		sum +=  4 * highpass[3][column];
		sum -=  1 * highpass[4][column];
		sum -=  1 * highpass[5][column];
		sum += ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

#if _PACK_RUNS_IN_BAND_16S
	// Quantize the current row of results for each 16-bit output band
	QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
	lowhigh_row_ptr += PackRuns16s(lowhigh_row_ptr, output_width);
	QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
	highlow_row_ptr += PackRuns16s(highlow_row_ptr, output_width);
	QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
	highhigh_row_ptr += PackRuns16s(highhigh_row_ptr, output_width);

	lowlow_row_ptr += lowlow_pitch;
#else
	// Quantize the first row of results for each 16-bit highpass band
	QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);

	// Advance to the next output rows
	lowlow_row_ptr += lowlow_pitch;
	highlow_row_ptr += highlow_pitch;
	lowhigh_row_ptr += lowhigh_pitch;
	highhigh_row_ptr += highhigh_pitch;
#endif

#if 0
	// Advance to the next pair of input rows if not using the SIMD code since the
	// SIMD version uses the first two rows again to compute the second output row

	{
		// Rotate the horizontal filter results by two rows
		PIXEL *temp0 = lowpass[0];
		PIXEL *temp1 = lowpass[1];
		PIXEL *high0 = highpass[0];
		PIXEL *high1 = highpass[1];

		for (k = 0; k < buffer_row_count - 2; k++) {
			lowpass[k] = lowpass[k+2];
			highpass[k] = highpass[k+2];
		}

		lowpass[buffer_row_count - 2] = temp0;
		lowpass[buffer_row_count - 1] = temp1;
		highpass[buffer_row_count - 2] = high0;
		highpass[buffer_row_count - 1] = high1;

		// Compute the next two rows of horizontal filter results
		for (; k < buffer_row_count; k++) {
			FilterHorizontalRowYUV16s(rowptr, lowpass[k], highpass[k], roi.width, channel,
									  unpacking_buffer, unpacking_buffer_size, frame, precision, limit_yuv);
			rowptr += input_pitch;
		}
	}
#endif

	row += 2;								// Advance the row being processed

	for (; row < last_row; row += 2)
	{

#if (0 && PREFETCH)
		size_t output_size = output_width * sizeof(PIXEL);
		const int cache_line_size = 64;
		int num_cache_lines = output_size / cache_line_size;
		uint8_t *prefetch;
		DWORD dummy2;
#endif

#if (0 && PREFETCH)
	// Prefetch the next two rows from the input image
	{
		const int cache_line_size = 64;
		size_t input_row_size = ALIGN(input_pitch, _CACHE_LINE_SIZE);
		int num_cache_lines = 2 * input_row_size / cache_line_size;
		uint8_t *prefetch = rowptr;
		DWORD dummy2 = 0;
		num_cache_lines--;
		for (; num_cache_lines > 0; --num_cache_lines)
		{
			dummy2 += prefetch[num_cache_lines * cache_line_size];
		}
		dummy1 += dummy2;
	}
#endif
		// Start at the first column
		column = 0;

		// Check that the input and output addresses are properly aligned
		for (k = 0; k < buffer_row_count; k++) {
			assert(ISALIGNED16(lowpass[k]));
			assert(ISALIGNED16(highpass[k]));
		}

#if (0 && PREFETCH)
		// Prefetch the row for the lowlow coefficients
		prefetch = (uint8_t *)lowlow_row_ptr;
		dummy2 = 0;
		num_cache_lines = output_size / cache_line_size;
		for (; num_cache_lines > 0; num_cache_lines -= 4)
		{
			dummy2 += prefetch[(num_cache_lines - 0) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 1) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 2) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 3) * cache_line_size];
		}
		dummy1 += dummy2;

		// Prefetch the row for the lowhigh coefficients
		prefetch = (uint8_t *)lowhigh_row_ptr;
		dummy2 = 0;
		num_cache_lines = output_size / cache_line_size;
		for (; num_cache_lines > 0; num_cache_lines -= 4)
		{
			dummy2 += prefetch[(num_cache_lines - 0) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 1) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 2) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 3) * cache_line_size];
		}
		dummy1 += dummy2;

		// Prefetch the row for the highlow coefficients
		prefetch = (uint8_t *)highlow_row_ptr;
		dummy2 = 0;
		num_cache_lines = output_size / cache_line_size;
		for (; num_cache_lines > 0; num_cache_lines -= 4)
		{
			dummy2 += prefetch[(num_cache_lines - 0) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 1) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 2) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 3) * cache_line_size];
		}
		dummy1 += dummy2;

		// Prefetch the row for the highhigh coefficients
		prefetch = (uint8_t *)highhigh_row_ptr;
		dummy2 = 0;
		num_cache_lines = output_size / cache_line_size;
		for (; num_cache_lines > 0; num_cache_lines -= 4)
		{
			dummy2 += prefetch[(num_cache_lines - 0) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 1) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 2) * cache_line_size];
			dummy2 += prefetch[(num_cache_lines - 3) * cache_line_size];
		}
		dummy1 += dummy2;
#endif


		// Process the remaining pixels to the end of the row
		for (; column < output_width; column++)
		{
			int32_t sum;

			// Apply the lowpass vertical filter to the lowpass horizontal results
			sum  = lowpass[2][column];
			sum += lowpass[3][column];
			lowlow_row_ptr[column] = SATURATE(sum);

			// Apply the highpass vertical filter to the lowpass horizontal results
			sum  = -1 * lowpass[0][column];
			sum += -1 * lowpass[1][column];
			sum +=  1 * lowpass[4][column];
			sum +=  1 * lowpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * lowpass[2][column];
			sum += -1 * lowpass[3][column];
			highlow_buffer[column] = SATURATE(sum);

			// Apply the lowpass vertical filter to the highpass horizontal results
			sum  = highpass[2][column];
			sum += highpass[3][column];
			lowhigh_buffer[column] = SATURATE(sum);

			// Apply the highpass vertical filter to the highpass horizontal results
			sum  = -1 * highpass[0][column];
			sum += -1 * highpass[1][column];
			sum +=  1 * highpass[4][column];
			sum +=  1 * highpass[5][column];
			sum +=	4;
			sum >>= 3;
			sum +=  1 * highpass[2][column];
			sum += -1 * highpass[3][column];
			highhigh_buffer[column] = SATURATE(sum);
		}

		if (row < (last_row - 2))
		{
			// Rotate the horizontal filter results by two rows
			PIXEL *temp0 = lowpass[0];
			PIXEL *temp1 = lowpass[1];
			PIXEL *high0 = highpass[0];
			PIXEL *high1 = highpass[1];

			for (k = 0; k < buffer_row_count - 2; k++) {
				lowpass[k] = lowpass[k+2];
				highpass[k] = highpass[k+2];
			}

			lowpass[buffer_row_count - 2] = temp0;
			lowpass[buffer_row_count - 1] = temp1;
			highpass[buffer_row_count - 2] = high0;
			highpass[buffer_row_count - 1] = high1;

			// Compute the next two rows of horizontal filter results
			for (; k < buffer_row_count; k++) {
				FilterHorizontalRowYUV16s(rowptr, lowpass[k], highpass[k], roi.width, channel,
										  unpacking_buffer, unpacking_buffer_size, frame, 
										  precision, limit_yuv, conv_601_709);
				rowptr += input_pitch;
			}
		}

#if _PACK_RUNS_IN_BAND_16S
		// Quantize the current row of results for each 16-bit output band
		QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
		lowhigh_row_ptr += PackRuns16s(lowhigh_row_ptr, output_width);
		QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
		highlow_row_ptr += PackRuns16s(highlow_row_ptr, output_width);
		QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
		highhigh_row_ptr += PackRuns16s(highhigh_row_ptr, output_width);

		// Advance to the next output rows
		lowlow_row_ptr += lowlow_pitch;
#else
		// Quantize the current row of results for each 16-bit output band
		QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
		QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);

		// Advance to the next output rows
		lowlow_row_ptr += lowlow_pitch;
		highlow_row_ptr += highlow_pitch;
		lowhigh_row_ptr += lowhigh_pitch;
		highhigh_row_ptr += highhigh_pitch;
#endif
	}

	// Should have left the loop at the last row
	assert(row == last_row);

	// Use the border filters for the last row
	for (column = 0; column < output_width; column++)
	{
		int32_t sum;

		// Apply the lowpass vertical filter to the lowpass horizontal results
		sum  = lowpass[4][column];
		sum += lowpass[5][column];
		lowlow_row_ptr[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the lowpass horizontal results
		sum  = 11 * lowpass[4][column];
		sum -=  5 * lowpass[5][column];
		sum -=  4 * lowpass[3][column];
		sum -=  4 * lowpass[2][column];
		sum +=  1 * lowpass[1][column];
		sum +=  1 * lowpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highlow_buffer[column] = SATURATE(sum);

		// Apply the lowpass vertical filter to the highpass horizontal results
		sum  = highpass[4][column];
		sum += highpass[5][column];
		lowhigh_buffer[column] = SATURATE(sum);

		// Apply the highpass vertical filter to the highpass horizontal results
		sum  = 11 * highpass[4][column];
		sum -=  5 * highpass[5][column];
		sum -=  4 * highpass[3][column];
		sum -=  4 * highpass[2][column];
		sum +=  1 * highpass[1][column];
		sum +=  1 * highpass[0][column];
		sum +=  ROUNDING(sum,8);
		sum = DivideByShift(sum, 3);
		highhigh_buffer[column] = SATURATE(sum);
	}

#if _PACK_RUNS_IN_BAND_16S
	// Quantize the current row of results for each 16-bit output band
	QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
	lowhigh_row_ptr += PackRuns16s(lowhigh_row_ptr, output_width);
	QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
	highlow_row_ptr += PackRuns16s(highlow_row_ptr, output_width);
	QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
	highhigh_row_ptr += PackRuns16s(highhigh_row_ptr, output_width);
#else
	// Quantize the last row of results for each 16-bit output band
	QuantizeRow16sTo16s(lowhigh_buffer, lowhigh_row_ptr, output_width, lowhigh_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highlow_buffer, highlow_row_ptr, output_width, highlow_quantization, midpoint_prequant);
	QuantizeRow16sTo16s(highhigh_buffer, highhigh_row_ptr, output_width, highhigh_quantization, midpoint_prequant);
#endif
}

void FilterSpatialYUVQuant16s(uint8_t *input_data, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int channel, int quantization[4], FRAME_INFO *frame, int precision, int limit_yuv, int conv_601_709, int midpoint_prequant)
{
	g_cfhd_simd.filter_spatial_yuv_quant16s(input_data, input_pitch, lowlow_band, lowlow_pitch, lowhigh_band, lowhigh_pitch, highlow_band, highlow_pitch, highhigh_band, highhigh_pitch, buffer, buffer_size, roi, channel, quantization, frame, precision, limit_yuv, conv_601_709, midpoint_prequant);
}



// Apply the forward spatial (horizontal and vertical) transform
void FilterSpatial8s(PIXEL *input_image, int input_pitch,
					 PIXEL *lowlow_band, int lowlow_pitch,
					 PIXEL *lowhigh_band, int lowhigh_pitch,
					 PIXEL *highlow_band, int highlow_pitch,
					 PIXEL *highhigh_band, int highhigh_pitch,
					 ROI roi, int input_scale)
{
	// Need to finish
	assert(0);
}


void InvertSpatialTopRow16s(PIXEL *lowlow_band, int lowlow_pitch,
							PIXEL *lowhigh_band, int lowhigh_pitch,
							PIXEL *highlow_band, int highlow_pitch,
							PIXEL *highhigh_band, int highhigh_pitch,
							uint8_t *output, int output_pitch,
							int row, int width,
							PIXEL *buffer, size_t buffer_size,
							int precision, FRAME_INFO *info)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// This routine should be called for the first row
	assert(row == 0);

	// Apply the vertical border filter to the first row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh[column + 0 * lowhigh_pitch];
		even -=  4 * lowhigh[column + 1 * lowhigh_pitch];
		even +=  1 * lowhigh[column + 2 * lowhigh_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh[column + 0 * lowhigh_pitch];
		odd += 4 * lowhigh[column + 1 * lowhigh_pitch];
		odd -= 1 * lowhigh[column + 2 * lowhigh_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
/*DANREMOVE	if(precision == 8 || _NODITHER || DECODEDFORMAT(info)==DECODED_FORMAT_YUYV || DECODEDFORMAT(info)==COLOR_FORMAT_UYVY)
	{
		InvertHorizontalStrip16sTo8u(lowpass, lowpass_pitch,
									 highpass, highpass_pitch,
									 output, output_row_size, strip,
									 precision);
	}
	else */
	{
		InvertHorizontalStrip16sToRow16u(lowpass, lowpass_pitch,
										 highpass, highpass_pitch,
										 (PIXEL16U*)output, (int)output_row_size, strip,
										 precision);
	}
}


#if 0

// Old version that uses MMX instructions
void InvertSpatialMiddleRow16s(PIXEL *lowlow_band, int lowlow_pitch,
							   PIXEL *lowhigh_band, int lowhigh_pitch,
							   PIXEL *highlow_band, int highlow_pitch,
							   PIXEL *highhigh_band, int highhigh_pitch,
							   uint8_t *output, int output_pitch,
							   int row, int width,
							   PIXEL *buffer, size_t buffer_size,
							   int precision, FRAME_INFO *info)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *even_output;
	PIXEL *odd_output;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;


	// This routine should not be called to process the first row
	assert(row > 0);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);

	// Compute the address of the first row for processing in each wavelet band
	lowlow += (row - 1) * lowlow_pitch;
	lowhigh += (row - 1) * lowhigh_pitch;
	highlow += row * highlow_pitch;
	highhigh += row * highhigh_pitch;

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = 2 * buffer_row_size;
	highpass_pitch = 2 * buffer_row_size;

	// Start at the first column
	column = 0;


	// Process the rest of the row
	for (; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += lowlow[column + 0 * lowlow_pitch];
		even -= lowlow[column + 2 * lowlow_pitch];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowlow[column + 1 * lowlow_pitch];

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowlow[column + 0 * lowlow_pitch];
		odd += lowlow[column + 2 * lowlow_pitch];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowlow[column + 1 * lowlow_pitch];

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += lowhigh[column + 0 * lowhigh_pitch];
		even -= lowhigh[column + 2 * lowhigh_pitch];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowhigh[column + 1 * lowhigh_pitch];

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowhigh[column + 0 * lowhigh_pitch];
		odd += lowhigh[column + 2 * lowhigh_pitch];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowhigh[column + 1 * lowhigh_pitch];

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
/*DANREMOVE		if(precision == 8 || _NODITHER || DECODEDFORMAT(info)==DECODED_FORMAT_YUYV || DECODEDFORMAT(info)==COLOR_FORMAT_UYVY)
	{
		InvertHorizontalStrip16sTo8u(lowpass, lowpass_pitch,
									 highpass, highpass_pitch,
									 output, output_row_size, strip,
									 precision);
	}
	else */
	{
		InvertHorizontalStrip16sToRow16u(lowpass, lowpass_pitch,
										 highpass, highpass_pitch,
										 (PIXEL16U*)output, output_row_size, strip,
										 precision);
	}

	//_mm_empty();	// Clear the mmx register state
}

#else

// New version optimized with SSE2 instructions
void InvertSpatialMiddleRow16s(PIXEL *lowlow_band, int lowlow_pitch,
							   PIXEL *lowhigh_band, int lowhigh_pitch,
							   PIXEL *highlow_band, int highlow_pitch,
							   PIXEL *highhigh_band, int highhigh_pitch,
							   uint8_t *output, int output_pitch,
							   int row, int width,
							   PIXEL *buffer, size_t buffer_size,
							   int precision, FRAME_INFO *info)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;


	// This routine should not be called to process the first row
	assert(row > 0);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);

	// Compute the address of the first row for processing in each wavelet band
	lowlow += (row - 1) * lowlow_pitch;
	lowhigh += (row - 1) * lowhigh_pitch;
	highlow += row * highlow_pitch;
	highhigh += row * highhigh_pitch;

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Start at the first column
	column = 0;


	// Process the rest of the row
	for (; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += lowlow[column + 0 * lowlow_pitch];
		even -= lowlow[column + 2 * lowlow_pitch];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowlow[column + 1 * lowlow_pitch];

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowlow[column + 0 * lowlow_pitch];
		odd += lowlow[column + 2 * lowlow_pitch];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowlow[column + 1 * lowlow_pitch];

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += lowhigh[column + 0 * lowhigh_pitch];
		even -= lowhigh[column + 2 * lowhigh_pitch];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowhigh[column + 1 * lowhigh_pitch];

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowhigh[column + 0 * lowhigh_pitch];
		odd += lowhigh[column + 2 * lowhigh_pitch];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowhigh[column + 1 * lowhigh_pitch];

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
/*DANREMOVE		if(precision == 8 || _NODITHER || DECODEDFORMAT(info)==DECODED_FORMAT_YUYV || DECODEDFORMAT(info)==COLOR_FORMAT_UYVY)
	{
		InvertHorizontalStrip16sTo8u(lowpass, lowpass_pitch,
									 highpass, highpass_pitch,
									 output, output_row_size, strip,
									 precision);
	}
	else */
	{
		InvertHorizontalStrip16sToRow16u(lowpass, lowpass_pitch,
										 highpass, highpass_pitch,
										 (PIXEL16U*)output, (int)output_row_size, strip,
										 precision);
	}
}

#endif


void InvertSpatialBottomRow16s(PIXEL *lowlow_band, int lowlow_pitch,
							   PIXEL *lowhigh_band, int lowhigh_pitch,
							   PIXEL *highlow_band, int highlow_pitch,
							   PIXEL *highhigh_band, int highhigh_pitch,
							   uint8_t *output, int output_pitch,
							   int row, int width,
							   PIXEL *buffer, size_t buffer_size,
							   int precision, FRAME_INFO *info)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);

	// Compute the address of the first row for processing in each wavelet band
	lowlow += row * lowlow_pitch;
	lowhigh += row * lowhigh_pitch;
	highlow += row * highlow_pitch;
	highhigh += row * highhigh_pitch;

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh[column + 0 * lowhigh_pitch];
		even += 4 * lowhigh[column - 1 * lowhigh_pitch];
		even -= 1 * lowhigh[column - 2 * lowhigh_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh[column + 0 * lowhigh_pitch];
		odd -=  4 * lowhigh[column - 1 * lowhigh_pitch];
		odd +=  1 * lowhigh[column - 2 * lowhigh_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
/*DANREMOVE	if(precision == 8 || _NODITHER || DECODEDFORMAT(info)==DECODED_FORMAT_YUYV || DECODEDFORMAT(info)==COLOR_FORMAT_UYVY)
	{
		InvertHorizontalStrip16sTo8u(lowpass, lowpass_pitch,
									 highpass, highpass_pitch,
									 output, output_row_size, strip,
									 precision);
	}
	else */
	{
		InvertHorizontalStrip16sToRow16u(lowpass, lowpass_pitch,
										 highpass, highpass_pitch,
										 (PIXEL16U*)output, (int)output_row_size, strip,
										 precision);
	}
}





void InvertSpatialTopRow10bit16s(PIXEL *lowlow_band, int lowlow_pitch,
								 PIXEL *lowhigh_band, int lowhigh_pitch,
								 PIXEL *highlow_band, int highlow_pitch,
								 PIXEL *highhigh_band, int highhigh_pitch,
								 PIXEL *output, int output_pitch,
								 int row, int width,
								 PIXEL *buffer, size_t buffer_size)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// This routine should be called for the first row
	assert(row == 0);

	// Apply the vertical border filter to the first row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh[column + 0 * lowhigh_pitch];
		even -=  4 * lowhigh[column + 1 * lowhigh_pitch];
		even +=  1 * lowhigh[column + 2 * lowhigh_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh[column + 0 * lowhigh_pitch];
		odd += 4 * lowhigh[column + 1 * lowhigh_pitch];
		odd -= 1 * lowhigh[column + 2 * lowhigh_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, (int)output_row_size, strip);
}

void InvertSpatialMiddleRow10bit16s(PIXEL *lowlow_band, int lowlow_pitch,
									PIXEL *lowhigh_band, int lowhigh_pitch,
									PIXEL *highlow_band, int highlow_pitch,
									PIXEL *highhigh_band, int highhigh_pitch,
									PIXEL *output, int output_pitch,
									int row, int width,
									PIXEL *buffer, size_t buffer_size)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;

	// This routine should not be called to process the first row
	assert(row > 0);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Compute the address of the first row for processing in each wavelet band
	lowlow += (row - 1) * lowlow_pitch;
	lowhigh += (row - 1) * lowhigh_pitch;
	highlow += row * highlow_pitch;
	highhigh += row * highhigh_pitch;

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Process the middle rows using the interior reconstruction filters
	//for (; row < last_row; row++)
	{

		// Start at the first column
		column = 0;


		// Process the rest of the row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			// Compute the vertical inverse for the left two bands //

			// Apply the even reconstruction filter to the lowpass band
			even += lowlow[column + 0 * lowlow_pitch];
			even -= lowlow[column + 2 * lowlow_pitch];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowlow[column + 1 * lowlow_pitch];

			// Add the highpass correction
			even += highlow[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowlow[column + 0 * lowlow_pitch];
			odd += lowlow[column + 2 * lowlow_pitch];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowlow[column + 1 * lowlow_pitch];

			// Subtract the highpass correction
			odd -= highlow[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[column] = SATURATE(odd);


			// Compute the vertical inverse for the right two bands //

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lowhigh[column + 0 * lowhigh_pitch];
			even -= lowhigh[column + 2 * lowhigh_pitch];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowhigh[column + 1 * lowhigh_pitch];

			// Add the highpass correction
			even += highhigh[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowhigh[column + 0 * lowhigh_pitch];
			odd += lowhigh[column + 2 * lowhigh_pitch];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowhigh[column + 1 * lowhigh_pitch];

			// Subtract the highpass correction
			odd -= highhigh[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[column] = SATURATE(odd);
		}

		// Apply the inverse horizontal transform to the even and odd rows
		InvertHorizontalStrip16s10bitLimit(lowpass, lowpass_pitch,
								 highpass, highpass_pitch,
								 output, (int)output_row_size, strip);

		// Advance to the next input rows and skip the next output row
		//lowlow += lowlow_pitch;
		//lowhigh += lowhigh_pitch;
		//highlow += highlow_pitch;
		//highhigh += highhigh_pitch;
		//output += 2 * output_pitch;
	}


}

void InvertSpatialBottomRow10bit16s(PIXEL *lowlow_band, int lowlow_pitch,
									PIXEL *lowhigh_band, int lowhigh_pitch,
									PIXEL *highlow_band, int highlow_pitch,
									PIXEL *highhigh_band, int highhigh_pitch,
									PIXEL *output, int output_pitch,
									int row, int width,
									PIXEL *buffer, size_t buffer_size)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Compute the address of the first row for processing in each wavelet band
	lowlow += row * lowlow_pitch;
	lowhigh += row * lowhigh_pitch;
	highlow += row * highlow_pitch;
	highhigh += row * highhigh_pitch;

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh[column + 0 * lowhigh_pitch];
		even += 4 * lowhigh[column - 1 * lowhigh_pitch];
		even -= 1 * lowhigh[column - 2 * lowhigh_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh[column + 0 * lowhigh_pitch];
		odd -=  4 * lowhigh[column - 1 * lowhigh_pitch];
		odd +=  1 * lowhigh[column - 2 * lowhigh_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, (int)output_row_size, strip);
}


void InvertSpatialTopRow16sToYUV16(PIXEL *lowlow_band, int lowlow_pitch,
								   PIXEL *lowhigh_band, int lowhigh_pitch,
								   PIXEL *highlow_band, int highlow_pitch,
								   PIXEL *highhigh_band, int highhigh_pitch,
								   PIXEL16U *output, int output_pitch,
								   int row, int width,
								   PIXEL *buffer, size_t buffer_size,
								   int precision)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL16U);

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// This routine should be called for the first row
	assert(row == 0);

	// Apply the vertical border filter to the first row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh[column + 0 * lowhigh_pitch];
		even -=  4 * lowhigh[column + 1 * lowhigh_pitch];
		even +=  1 * lowhigh[column + 2 * lowhigh_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh[column + 0 * lowhigh_pitch];
		odd += 4 * lowhigh[column + 1 * lowhigh_pitch];
		odd -= 1 * lowhigh[column + 2 * lowhigh_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStrip16sToRow16u(lowpass, lowpass_pitch,
									 highpass, highpass_pitch,
									 output, (int)output_row_size, strip,
									 precision);
}

void InvertSpatialMiddleRow16sToYUV16(PIXEL *lowlow_band, int lowlow_pitch,
									  PIXEL *lowhigh_band, int lowhigh_pitch,
									  PIXEL *highlow_band, int highlow_pitch,
									  PIXEL *highhigh_band, int highhigh_pitch,
									  PIXEL16U *output, int output_pitch,
									  int row, int width,
									  PIXEL *buffer, size_t buffer_size,
									  int precision)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;


	// This routine should not be called to process the first row
	assert(row > 0);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL16U);

	// Compute the address of the first row for processing in each wavelet band
	lowlow += (row - 1) * lowlow_pitch;
	lowhigh += (row - 1) * lowhigh_pitch;
	highlow += row * highlow_pitch;
	highhigh += row * highhigh_pitch;

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Start at the first column
	column = 0;


	// Process the rest of the row
	for (; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += lowlow[column + 0 * lowlow_pitch];
		even -= lowlow[column + 2 * lowlow_pitch];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowlow[column + 1 * lowlow_pitch];

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowlow[column + 0 * lowlow_pitch];
		odd += lowlow[column + 2 * lowlow_pitch];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowlow[column + 1 * lowlow_pitch];

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += lowhigh[column + 0 * lowhigh_pitch];
		even -= lowhigh[column + 2 * lowhigh_pitch];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowhigh[column + 1 * lowhigh_pitch];

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowhigh[column + 0 * lowhigh_pitch];
		odd += lowhigh[column + 2 * lowhigh_pitch];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowhigh[column + 1 * lowhigh_pitch];

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStrip16sToRow16u(lowpass, lowpass_pitch,
									 highpass, highpass_pitch,
									 output, (int)output_row_size, strip,
									 precision);

}

void InvertSpatialBottomRow16sToYUV16(PIXEL *lowlow_band, int lowlow_pitch,
									  PIXEL *lowhigh_band, int lowhigh_pitch,
									  PIXEL *highlow_band, int highlow_pitch,
									  PIXEL *highhigh_band, int highhigh_pitch,
									  PIXEL16U *output, int output_pitch,
									  int row, int width,
									  PIXEL *buffer, size_t buffer_size,
									  int precision)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL16U);

	// Compute the address of the first row for processing in each wavelet band
	lowlow += row * lowlow_pitch;
	lowhigh += row * lowhigh_pitch;
	highlow += row * highlow_pitch;
	highhigh += row * highhigh_pitch;

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh[column + 0 * lowhigh_pitch];
		even += 4 * lowhigh[column - 1 * lowhigh_pitch];
		even -= 1 * lowhigh[column - 2 * lowhigh_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh[column + 0 * lowhigh_pitch];
		odd -=  4 * lowhigh[column - 1 * lowhigh_pitch];
		odd +=  1 * lowhigh[column - 2 * lowhigh_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStrip16sToRow16u(lowpass, lowpass_pitch,
									 highpass, highpass_pitch,
									 output, (int)output_row_size, strip,
									 precision);
}

#if 0
void InvertRGB444TopRow16sToB64A(PIXEL *lowlow_band, int lowlow_pitch,
								 PIXEL *lowhigh_band, int lowhigh_pitch,
								 PIXEL *highlow_band, int highlow_pitch,
								 PIXEL *highhigh_band, int highhigh_pitch,
								 PIXEL16U *output, int output_pitch,
								 int row, int width,
								 PIXEL *buffer, size_t buffer_size,
								 int precision)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *even_output;
	PIXEL *odd_output;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL16U);

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = 2 * buffer_row_size;
	highpass_pitch = 2 * buffer_row_size;

	// This routine should be called for the first row
	assert(row == 0);

	// Apply the vertical border filter to the first row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh[column + 0 * lowhigh_pitch];
		even -=  4 * lowhigh[column + 1 * lowhigh_pitch];
		even +=  1 * lowhigh[column + 2 * lowhigh_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh[column + 0 * lowhigh_pitch];
		odd += 4 * lowhigh[column + 1 * lowhigh_pitch];
		odd -= 1 * lowhigh[column + 2 * lowhigh_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStripRGB444ToB64A(lowpass, lowpass_pitch,
									  highpass, highpass_pitch,
									  output, output_row_size, strip,
									  precision);
}

void InvertRGB444MiddleRow16sToB64A(PIXEL *lowlow_band, int lowlow_pitch,
									PIXEL *lowhigh_band, int lowhigh_pitch,
									PIXEL *highlow_band, int highlow_pitch,
									PIXEL *highhigh_band, int highhigh_pitch,
									PIXEL16U *output, int output_pitch,
									int row, int width,
									PIXEL *buffer, size_t buffer_size,
									int precision)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *even_output;
	PIXEL *odd_output;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;


	// This routine should not be called to process the first row
	assert(row > 0);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL16U);

	// Compute the address of the first row for processing in each wavelet band
	lowlow += (row - 1) * lowlow_pitch;
	lowhigh += (row - 1) * lowhigh_pitch;
	highlow += row * highlow_pitch;
	highhigh += row * highhigh_pitch;

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = 2 * buffer_row_size;
	highpass_pitch = 2 * buffer_row_size;

	// Start at the first column
	column = 0;


	// Process the rest of the row
	for (; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += lowlow[column + 0 * lowlow_pitch];
		even -= lowlow[column + 2 * lowlow_pitch];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowlow[column + 1 * lowlow_pitch];

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowlow[column + 0 * lowlow_pitch];
		odd += lowlow[column + 2 * lowlow_pitch];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowlow[column + 1 * lowlow_pitch];

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += lowhigh[column + 0 * lowhigh_pitch];
		even -= lowhigh[column + 2 * lowhigh_pitch];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowhigh[column + 1 * lowhigh_pitch];

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowhigh[column + 0 * lowhigh_pitch];
		odd += lowhigh[column + 2 * lowhigh_pitch];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowhigh[column + 1 * lowhigh_pitch];

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStripRGB444ToB64A(lowpass, lowpass_pitch,
									  highpass, highpass_pitch,
									  output, output_row_size, strip,
									  precision);

	//_mm_empty();	// Clear the mmx register state
}

void InvertRGB444BottomRow16sToB64A(PIXEL *lowlow_band, int lowlow_pitch,
									PIXEL *lowhigh_band, int lowhigh_pitch,
									PIXEL *highlow_band, int highlow_pitch,
									PIXEL *highhigh_band, int highhigh_pitch,
									PIXEL16U *output, int output_pitch,
									int row, int width,
									PIXEL *buffer, size_t buffer_size,
									int precision)
{
	PIXEL *lowlow = lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *even_output;
	PIXEL *odd_output;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int column;

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL16U);

	// Compute the address of the first row for processing in each wavelet band
	lowlow += row * lowlow_pitch;
	lowhigh += row * lowhigh_pitch;
	highlow += row * highlow_pitch;
	highhigh += row * highhigh_pitch;

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of coefficients
	assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = 2 * buffer_row_size;
	highpass_pitch = 2 * buffer_row_size;

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh[column + 0 * lowhigh_pitch];
		even += 4 * lowhigh[column - 1 * lowhigh_pitch];
		even -= 1 * lowhigh[column - 2 * lowhigh_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh[column + 0 * lowhigh_pitch];
		odd -=  4 * lowhigh[column - 1 * lowhigh_pitch];
		odd +=  1 * lowhigh[column - 2 * lowhigh_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStripRGB444ToB64A(lowpass, lowpass_pitch,
									  highpass, highpass_pitch,
									  output, output_row_size, strip,
									  precision);
}
#endif

#if 0

// This subroutine differs from InvertHorizontalFast16s() in that the division by 2 operations are
// taken out. It is called only by InvertSpatial8s() and InvertSpatialQuant8s().

// Apply the horizontal inverse wavelet filter (fast mode)
static void InvertHorizontalNoShift16s(PIXEL *lowpass, int lowpass_pitch,
									   PIXEL *highpass, int highpass_pitch,
									   PIXEL *output, int output_pitch, ROI roi)
{
	int row, column;

	// Convert pitch from bytes to pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++)
	{
		const int column_step = 4;
		const int last_column = roi.width - 1;
		int post_column = last_column - (last_column % column_step);

		__m64 low1_pi16;	// Lowpass coefficients
		__m64 low2_pi16;
		__m64 high1_pi16;	// Highpass coefficients
		__m64 high2_pi16;

		// The fast loop computes output points starting at the third column
		__m64 *outptr = (__m64 *)&output[2];

		PIXEL *colptr;

		int32_t even;
		int32_t odd;
		int32_t lsb;

		// Adjust the end of the fast loop if necessary
		if (post_column == last_column)
			post_column -= column_step;

		// Start processing at the beginning of the row
		column = 0;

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
//		even = DivideByShift(even, 1);

		// Place the even result in the even column
		output[0] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
//		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		output[1] = SATURATE(odd);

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
			__m64 out_pi16;		// Reconstructed data
			__m64 mask_pi16;
			__m64 half_pi16;
			__m64 lsb_pi16;
			__m64 sign_pi16;

			// Preload the next four lowpass coefficients
			low2_pi16 = *((__m64 *)&lowpass[column+4]);


			// Compute the first two even and two odd output points //

			// Apply the even reconstruction filter to the lowpass band
			even_pi16 = low1_pi16;
			temp_pi16 = _mm_slli_pi16(low1_pi16, 3);
			temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

			// Apply the rounding adjustment
			even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
			// Divide by eight
			even_pi16 = _mm_srai_pi16(even_pi16, 3);

			// Shift the highpass correction by one column
			high1_pi16 = _mm_srli_si64(high1_pi16, 16);

			// Add the highpass correction
			even_pi16 = _mm_adds_pi16(even_pi16, high1_pi16);
//			even_pi16 = _mm_srai_pi16(even_pi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
			odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
			odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

			// Apply the rounding adjustment
			odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
			// Divide by eight
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);

			// Subtract the highpass correction
			odd_pi16 = _mm_subs_pi16(odd_pi16, high1_pi16);
//			odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

			// Interleave the even and odd results
			out_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
			//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());
			*(outptr++) = out_pi16;


			// Compute the second two even and two odd output points //

			// Preload the highpass correction
			high2_pi16 = *((__m64 *)&highpass[column+4]);

			// Shift in the new pixels for the next stage of the loop
			low1_pi16 = _mm_srli_si64(low1_pi16, 32);
			temp_pi16 = _mm_slli_si64(low2_pi16, 32);
			low1_pi16 = _mm_or_si64(low1_pi16, temp_pi16);

			// Apply the even reconstruction filter to the lowpass band
			even_pi16 = low1_pi16;
			temp_pi16 = _mm_slli_pi16(low1_pi16, 3);
			temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

			// Apply the rounding adjustment
			even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
			// Divide by eight
			even_pi16 = _mm_srai_pi16(even_pi16, 3);

			// Shift in the next two highpass coefficients
			high1_pi16 = _mm_srli_si64(high1_pi16, 2*16);
			high1_pi16 = _mm_or_si64(high1_pi16, _mm_slli_si64(high2_pi16, 16));

			// Add the highpass correction
			even_pi16 = _mm_adds_pi16(even_pi16, high1_pi16);
//			even_pi16 = _mm_srai_pi16(even_pi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
			odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
			odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

			// Apply the rounding adjustment
			odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
			// Divide by eight
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);

			// Subtract the highpass correction
			odd_pi16 = _mm_subs_pi16(odd_pi16, high1_pi16);
//			odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

			// Interleave the even and odd results
			out_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
			//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());
			*(outptr++) = out_pi16;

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
//			even = DivideByShift(even, 1);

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
//			odd = DivideByShift(odd, 1);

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
//		even = DivideByShift(even, 1);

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
//		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(colptr++) = SATURATE(odd);

		// Advance to the next row
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}

#endif




#if 0
static void InvertHorizontalQuantSlow16s8sTo16s(PIXEL   *lowpass, int lowpass_quantization, int lowpass_pitch,
												PIXEL8S *highpass, int highpass_quantization, int highpass_pitch,
												PIXEL   *output, int output_pitch, ROI roi)
{
	int row, column;

	// Convert pitch from bytes to pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL8S);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++)
	{
		PIXEL *outptr = output;
		const int column_step = 1;
		int last_column = roi.width - column_step;
		int32_t even;
		int32_t odd;

		column = 0;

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
		even += (highpass[column]) * highpass_quantization;
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		*(outptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= (highpass[column]) * highpass_quantization;
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(outptr++) = SATURATE(odd);

		column++;

		for (; column < last_column; column += column_step)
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
			even += (highpass[column]) * highpass_quantization;
			even = DivideByShift(even, 1);

			// Place the even result in the even column
			*(outptr++) = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= (highpass[column]) * highpass_quantization;
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd column
			*(outptr++) = SATURATE(odd);
		}

		// Should have exited the loop with the column equal to the last column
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
		even += (highpass[column]) * highpass_quantization;
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		*(outptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= (highpass[column]) * highpass_quantization;
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(outptr++) = SATURATE(odd);

		// Advance to the next row
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}

static void InvertHorizontalQuantSlow8s(PIXEL8S *lowpass, int lowpass_quantization, int lowpass_pitch,
										PIXEL8S *highpass, int highpass_quantization, int highpass_pitch,
										PIXEL   *output, int output_pitch, ROI roi)
{
	int row, column;

	// Convert pitch from bytes to pixels
	lowpass_pitch /= sizeof(PIXEL8S);
	highpass_pitch /= sizeof(PIXEL8S);
	output_pitch /= sizeof(PIXEL);

	for (row = 0; row < roi.height; row++)
	{
		PIXEL *outptr = output;
		const int column_step = 1;
		int last_column = roi.width - column_step;
		int32_t even;
		int32_t odd;

		column = 0;

		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0] * lowpass_quantization;
		even -=  4 * lowpass[column + 1] * lowpass_quantization;
		even +=  1 * lowpass[column + 2] * lowpass_quantization;
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += (highpass[column]) * highpass_quantization;
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		*(outptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0] * lowpass_quantization;
		odd += 4 * lowpass[column + 1] * lowpass_quantization;
		odd -= 1 * lowpass[column + 2] * lowpass_quantization;
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= (highpass[column]) * highpass_quantization;
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(outptr++) = SATURATE(odd);

		column++;

		for (; column < last_column; column += column_step)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += lowpass[column - 1] * lowpass_quantization;
			even -= lowpass[column + 1] * lowpass_quantization;
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += (lowpass[column + 0]) * lowpass_quantization;

			// Add the highpass correction
			even += (highpass[column]) * highpass_quantization;
			even = DivideByShift(even, 1);

			// Place the even result in the even column
			*(outptr++) = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1] * lowpass_quantization;
			odd += lowpass[column + 1] * lowpass_quantization;
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += (lowpass[column + 0]) * lowpass_quantization;

			// Subtract the highpass correction
			odd -= (highpass[column]) * highpass_quantization;
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd column
			*(outptr++) = SATURATE(odd);
		}

		// Should have exited the loop with the column equal to the last column
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0] * lowpass_quantization;
		even += 4 * lowpass[column - 1] * lowpass_quantization;
		even -= 1 * lowpass[column - 2] * lowpass_quantization;
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += (highpass[column]) * highpass_quantization;
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		*(outptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0] * lowpass_quantization;
		odd -=  4 * lowpass[column - 1] * lowpass_quantization;
		odd +=  1 * lowpass[column - 2] * lowpass_quantization;
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= (highpass[column]) * highpass_quantization;
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(outptr++) = SATURATE(odd);

		// Advance to the next row
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}
#endif


#if 0 //HACKDAN
// Apply the inverse horizontal transform to reconstruct a single row
void InvertHorizontalRow16s8sTo16s(PIXEL *lowpass,  			// Row of horizontal lowpass coefficients
								   int lowpass_quantization,	// lowpass quantization factor
								   PIXEL8S *highpass,			// Row of horizontal highpass coefficients
								   int highpass_quantization,	// highpass quantization factor
								   PIXEL *output,				// Row of reconstructed results
								   int width)					// Length of each row of horizontal coefficients
{
	// Need to implement this routine for 8-bit decoding

#if _DECODE_LOWPASS_16S
	const int column_step = 8;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int column;

	__m64 low1_pi16;	// Lowpass coefficients
	__m64 low2_pi16;
	__m64 high_pi8;		// Highpass coefficients
	__m64 high1_pi16;	// Lower four highpass coefficients
	__m64 high2_pi16;	// Upper four highpass coefficients
	__m64 sign_pi8;
	__m64 quantization = _mm_set_pi16(highpass_quantization, highpass_quantization,
									  highpass_quantization, highpass_quantization);

	// The fast loop computes output points starting at the third column
	__m64 *outptr = (__m64 *)&output[2];

	PIXEL *colptr;

	int32_t even;
	int32_t odd;
	//int32_t lsb;

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Start processing at the beginning of the row
	column = 0;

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
	even += highpass[column] * highpass_quantization;
	even = DivideByShift(even, 1);

	// Place the even result in the even column
	output[0] = SATURATE(even);

	// Apply the odd reconstruction filter to the lowpass band
	odd += 5 * lowpass[column + 0];
	odd += 4 * lowpass[column + 1];
	odd -= 1 * lowpass[column + 2];
	odd += ROUNDING(odd,8);
	odd = DivideByShift(odd, 3);

	// Subtract the highpass correction
	odd -= highpass[column] * highpass_quantization;
	odd = DivideByShift(odd, 1);

	// Place the odd result in the odd column
	output[1] = SATURATE(odd);

	// Preload the first four lowpass coefficients
	low1_pi16 = *((__m64 *)&lowpass[column]);

	// Preload the eight highpass coefficients
	high_pi8 = *((__m64 *)&highpass[column]);

	// Unpack the first four highpass coefficients
	sign_pi8 = _mm_cmpgt_pi8(_mm_setzero_si64(), high_pi8);
	high1_pi16 = _mm_unpacklo_pi8(high_pi8, sign_pi8);

	// Undo quantization
	high1_pi16 = _mm_mullo_pi16(high1_pi16, quantization);

	// The reconstruction filters use pixels starting at the first column
	for (; column < post_column; column += column_step)
	{
		__m64 even_pi16;	// Result of convolution with even filter
		__m64 odd_pi16;		// Result of convolution with odd filter
		__m64 temp_pi16;
		__m64 out_pi16;		// Reconstructed data
		__m64 mask_pi16;
		__m64 half_pi16;
		__m64 lsb_pi16;
		__m64 sign_pi16;
//		__m64 high_pi16;

		// Preload the next four lowpass coefficients
		low2_pi16 = *((__m64 *)&lowpass[column+4]);


		// Compute the first two even and two odd output points //

		// Apply the even reconstruction filter to the lowpass band
		even_pi16 = low1_pi16;
		temp_pi16 = _mm_slli_pi16(low1_pi16, 3);
		temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1));
		even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
		temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
		even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

		// Apply the rounding adjustment
		even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
		// Divide by eight
		even_pi16 = _mm_srai_pi16(even_pi16, 3);

		// Shift the highpass correction by one column
		high1_pi16 = _mm_srli_si64(high1_pi16, 16);

		// Add the highpass correction
		even_pi16 = _mm_adds_pi16(even_pi16, high1_pi16);
		even_pi16 = _mm_srai_pi16(even_pi16, 1);

		// Apply the odd reconstruction filter to the lowpass band
		odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
		odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
		temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
		odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
		odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

		// Apply the rounding adjustment
		odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
		// Divide by eight
		odd_pi16 = _mm_srai_pi16(odd_pi16, 3);

		// Subtract the highpass correction
		odd_pi16 = _mm_subs_pi16(odd_pi16, high1_pi16);
		odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

		// Interleave the even and odd results
		out_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
		//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());
		*(outptr++) = out_pi16;


		// Compute the second two even and two odd output points //

		// Unpack the second four highpass coefficients
		high2_pi16 = _mm_unpackhi_pi8(high_pi8, sign_pi8);

		// Undo quantization
		high2_pi16 = _mm_mullo_pi16(high2_pi16, quantization);

		// Shift in the new pixels for the next stage of the loop
		low1_pi16 = _mm_srli_si64(low1_pi16, 32);
		temp_pi16 = _mm_slli_si64(low2_pi16, 32);
		low1_pi16 = _mm_or_si64(low1_pi16, temp_pi16);

		// Apply the even reconstruction filter to the lowpass band
		even_pi16 = low1_pi16;
		temp_pi16 = _mm_slli_pi16(low1_pi16, 3);
		temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1));
		even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
		temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
		even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

		// Apply the rounding adjustment
		even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
		// Divide by eight
		even_pi16 = _mm_srai_pi16(even_pi16, 3);

		// Shift in the next two highpass coefficients
		high1_pi16 = _mm_srli_si64(high1_pi16, 2*16);
		high1_pi16 = _mm_or_si64(high1_pi16, _mm_slli_si64(high2_pi16, 16));

		// Add the highpass correction
		even_pi16 = _mm_adds_pi16(even_pi16, high1_pi16);
		even_pi16 = _mm_srai_pi16(even_pi16, 1);

		// Apply the odd reconstruction filter to the lowpass band
		odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
		odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
		temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
		odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
		odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

		// Apply the rounding adjustment
		odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
		// Divide by eight
		odd_pi16 = _mm_srai_pi16(odd_pi16, 3);

		// Subtract the highpass correction
		odd_pi16 = _mm_subs_pi16(odd_pi16, high1_pi16);
		odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

		// Interleave the even and odd results
		out_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
		//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());
		*(outptr++) = out_pi16;

		// The second four lowpass coefficients will be the current values
		low1_pi16 = low2_pi16;

		// The second four highpass coefficients will be the current values
		high1_pi16 = high2_pi16;


		// Compute the next four even and odd output points //


		// Preload the next four lowpass coefficients
		low2_pi16 = *((__m64 *)&lowpass[column+8]);

		// Compute the third two even and two odd output points //

		// Apply the even reconstruction filter to the lowpass band
		even_pi16 = low1_pi16;
		temp_pi16 = _mm_slli_pi16(low1_pi16, 3);
		temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1));
		even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
		temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
		even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

		// Apply the rounding adjustment
		even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
		// Divide by eight
		even_pi16 = _mm_srai_pi16(even_pi16, 3);

		// Shift the highpass correction by one column
		high1_pi16 = _mm_srli_si64(high1_pi16, 16);

		// Add the highpass correction
		even_pi16 = _mm_adds_pi16(even_pi16, high1_pi16);
		even_pi16 = _mm_srai_pi16(even_pi16, 1);

		// Apply the odd reconstruction filter to the lowpass band
		odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
		odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
		temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
		odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
		odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

		// Apply the rounding adjustment
		odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
		// Divide by eight
		odd_pi16 = _mm_srai_pi16(odd_pi16, 3);

		// Subtract the highpass correction
		odd_pi16 = _mm_subs_pi16(odd_pi16, high1_pi16);
		odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

		// Interleave the even and odd results
		out_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
		//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());
		*(outptr++) = out_pi16;


		// Compute the fourth two even and two odd output points //

		// Load the second eight highpass coefficients
		high_pi8 = *((__m64 *)&highpass[column+8]);
		sign_pi8 = _mm_cmpgt_pi8(_mm_setzero_si64(), high_pi8);

		// Unpack the third four highpass coefficients
		high2_pi16 = _mm_unpacklo_pi8(high_pi8, sign_pi8);

		// Undo quantization
		high2_pi16 = _mm_mullo_pi16(high2_pi16, quantization);

		// Shift in the new pixels for the next stage of the loop
		low1_pi16 = _mm_srli_si64(low1_pi16, 32);
		temp_pi16 = _mm_slli_si64(low2_pi16, 32);
		low1_pi16 = _mm_or_si64(low1_pi16, temp_pi16);

		// Apply the even reconstruction filter to the lowpass band
		even_pi16 = low1_pi16;
		temp_pi16 = _mm_slli_pi16(low1_pi16, 3);
		temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1));
		even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
		temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
		even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

		// Apply the rounding adjustment
		even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
		// Divide by eight
		even_pi16 = _mm_srai_pi16(even_pi16, 3);

		// Shift in the next highpass coefficient
		high1_pi16 = _mm_srli_si64(high1_pi16, 2*16);
		high1_pi16 = _mm_or_si64(high1_pi16, _mm_slli_si64(high2_pi16, 16));

		// Add the highpass correction
		even_pi16 = _mm_adds_pi16(even_pi16, high1_pi16);
		even_pi16 = _mm_srai_pi16(even_pi16, 1);

		// Apply the odd reconstruction filter to the lowpass band
		odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
		odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
		temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
		odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
		odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

		// Apply the rounding adjustment
		odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
		// Divide by eight
		odd_pi16 = _mm_srai_pi16(odd_pi16, 3);

		// Subtract the highpass correction
		odd_pi16 = _mm_subs_pi16(odd_pi16, high1_pi16);
		odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

		// Interleave the even and odd results
		out_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
		//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());
		*(outptr++) = out_pi16;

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
		even += highpass[column] * highpass_quantization;
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowpass[column - 1];
		odd += lowpass[column + 1];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);
		odd += lowpass[column + 0];

		// Subtract the highpass correction
		odd -= highpass[column] * highpass_quantization;
		odd = DivideByShift(odd, 1);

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
	even += highpass[column] * highpass_quantization;
	even = DivideByShift(even, 1);

	// Place the even result in the even column
	*(colptr++) = SATURATE(even);

	// Apply the odd reconstruction filter to the lowpass band
	odd += 11 * lowpass[column + 0];
	odd -=  4 * lowpass[column - 1];
	odd +=  1 * lowpass[column - 2];
	odd += ROUNDING(odd,8);
	odd = DivideByShift(odd, 3);

	// Subtract the highpass correction
	odd -= highpass[column] * highpass_quantization;
	odd = DivideByShift(odd, 1);

	// Place the odd result in the odd column
	*(colptr++) = SATURATE(odd);

	//_mm_empty();	// Clear the mmx register state

#else
#error Have not implemented 8-bit lowpass coefficients
#endif
}
#endif //HACKDAN








// Apply the inverse horizontal transform to reconstruct a single row
void InvertHorizontalRow16s8sTo16sBuffered_scalar(PIXEL *lowpass,  			// Row of horizontal lowpass coefficients
									 	   int lowpass_quantization,	// lowpass quantization factor
										   PIXEL8S *highpass_data,		// Row of horizontal highpass coefficients
										   int highpass_quantization,	// highpass quantization factor
										   PIXEL *output,				// Row of reconstructed results
										   int width,					// Length of each row of horizontal coefficients
										   PIXEL *buffer)				// Buffer to hold the dequantized values
{
#if _DECODE_LOWPASS_16S
	const int column_step = 8;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int column;

	PIXEL *highline = buffer;


	PIXEL *colptr;

	int32_t even;
	int32_t odd;
	//int32_t lsb;

	PIXEL *highpass = (PIXEL *)highpass_data;

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Undo quantization for the highpass row
#if _DEQUANTIZE_IN_FSM
	highline = highpass;
#else
	DequantizeBandRow16s(highpass, width, highpass_quantization, highline);
#endif

	// Start processing at the beginning of the row
	column = 0;

	// Process the first two output points with special filters for the left border
	even = 0;
	odd = 0;

	// Apply the even reconstruction filter to the lowpass band
	even += 11 * lowpass[column + 0];
	even -=  4 * lowpass[column + 1];
	even +=  1 * lowpass[column + 2];
	even += 4;
	even >>= 3;

	// Add the highpass correction
	even += highline[column];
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
	odd += 4;
	odd >>= 3;

	// Subtract the highpass correction
	odd -= highline[column];
	odd = DivideByShift(odd, 1);

#if _UNALIGNED
	// Place the odd result in the odd column
	output[1] = SATURATE(odd);
#else
	// The output value will be stored later
	//remainder[1] = SATURATE(odd);
#endif

/*
	colptr = &output[2];
	for (column = 2; column < 8; column++)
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
		even += highline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowpass[column - 1];
		odd += lowpass[column + 1];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);
		odd += lowpass[column + 0];

		// Subtract the highpass correction
		odd -= highline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(colptr++) = SATURATE(odd);
	}
*/


	// The fast processing loop is one column behind the actual column
	column++;

	colptr = output;

#if _UNALIGNED
	// The last two output points have already been stored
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
		even = lowpass[column - 1];
		even -= lowpass[column + 1];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowpass[column + 0];

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		//even >>= _INVERSE_TEMPORAL_PRESCALE;
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd = -lowpass[column - 1];
		odd += lowpass[column + 1];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowpass[column + 0];

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);


		// Place the odd result in the odd column
		//odd >>= _INVERSE_TEMPORAL_PRESCALE;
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
	even += 4;
	even >>= 3;

	// Add the highpass correction
	even += highline[column];
	even = DivideByShift(even, 1);

	// Place the even result in the even column
	*(colptr++) = SATURATE(even);

	// Apply the odd reconstruction filter to the lowpass band
	odd += 11 * lowpass[column + 0];
	odd -=  4 * lowpass[column - 1];
	odd +=  1 * lowpass[column - 2];
	odd += 4;
	odd >>= 3;

	// Subtract the highpass correction
	odd -= highline[column];
	odd = DivideByShift(odd, 1);

	// Place the odd result in the odd column
	*(colptr++) = SATURATE(odd);

#else
#error Have not implemented 8-bit lowpass coefficients
#endif
}

void InvertHorizontalRow16s8sTo16sBuffered(PIXEL *lowpass, int lowpass_quantization, PIXEL8S *highpass_data, int highpass_quantization, PIXEL *output, int width, PIXEL *buffer)
{
	g_cfhd_simd.invert_horizontal_row16s8s_to16s_buffered(lowpass, lowpass_quantization, highpass_data, highpass_quantization, output, width, buffer);
}









/***SSE2 Only***/

// Apply the inverse horizontal transform to reconstruct a single row
void InvertHorizontalRow16s_scalar(PIXEL *lowpass,  			// Row of horizontal lowpass coefficients
							//int lowpass_quantization,	// lowpass quantization factor
							PIXEL *highpass,			// Row of horizontal highpass coefficients
							//int highpass_quantization,// highpass quantization factor
							PIXEL *output,				// Row of reconstructed results
							int width)					// Length of each row of horizontal coefficients
							//PIXEL *buffer)			// Buffer to hold the dequantized values
{
	const int column_step = 8;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int column;


	PIXEL *colptr;

	int32_t even;
	int32_t odd;

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Assume that quantization has already been performed by the decoder
	//DequantizeBandRow16s(highpass_data, width, highpass_quantization, highpass);

	// Start processing at the beginning of the row
	column = 0;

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

	// Apply the odd reconstruction filter to the lowpass band
	odd += 5 * lowpass[column + 0];
	odd += 4 * lowpass[column + 1];
	odd -= 1 * lowpass[column + 2];
	odd += ROUNDING(odd,8);
	odd = DivideByShift(odd, 3);

	// Subtract the highpass correction
	odd -= highpass[column];
	odd = DivideByShift(odd, 1);

	//even = 100;		//***DEBUG***
	//odd = 100;		//***DEBUG***


	// The fast processing loop is one column behind the actual column
	column++;

	colptr = output;

	// Store the last two output points produced by the loop
	*(colptr++) = SATURATE(even);
	*(colptr++) = SATURATE(odd);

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
		even = DivideByShift(even, 1);

		//even = 100;		//***DEBUG***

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
		odd = DivideByShift(odd, 1);

		//odd = 100;		//***DEBUG***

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

	//even = 100;		//***DEBUG***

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

	//odd = 100;		//***DEBUG***

	// Place the odd result in the odd column
	*(colptr++) = SATURATE(odd);
}

void InvertHorizontalRow16s(PIXEL *lowpass,  PIXEL *highpass,  PIXEL *output, int width)
{
	g_cfhd_simd.invert_horizontal_row16s(lowpass, highpass, output, width);
}




void BypassHorizontalRow16s_scalar(PIXEL *lowpass,  			// Row of horizontal lowpass coefficients
							//int lowpass_quantization,	// lowpass quantization factor
							PIXEL *highpass,			// Row of horizontal highpass coefficients
							//int highpass_quantization,// highpass quantization factor
							PIXEL *output,				// Row of reconstructed results
							int width)					// Length of each row of horizontal coefficients
							//PIXEL *buffer)			// Buffer to hold the dequantized values
{
	const int column_step = 8;
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);
	int column;


	// The fast loop merges values from different phases to allow aligned stores
	PIXEL *colptr = &output[0];

	// Start processing at the beginning of the row
	column = 0;



	// Process the rest of the columns up to the last column in the row
	for (; column < last_column; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		//int32_t odd = 0;		// Result of convolution with odd filter

		even = lowpass[column + 0];
		even = DivideByShift(even, 1);
		// Place the even result in the even column
		colptr[column] = SATURATE(even);
	}
}

void BypassHorizontalRow16s(PIXEL *lowpass,  PIXEL *highpass,  PIXEL *output, int width)
{
	g_cfhd_simd.bypass_horizontal_row16s(lowpass, highpass, output, width);
}








// Apply the inverse horizontal transform to reconstruct a single row
void InvertHorizontalRow8sBuffered_scalar(PIXEL8S *lowpass_data,			// Row of horizontal lowpass coefficients
								   int lowpass_quantization,	// Lowpass quantization factor
								   PIXEL8S *highpass_data,			// Row of horizontal highpass coefficients
								   int highpass_quantization,	// Highpass quantization factor
								   PIXEL   *output,				// Row of reconstructed results
								   int width,					// Length of each row of horizontal coefficients
								   PIXEL *buffer)				// Buffer to hold the dequantized values
{
	// Need to implement this routine for 8-bit decoding

#if _DECODE_LOWPASS_16S
	const int column_step = 8;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int column;


	PIXEL *lowline = buffer;
	PIXEL *highline = buffer + width;

	// Some calculations can extend past the true length of the row
	//int row_length = ALIGN16(width);


	// Two 16-bit coefficients from the previous loop iteration
	//short remainder[2];

	PIXEL *colptr;

	int32_t even;
	int32_t odd;
	//int32_t lsb;

	PIXEL *lowpass = (PIXEL *)lowpass_data;
	PIXEL *highpass = (PIXEL *)highpass_data;

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Align the highpass buffer to a 16 byte boundary
	highline = (PIXEL *)ALIGN16(highline);

	// Check that both row buffers are properly aligned
	assert(ISALIGNED16(lowline));
	assert(ISALIGNED16(highline));

	// Undo quantization for the lowpass and highpass bands
#if _DEQUANTIZE_IN_FSM
	lowline = lowpass;
	highline = highpass;
#else
	DequantizeBandRow16s(lowpass, row_length, lowpass_quantization, lowline);
	DequantizeBandRow16s(highpass, row_length, highpass_quantization, highline);
#endif

	// Start processing at the beginning of the row
	column = 0;

	// Process the first two output points with special filters for the left border
	even = 0;
	odd = 0;

	// Apply the even reconstruction filter to the lowpass band
	even += 11 * lowline[column + 0];
	even -=  4 * lowline[column + 1];
	even +=  1 * lowline[column + 2];
	even += ROUNDING(even,8);
	even = DivideByShift(even, 3);

	// Add the highpass correction
	even += highline[column];
	even = DivideByShift(even, 1);

#if _UNALIGNED
	// Place the even result in the even column
	output[0] = SATURATE(even);
#else
	// The output value will be stored later
	//remainder[0] = SATURATE(even);
#endif

	// Apply the odd reconstruction filter to the lowpass band
	odd += 5 * lowline[column + 0];
	odd += 4 * lowline[column + 1];
	odd -= 1 * lowline[column + 2];
	odd += ROUNDING(odd,8);
	odd = DivideByShift(odd, 3);

	// Subtract the highpass correction
	odd -= highline[column];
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
		even += lowline[column - 1];
		even -= lowline[column + 1];
		even += 4; //DAN20050921
		even >>= 3;
		even += lowline[column + 0];

		// Add the highpass correction
		even += highline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd -= lowline[column - 1];
		odd += lowline[column + 1];
		odd += 4; //DAN20050921
		odd >>= 3;
		odd += lowline[column + 0];

		// Subtract the highpass correction
		odd -= highline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(colptr++) = SATURATE(odd);
	}

	// Should have exited the loop at the column for right border processing
	assert(column == last_column);

	// Process the last two output points with special filters for the right border
	even = 0;
	odd = 0;

	// Apply the even reconstruction filter to the lowpass band
	even += 5 * lowline[column + 0];
	even += 4 * lowline[column - 1];
	even -= 1 * lowline[column - 2];
	even += 4;
	even >>= 3;

	// Add the highpass correction
	even += highline[column];
	even = DivideByShift(even, 1);

	// Place the even result in the even column
	*(colptr++) = SATURATE(even);

	// Apply the odd reconstruction filter to the lowpass band
	odd += 11 * lowline[column + 0];
	odd -=  4 * lowline[column - 1];
	odd +=  1 * lowline[column - 2];
	odd += 4;
	odd >>= 3;

	// Subtract the highpass correction
	odd -= highline[column];
	odd = DivideByShift(odd, 1);

	// Place the odd result in the odd column
	*(colptr++) = SATURATE(odd);

#else
#error Have not implemented 8-bit lowpass coefficients
#endif
}

void InvertHorizontalRow8sBuffered(PIXEL8S *lowpass_data, int lowpass_quantization, PIXEL8S *highpass_data, int highpass_quantization, PIXEL   *output, int width, PIXEL *buffer)
{
	g_cfhd_simd.invert_horizontal_row8s_buffered(lowpass_data, lowpass_quantization, highpass_data, highpass_quantization, output, width, buffer);
}


#if _DEBUG

//#if BUILD_PROSPECT

// Apply the inverse horizontal transform to reconstruct a single row using pixel duplication
void InvertHorizontalRowDuplicated16s(PIXEL *lowpass,				// Row of horizontal lowpass coefficients
									  int lowpass_quantization,		// Lowpass quantization factor
									  PIXEL8S *highpass_data,		// Row of horizontal highpass coefficients
									  int highpass_quantization,	// highpass quantization factor
									  PIXEL *output,				// Row of reconstructed results
									  int width,					// Length of each row of horizontal coefficients
									  PIXEL *buffer)				// Buffer to hold the dequantized values
{
	const int column_step = 8;
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);
	int column;


	PIXEL *colptr;

	// Start processing at the beginning of the row
	column = 0;


	colptr = output;

	// Process the rest of the columns up to the last column in the row
	for (; column < last_column; column++)
	{
		int32_t even;
		int32_t odd;

		// Apply the even reconstruction filter to the lowpass band
		even = lowpass[column + 0];
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd = lowpass[column + 0];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(colptr++) = SATURATE(odd);
	}

	// Should have exited the loop at the column for right border processing
	assert(column == last_column);
}
//#endif //BUILD_PROSPECT

#endif


#if 1

// Apply the inverse spatial (horizontal and vertical) transform by
// performing the inverse horizontal transform as each row is output
// by the inverse vertical transform.

#if 0	//_PROCESSOR_DISPATCH		// This routine contains only MMX optimizations

__declspec(cpu_dispatch(Pentium_II,Pentium_III,Pentium_4,Generic))

void InvertSpatialQuant8s(PIXEL8S *lowlow_band, int lowlow_pitch,
						  PIXEL8S *lowhigh_band, int lowhigh_pitch,
						  PIXEL8S *highlow_band, int highlow_pitch,
						  PIXEL8S *highhigh_band, int highhigh_pitch,
						  PIXEL *output_image, int output_pitch,
						  ROI roi, PIXEL *buffer, size_t buffer_size,
						  int quantization[])
{
	// Stub routine for processor specific dispatch
}

__declspec(cpu_specific(Pentium_II))

#endif


// Adapted from the 8s version above
void InvertSpatialQuantOverflowProtected16s(PIXEL *lowlow_band, int lowlow_pitch,
											PIXEL *lowhigh_band, int lowhigh_pitch,
											PIXEL *highlow_band, int highlow_pitch,
											PIXEL *highhigh_band, int highhigh_pitch,
											PIXEL *output_image, int output_pitch,
											ROI roi, PIXEL *buffer, size_t buffer_size,
											int quantization[])
{
	PIXEL *lowlow = (PIXEL *)lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *output = output_image;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;					// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int width = roi.width;
	int height = roi.height;
	int last_row = height - 1;
	int row, column;

	SCRATCH scratch_buffer = SCRATCH_INITIALIZER(buffer, buffer_size);
	SCRATCH *scratch = &scratch_buffer;
	PIXEL *lowhigh_line[3];
	PIXEL *highlow_line;
	PIXEL *highhigh_line;

	//int lowlow_quantization = quantization[LL_BAND];
	//int highlow_quantization = quantization[HL_BAND];
	//int lowhigh_quantization = quantization[LH_BAND];
	//int highhigh_quantization = quantization[HH_BAND];

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of
	// vertical results and 5 rows of dequantized highpass coefficients
	assert(buffer_size >= (9 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	even_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Compute the positions of the dequantized highpass rows
	lowhigh_line[0] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[1] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[2] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highlow_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highhigh_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Apply the vertical border filter to the first row
	row = 0;

	// Dequantize three rows of highpass coefficients in the lowhigh band
#if _DEQUANTIZE_IN_FSM
	lowhigh_line[0] = lowhigh;
	lowhigh_line[1] = lowhigh+lowhigh_pitch;
	lowhigh_line[2] = lowhigh+2*lowhigh_pitch;

	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(lowhigh, width, lowhigh_quantization, lowhigh_line[0]);
	DequantizeBandRow16s(lowhigh+lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[1]);
	DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);

	// Dequantize one row of coefficients each in the highlow and highhigh bands
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh_line[0][column];
		even -=  4 * lowhigh_line[1][column];
		even +=  1 * lowhigh_line[2][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh_line[0][column];
		odd += 4 * lowhigh_line[1][column];
		odd -= 1 * lowhigh_line[2][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

#if (0 && DEBUG)
	if (logfile) {
		DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
		DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
	}
#endif

	// Apply the inverse horizontal transform to the even and odd rows (without descaling)
	InvertHorizontalStrip16s(lowpass, lowpass_pitch, highpass, highpass_pitch,
								 output, (int)output_row_size, strip);

	// Advance to the next pair of even and odd output rows
	output += 2 * output_pitch;

	// Do not advance the lowpass row pointers until after the fast loop
	//lowlow += lowlow_pitch;
	//lowhigh += lowhigh_pitch;

	// Always advance the highpass row pointers
	highlow += highlow_pitch;
	highhigh += highhigh_pitch;

	// Advance the row index
	row++;

	// Process the middle rows using the interior reconstruction filters
	for (; row < last_row; row++)
	{
//		assert(0);

		// Dequantize one row from each of the two highpass bands
#if _DEQUANTIZE_IN_FSM
		highlow_line = highlow;
		highhigh_line = highhigh;
#else
		DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
		DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

		// Start at the first column
		column = 0;

		
		// Process the rest of the row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter
			int32_t addition, diff;


			/***** Compute the vertical inverse for the left two bands *****/

			// Apply the even reconstruction filter to the lowpass band
			even += lowlow[column + 0 * lowlow_pitch];
			even -= lowlow[column + 2 * lowlow_pitch];
			even += 4; //DAN20050921
			even >>= 3;
			addition = (lowlow[column + 1 * lowlow_pitch] + highlow_line[column]);
			even += addition;

			// Add the highpass correction
			//even += highlow_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowlow[column + 0 * lowlow_pitch];
			odd += lowlow[column + 2 * lowlow_pitch];
			odd += 4; //DAN20050921
			odd >>= 3;
			diff = (lowlow[column + 1 * lowlow_pitch] - highlow_line[column]);
			odd += diff;

			// Subtract the highpass correction
			//odd -= highlow_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[column] = SATURATE(odd);


			/***** Compute the vertical inverse for the right two bands *****/

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lowhigh_line[0][column];
			even -= lowhigh_line[2][column];
			even += 4; //DAN20050921
			even >>= 3;
			addition = (lowhigh_line[1][column]+highhigh_line[column]);
			even += addition;

			// Add the highpass correction
			//even += highhigh_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowhigh_line[0][column];
			odd += lowhigh_line[2][column];
			odd += 4; //DAN20050921
			odd >>= 3;
			diff = (lowhigh_line[1][column] - highhigh_line[column]);
			odd += diff;

			// Subtract the highpass correction
			//odd -= highhigh_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[column] = SATURATE(odd);
		}
		
		InvertHorizontalStrip16s(lowpass, lowpass_pitch,
									 highpass, highpass_pitch,
									 output, (int)output_row_size, strip);

		// Advance to the next input rows and skip the next output row
		lowlow += lowlow_pitch;
		lowhigh += lowhigh_pitch;
		highlow += highlow_pitch;
		highhigh += highhigh_pitch;
		output += 2 * output_pitch;

		if (row < last_row - 1) {
			PIXEL *temp = lowhigh_line[0];
			lowhigh_line[0] = lowhigh_line[1];
			lowhigh_line[1] = lowhigh_line[2];
			lowhigh_line[2] = temp;

			// Undo quantization for the next row in the lowhigh band
		  #if _DEQUANTIZE_IN_FSM
			lowhigh_line[2] = lowhigh+2*lowhigh_pitch;
		  #else
			DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);
		  #endif
		}
	}


	// Should have exited the loop at the last row
	assert(row == last_row);

	// Undo quantization for the highlow and highhigh bands
#if _DEQUANTIZE_IN_FSM
	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh_line[2][column];
		even += 4 * lowhigh_line[1][column];
		even -= 1 * lowhigh_line[0][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh_line[2][column];
		odd -=  4 * lowhigh_line[1][column];
		odd +=  1 * lowhigh_line[0][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
								 highpass, highpass_pitch,
								 output, (int)output_row_size, strip);
}

// Adapted from the 8s version above
void InvertSpatialQuant16s_scalar(PIXEL *lowlow_band, int lowlow_pitch,
						  PIXEL *lowhigh_band, int lowhigh_pitch,
						  PIXEL *highlow_band, int highlow_pitch,
						  PIXEL *highhigh_band, int highhigh_pitch,
						  PIXEL *output_image, int output_pitch,
						  ROI roi, PIXEL *buffer, size_t buffer_size,
						  int quantization[])
{
	PIXEL *lowlow = (PIXEL *)lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *output = output_image;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;					// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int width = roi.width;
	int height = roi.height;
	int last_row = height - 1;
	int row, column;

	SCRATCH scratch_buffer = SCRATCH_INITIALIZER(buffer, buffer_size);
	SCRATCH *scratch = &scratch_buffer;
	PIXEL *lowhigh_line[3];
	PIXEL *highlow_line;
	PIXEL *highhigh_line;

	//int lowlow_quantization = quantization[LL_BAND];
	//int highlow_quantization = quantization[HL_BAND];
	//int lowhigh_quantization = quantization[LH_BAND];
	//int highhigh_quantization = quantization[HH_BAND];

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of
	// vertical results and 5 rows of dequantized highpass coefficients
	assert(buffer_size >= (9 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	even_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Compute the positions of the dequantized highpass rows
	lowhigh_line[0] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[1] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[2] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highlow_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highhigh_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Apply the vertical border filter to the first row
	row = 0;

	// Dequantize three rows of highpass coefficients in the lowhigh band
#if _DEQUANTIZE_IN_FSM
	lowhigh_line[0] = lowhigh;
	lowhigh_line[1] = lowhigh+lowhigh_pitch;
	lowhigh_line[2] = lowhigh+2*lowhigh_pitch;

	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(lowhigh, width, lowhigh_quantization, lowhigh_line[0]);
	DequantizeBandRow16s(lowhigh+lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[1]);
	DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);

	// Dequantize one row of coefficients each in the highlow and highhigh bands
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even >>= 1;//DAN20050913 - DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd >>= 1;//DAN20050913 - DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh_line[0][column];
		even -=  4 * lowhigh_line[1][column];
		even +=  1 * lowhigh_line[2][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even >>= 1;//DAN20050913 - DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh_line[0][column];
		odd += 4 * lowhigh_line[1][column];
		odd -= 1 * lowhigh_line[2][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd >>= 1;//DAN20050913 - DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

#if (0 && DEBUG)
	if (logfile) {
		DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
		DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
	}
#endif

	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, (int)output_row_size, strip);

	// Advance to the next pair of even and odd output rows
	output += 2 * output_pitch;

	// Do not advance the lowpass row pointers until after the fast loop
	//lowlow += lowlow_pitch;
	//lowhigh += lowhigh_pitch;

	// Always advance the highpass row pointers
	highlow += highlow_pitch;
	highhigh += highhigh_pitch;

	// Advance the row index
	row++;

	// Process the middle rows using the interior reconstruction filters
	for (; row < last_row; row++)
	{

		// Dequantize one row from each of the two highpass bands
	#if _DEQUANTIZE_IN_FSM
		highlow_line = highlow;
		highhigh_line = highhigh;
	#else
		DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
		DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
	#endif

		// Start at the first column
		column = 0;


#if (0 && DEBUG)
		if (logfile) {
			DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
			DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
		}
#endif

		// Process the rest of the row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			// Compute the vertical inverse for the left two bands //

			// Apply the even reconstruction filter to the lowpass band
			even += lowlow[column + 0 * lowlow_pitch];
			even -= lowlow[column + 2 * lowlow_pitch];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowlow[column + 1 * lowlow_pitch];

			// Add the highpass correction
			even += highlow_line[column];
			even >>= 1;//DAN20050913 - DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowlow[column + 0 * lowlow_pitch];
			odd += lowlow[column + 2 * lowlow_pitch];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowlow[column + 1 * lowlow_pitch];

			// Subtract the highpass correction
			odd -= highlow_line[column];
			odd >>= 1;//DAN20050913 - DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[column] = SATURATE(odd);


			// Compute the vertical inverse for the right two bands //

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lowhigh_line[0][column];
			even -= lowhigh_line[2][column];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowhigh_line[1][column];

			// Add the highpass correction
			even += highhigh_line[column];
			even >>= 1;//DAN20050913 - DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowhigh_line[0][column];
			odd += lowhigh_line[2][column];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowhigh_line[1][column];

			// Subtract the highpass correction
			odd -= highhigh_line[column];
			odd >>= 1;//DAN20050913 - DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[column] = SATURATE(odd);
		}

#if (0 && DEBUG)
		if (logfile) {
			DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
			DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
		}
#endif

		// Apply the inverse horizontal transform to the even and odd rows and descale the results
		InvertHorizontalStrip16s(lowpass, lowpass_pitch,
								 highpass, highpass_pitch,
								 output, (int)output_row_size, strip);

		// Advance to the next input rows and skip the next output row
		lowlow += lowlow_pitch;
		lowhigh += lowhigh_pitch;
		highlow += highlow_pitch;
		highhigh += highhigh_pitch;
		output += 2 * output_pitch;

		if (row < last_row - 1) {
			PIXEL *temp = lowhigh_line[0];
			lowhigh_line[0] = lowhigh_line[1];
			lowhigh_line[1] = lowhigh_line[2];
			lowhigh_line[2] = temp;

			// Undo quantization for the next row in the lowhigh band
		  #if _DEQUANTIZE_IN_FSM
			lowhigh_line[2] = lowhigh+2*lowhigh_pitch;
		  #else
			DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);
		  #endif
		}
	}


	// Should have exited the loop at the last row
	assert(row == last_row);

	// Undo quantization for the highlow and highhigh bands
#if _DEQUANTIZE_IN_FSM
	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += 4; //DAN20050921
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even >>= 1;//DAN20050913 - DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += 4; //DAN20050921
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd >>= 1;//DAN20050913 - DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh_line[2][column];
		even += 4 * lowhigh_line[1][column];
		even -= 1 * lowhigh_line[0][column];
		even += 4; //DAN20050921
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even >>= 1;//DAN20050913 - DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh_line[2][column];
		odd -=  4 * lowhigh_line[1][column];
		odd +=  1 * lowhigh_line[0][column];
		odd += 4; //DAN20050921
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd >>= 1;//DAN20050913 - DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, (int)output_row_size, strip);
}

void InvertSpatialQuant16s(PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int quantization[])
{
	g_cfhd_simd.invert_spatial_quant16s(lowlow_band, lowlow_pitch, lowhigh_band, lowhigh_pitch, highlow_band, highlow_pitch, highhigh_band, highhigh_pitch, output_image, output_pitch, roi, buffer, buffer_size, quantization);
}

///universal decoder
// Spatial transform inversion with descaling
void InvertSpatialQuantDescale16s_scalar(PIXEL *lowlow_band, int lowlow_pitch,
								  PIXEL *lowhigh_band, int lowhigh_pitch,
								  PIXEL *highlow_band, int highlow_pitch,
								  PIXEL *highhigh_band, int highhigh_pitch,
								  PIXEL *output_image, int output_pitch,
								  ROI roi, PIXEL *buffer, size_t buffer_size,
								  int descale, int quantization[])
{
	PIXEL *lowlow = (PIXEL *)lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *output = output_image;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;					// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int width = roi.width;
	int height = roi.height;
	int last_row = height - 1;
	int row, column;

	SCRATCH scratch_buffer = SCRATCH_INITIALIZER(buffer, buffer_size);
	SCRATCH *scratch = &scratch_buffer;
	PIXEL *lowhigh_line[3];
	PIXEL *highlow_line;
	PIXEL *highhigh_line;

	//int lowlow_quantization = quantization[LL_BAND];
	//int highlow_quantization = quantization[HL_BAND];
	//int lowhigh_quantization = quantization[LH_BAND];
	//int highhigh_quantization = quantization[HH_BAND];

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of
	// vertical results and 5 rows of dequantized highpass coefficients
	assert(buffer_size >= (9 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	even_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Compute the positions of the dequantized highpass rows
	lowhigh_line[0] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[1] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[2] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highlow_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highhigh_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Apply the vertical border filter to the first row
	row = 0;

	// Dequantize three rows of highpass coefficients in the lowhigh band
#if _DEQUANTIZE_IN_FSM
	lowhigh_line[0] = lowhigh;
	lowhigh_line[1] = lowhigh+lowhigh_pitch;
	lowhigh_line[2] = lowhigh+2*lowhigh_pitch;

	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(lowhigh, width, lowhigh_quantization, lowhigh_line[0]);
	DequantizeBandRow16s(lowhigh+lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[1]);
	DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);

	// Dequantize one row of coefficients each in the highlow and highhigh bands
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		/***** Compute the vertical inverse for the left two bands *****/

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		/***** Compute the vertical inverse for the right two bands *****/

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh_line[0][column];
		even -=  4 * lowhigh_line[1][column];
		even +=  1 * lowhigh_line[2][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh_line[0][column];
		odd += 4 * lowhigh_line[1][column];
		odd -= 1 * lowhigh_line[2][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

#if (0 && DEBUG)
	if (logfile) {
		DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
		DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
	}
#endif

	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStripDescale16s(lowpass, lowpass_pitch,
									highpass, highpass_pitch,
									output, (int)output_row_size,
									strip, descale);

	// Advance to the next pair of even and odd output rows
	output += 2 * output_pitch;

	// Do not advance the lowpass row pointers until after the fast loop
	//lowlow += lowlow_pitch;
	//lowhigh += lowhigh_pitch;

	// Always advance the highpass row pointers
	highlow += highlow_pitch;
	highhigh += highhigh_pitch;

	// Advance the row index
	row++;

	// Process the middle rows using the interior reconstruction filters
	for (; row < last_row; row++)
	{

		// Dequantize one row from each of the two highpass bands
	#if _DEQUANTIZE_IN_FSM
		highlow_line = highlow;
		highhigh_line = highhigh;
	#else
		DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
		DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
	#endif

		// Start at the first column
		column = 0;


#if (0 && DEBUG)
		if (logfile) {
			DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
			DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
		}
#endif

		// Process the rest of the row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			/***** Compute the vertical inverse for the left two bands *****/

			// Apply the even reconstruction filter to the lowpass band
			even += lowlow[column + 0 * lowlow_pitch];
			even -= lowlow[column + 2 * lowlow_pitch];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowlow[column + 1 * lowlow_pitch];

			// Add the highpass correction
			even += highlow_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowlow[column + 0 * lowlow_pitch];
			odd += lowlow[column + 2 * lowlow_pitch];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowlow[column + 1 * lowlow_pitch];

			// Subtract the highpass correction
			odd -= highlow_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[column] = SATURATE(odd);


			/***** Compute the vertical inverse for the right two bands *****/

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lowhigh_line[0][column];
			even -= lowhigh_line[2][column];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowhigh_line[1][column];

			// Add the highpass correction
			even += highhigh_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowhigh_line[0][column];
			odd += lowhigh_line[2][column];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowhigh_line[1][column];

			// Subtract the highpass correction
			odd -= highhigh_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[column] = SATURATE(odd);
		}

#if (0 && DEBUG)
		if (logfile) {
			DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
			DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
		}
#endif

		// Apply the inverse horizontal transform to the even and odd rows and descale the results
		InvertHorizontalStripDescale16s(lowpass, lowpass_pitch,
										highpass, highpass_pitch,
										output, (int)output_row_size,
										strip, descale);

		// Advance to the next input rows and skip the next output row
		lowlow += lowlow_pitch;
		lowhigh += lowhigh_pitch;
		highlow += highlow_pitch;
		highhigh += highhigh_pitch;
		output += 2 * output_pitch;

		if (row < last_row - 1) {
			PIXEL *temp = lowhigh_line[0];
			lowhigh_line[0] = lowhigh_line[1];
			lowhigh_line[1] = lowhigh_line[2];
			lowhigh_line[2] = temp;

			// Undo quantization for the next row in the lowhigh band
		  #if _DEQUANTIZE_IN_FSM
			lowhigh_line[2] = lowhigh+2*lowhigh_pitch;
		  #else
			DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);
		  #endif
		}
	}



	// Should have exited the loop at the last row
	assert(row == last_row);

	// Undo quantization for the highlow and highhigh bands
#if _DEQUANTIZE_IN_FSM
	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh_line[2][column];
		even += 4 * lowhigh_line[1][column];
		even -= 1 * lowhigh_line[0][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh_line[2][column];
		odd -=  4 * lowhigh_line[1][column];
		odd +=  1 * lowhigh_line[0][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStripDescale16s(lowpass, lowpass_pitch,
									highpass, highpass_pitch,
									output, (int)output_row_size,
									strip, descale);
}

void InvertSpatialQuantDescale16s(PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int descale, int quantization[])
{
	g_cfhd_simd.invert_spatial_quant_descale16s(lowlow_band, lowlow_pitch, lowhigh_band, lowhigh_pitch, highlow_band, highlow_pitch, highhigh_band, highhigh_pitch, output_image, output_pitch, roi, buffer, buffer_size, descale, quantization);
}

#endif


#if 0

// Adapted from the 8s version above
void InvertSpatialPrescaledQuant16s(PIXEL *lowlow_band, int lowlow_pitch,
									PIXEL *lowhigh_band, int lowhigh_pitch,
									PIXEL *highlow_band, int highlow_pitch,
									PIXEL *highhigh_band, int highhigh_pitch,
									PIXEL *output_image, int output_pitch,
									ROI roi, PIXEL *buffer, size_t buffer_size,
									int quantization[])
{
	PIXEL *lowlow = (PIXEL *)lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *output = output_image;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *even_output;
	PIXEL *odd_output;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;					// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int width = roi.width;
	int height = roi.height;
	int last_row = height - 1;
	int row, column;

	SCRATCH scratch_buffer = SCRATCH_INITIALIZER(buffer, buffer_size);
	SCRATCH *scratch = &scratch_buffer;
	PIXEL *lowhigh_line[3];
	PIXEL *highlow_line;
	PIXEL *highhigh_line;

	int lowlow_quantization = quantization[LL_BAND];
	int highlow_quantization = quantization[HL_BAND];
	int lowhigh_quantization = quantization[LH_BAND];
	int highhigh_quantization = quantization[HH_BAND];

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of
	// vertical results and 5 rows of dequantized highpass coefficients
	assert(buffer_size >= (9 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	even_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = 2 * buffer_row_size;
	highpass_pitch = 2 * buffer_row_size;

	// Compute the positions of the dequantized highpass rows
	lowhigh_line[0] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[1] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[2] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highlow_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highhigh_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Apply the vertical border filter to the first row
	row = 0;

	// Dequantize three rows of highpass coefficients in the lowhigh band
#if _DEQUANTIZE_IN_FSM
	lowhigh_line[0] = lowhigh;
	lowhigh_line[1] = lowhigh+lowhigh_pitch;
	lowhigh_line[2] = lowhigh+2*lowhigh_pitch;

	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(lowhigh, width, lowhigh_quantization, lowhigh_line[0]);
	DequantizeBandRow16s(lowhigh+lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[1]);
	DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);

	// Dequantize one row of coefficients each in the highlow and highhigh bands
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh_line[0][column];
		even -=  4 * lowhigh_line[1][column];
		even +=  1 * lowhigh_line[2][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh_line[0][column];
		odd += 4 * lowhigh_line[1][column];
		odd -= 1 * lowhigh_line[2][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

#if (0 && DEBUG)
	if (logfile) {
		DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
		DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
	}
#endif

	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStripDescale16s(lowpass, lowpass_pitch,
									highpass, highpass_pitch,
									output, output_row_size, strip);

	// Advance to the next pair of even and odd output rows
	output += 2 * output_pitch;

	// Do not advance the lowpass row pointers until after the fast loop
	//lowlow += lowlow_pitch;
	//lowhigh += lowhigh_pitch;

	// Always advance the highpass row pointers
	highlow += highlow_pitch;
	highhigh += highhigh_pitch;

	// Advance the row index
	row++;

	// Process the middle rows using the interior reconstruction filters
	for (; row < last_row; row++)
	{

		// Dequantize one row from each of the two highpass bands
	#if _DEQUANTIZE_IN_FSM
		highlow_line = highlow;
		highhigh_line = highhigh;
	#else
		DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
		DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
	#endif

		// Start at the first column
		column = 0;


#if (0 && DEBUG)
		if (logfile) {
			DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
			DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
		}
#endif

		// Process the rest of the row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			// Compute the vertical inverse for the left two bands //

			// Apply the even reconstruction filter to the lowpass band
			even += lowlow[column + 0 * lowlow_pitch];
			even -= lowlow[column + 2 * lowlow_pitch];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowlow[column + 1 * lowlow_pitch];

			// Add the highpass correction
			even += highlow_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowlow[column + 0 * lowlow_pitch];
			odd += lowlow[column + 2 * lowlow_pitch];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowlow[column + 1 * lowlow_pitch];

			// Subtract the highpass correction
			odd -= highlow_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[column] = SATURATE(odd);


			// Compute the vertical inverse for the right two bands //

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lowhigh_line[0][column];
			even -= lowhigh_line[2][column];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowhigh_line[1][column];

			// Add the highpass correction
			even += highhigh_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowhigh_line[0][column];
			odd += lowhigh_line[2][column];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowhigh_line[1][column];

			// Subtract the highpass correction
			odd -= highhigh_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[column] = SATURATE(odd);
		}

#if (0 && DEBUG)
		if (logfile) {
			DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
			DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
		}
#endif

		// Apply the inverse horizontal transform to the even and odd rows and descale the results
		InvertHorizontalStripDescale16s(lowpass, lowpass_pitch,
										highpass, highpass_pitch,
										output, output_row_size, strip);

		// Advance to the next input rows and skip the next output row
		lowlow += lowlow_pitch;
		lowhigh += lowhigh_pitch;
		highlow += highlow_pitch;
		highhigh += highhigh_pitch;
		output += 2 * output_pitch;

		if (row < last_row - 1) {
			PIXEL *temp = lowhigh_line[0];
			lowhigh_line[0] = lowhigh_line[1];
			lowhigh_line[1] = lowhigh_line[2];
			lowhigh_line[2] = temp;

			// Undo quantization for the next row in the lowhigh band
		  #if _DEQUANTIZE_IN_FSM
			lowhigh_line[2] = lowhigh+2*lowhigh_pitch;
		  #else
			DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);
		  #endif
		}
	}

	//_mm_empty();	// Clear the mmx register state


	// Should have exited the loop at the last row
	assert(row == last_row);

	// Undo quantization for the highlow and highhigh bands
#if _DEQUANTIZE_IN_FSM
	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh_line[2][column];
		even += 4 * lowhigh_line[1][column];
		even -= 1 * lowhigh_line[0][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh_line[2][column];
		odd -=  4 * lowhigh_line[1][column];
		odd +=  1 * lowhigh_line[0][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStripDescale16s(lowpass, lowpass_pitch,
									highpass, highpass_pitch,
									output, output_row_size, strip);
}

#else

//universal decoder
// New version of InvertSpatialPrescaledQuant16s with better naming convention
void InvertSpatialQuant1x16s(PIXEL *lowlow_band, int lowlow_pitch,
							 PIXEL *lowhigh_band, int lowhigh_pitch,
							 PIXEL *highlow_band, int highlow_pitch,
							 PIXEL *highhigh_band, int highhigh_pitch,
							 PIXEL *output_image, int output_pitch,
							 ROI roi, PIXEL *buffer, size_t buffer_size,
							 int quantization[])
{
	PIXEL *lowlow = (PIXEL *)lowlow_band;
	PIXEL *lowhigh = lowhigh_band;
	PIXEL *highlow = highlow_band;
	PIXEL *highhigh = highhigh_band;
	PIXEL *output = output_image;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;					// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int width = roi.width;
	int height = roi.height;
	int last_row = height - 1;
	int row, column;

	SCRATCH scratch_buffer = SCRATCH_INITIALIZER(buffer, buffer_size);
	SCRATCH *scratch = &scratch_buffer;
	PIXEL *lowhigh_line[3];
	PIXEL *highlow_line;
	PIXEL *highhigh_line;

	//int lowlow_quantization = quantization[LL_BAND];
	//int highlow_quantization = quantization[HL_BAND];
	//int lowhigh_quantization = quantization[LH_BAND];
	//int highhigh_quantization = quantization[HH_BAND];

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of
	// vertical results and 5 rows of dequantized highpass coefficients
	assert(buffer_size >= (9 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	even_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Compute the positions of the dequantized highpass rows
	lowhigh_line[0] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[1] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[2] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highlow_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highhigh_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL);
	highlow_pitch /= sizeof(PIXEL);
	highhigh_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Apply the vertical border filter to the first row
	row = 0;

	// Dequantize three rows of highpass coefficients in the lowhigh band
#if _DEQUANTIZE_IN_FSM
	lowhigh_line[0] = lowhigh;
	lowhigh_line[1] = lowhigh+lowhigh_pitch;
	lowhigh_line[2] = lowhigh+2*lowhigh_pitch;

	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(lowhigh, width, lowhigh_quantization, lowhigh_line[0]);
	DequantizeBandRow16s(lowhigh+lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[1]);
	DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);

	// Dequantize one row of coefficients each in the highlow and highhigh bands
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh_line[0][column];
		even -=  4 * lowhigh_line[1][column];
		even +=  1 * lowhigh_line[2][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh_line[0][column];
		odd += 4 * lowhigh_line[1][column];
		odd -= 1 * lowhigh_line[2][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

#if (0 && DEBUG)
	if (logfile) {
		DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
		DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
	}
#endif

	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStrip1x16s(lowpass, lowpass_pitch,
							   highpass, highpass_pitch,
							   output, (int)output_row_size, strip);

	// Advance to the next pair of even and odd output rows
	output += 2 * output_pitch;

	// Do not advance the lowpass row pointers until after the fast loop
	//lowlow += lowlow_pitch;
	//lowhigh += lowhigh_pitch;

	// Always advance the highpass row pointers
	highlow += highlow_pitch;
	highhigh += highhigh_pitch;

	// Advance the row index
	row++;

	// Process the middle rows using the interior reconstruction filters
	for (; row < last_row; row++)
	{
		//assert(0);

		// Dequantize one row from each of the two highpass bands
	#if _DEQUANTIZE_IN_FSM
		highlow_line = highlow;
		highhigh_line = highhigh;
	#else
		DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
		DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
	#endif

		// Start at the first column
		column = 0;


#if (0 && DEBUG)
		if (logfile) {
			DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
			DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
		}
#endif

		// Process the rest of the row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			// Compute the vertical inverse for the left two bands //

			// Apply the even reconstruction filter to the lowpass band
			even += lowlow[column + 0 * lowlow_pitch];
			even -= lowlow[column + 2 * lowlow_pitch];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowlow[column + 1 * lowlow_pitch];

			// Add the highpass correction
			even += highlow_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowlow[column + 0 * lowlow_pitch];
			odd += lowlow[column + 2 * lowlow_pitch];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowlow[column + 1 * lowlow_pitch];

			// Subtract the highpass correction
			odd -= highlow_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[column] = SATURATE(odd);


			// Compute the vertical inverse for the right two bands //

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lowhigh_line[0][column];
			even -= lowhigh_line[2][column];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowhigh_line[1][column];

			// Add the highpass correction
			even += highhigh_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowhigh_line[0][column];
			odd += lowhigh_line[2][column];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowhigh_line[1][column];

			// Subtract the highpass correction
			odd -= highhigh_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[column] = SATURATE(odd);
		}

#if (0 && DEBUG)
		if (logfile) {
			DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
			DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
		}
#endif

		// Apply the inverse horizontal transform to the even and odd rows and descale the results
		InvertHorizontalStrip1x16s(lowpass, lowpass_pitch,
								   highpass, highpass_pitch,
								   output, (int)output_row_size, strip);

		// Advance to the next input rows and skip the next output row
		lowlow += lowlow_pitch;
		lowhigh += lowhigh_pitch;
		highlow += highlow_pitch;
		highhigh += highhigh_pitch;
		output += 2 * output_pitch;

		if (row < last_row - 1) {
			PIXEL *temp = lowhigh_line[0];
			lowhigh_line[0] = lowhigh_line[1];
			lowhigh_line[1] = lowhigh_line[2];
			lowhigh_line[2] = temp;

			// Undo quantization for the next row in the lowhigh band
		  #if _DEQUANTIZE_IN_FSM
			lowhigh_line[2] = lowhigh+2*lowhigh_pitch;
		  #else
			DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);
		  #endif
		}
	}


	// Should have exited the loop at the last row
	assert(row == last_row);

	// Undo quantization for the highlow and highhigh bands
#if _DEQUANTIZE_IN_FSM
	highlow_line = highlow;
	highhigh_line = highhigh;
#else
	DequantizeBandRow16s(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow16s(highhigh, width, highhigh_quantization, highhigh_line);
#endif

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh_line[2][column];
		even += 4 * lowhigh_line[1][column];
		even -= 1 * lowhigh_line[0][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh_line[2][column];
		odd -=  4 * lowhigh_line[1][column];
		odd +=  1 * lowhigh_line[0][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStrip1x16s(lowpass, lowpass_pitch,
							   highpass, highpass_pitch,
							   output, (int)output_row_size, strip);
}

#endif








// Apply the inverse transform on coefficients that were prescaled
void InvertSpatialPrescaledQuant8s_scalar(PIXEL8S *lowlow_band, int lowlow_pitch,
								   PIXEL8S *lowhigh_band, int lowhigh_pitch,
								   PIXEL8S *highlow_band, int highlow_pitch,
								   PIXEL8S *highhigh_band, int highhigh_pitch,
								   PIXEL *output_image, int output_pitch,
								   ROI roi, PIXEL *buffer, size_t buffer_size,
								   int quantization[])
{
	PIXEL *lowlow = (PIXEL *)lowlow_band;
	PIXEL8S *lowhigh = lowhigh_band;
	PIXEL8S *highlow = highlow_band;
	PIXEL8S *highhigh = highhigh_band;
	PIXEL *output = output_image;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int width = roi.width;
	int height = roi.height;
	int last_row = height - 1;
	int row, column;

	SCRATCH scratch_buffer = SCRATCH_INITIALIZER(buffer, buffer_size);
	SCRATCH *scratch = &scratch_buffer;
	PIXEL *lowhigh_line[3];
	PIXEL *highlow_line;
	PIXEL *highhigh_line;

	//int lowlow_quantization = quantization[LL_BAND];
	int highlow_quantization = quantization[HL_BAND];
	int lowhigh_quantization = quantization[LH_BAND];
	int highhigh_quantization = quantization[HH_BAND];

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = width;

	// Check that the buffer is large enough to hold four rows of vertical
	// intermediate results and five rows of dequantized highpass coefficients
	assert(buffer_size >= (9 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	even_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_lowpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	odd_highpass = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Compute the positions of the dequantized highpass rows
	lowhigh_line[0] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[1] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	lowhigh_line[2] = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highlow_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);
	highhigh_line = (PIXEL *)AllocScratchBuffer(scratch, buffer_row_size);

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL);
	lowhigh_pitch /= sizeof(PIXEL8S);
	highlow_pitch /= sizeof(PIXEL8S);
	highhigh_pitch /= sizeof(PIXEL8S);
	output_pitch /= sizeof(PIXEL);

	// Apply the vertical border filter to the first row
	row = 0;

	// Undo quantization to highpass bands
	DequantizeBandRow(lowhigh, width, lowhigh_quantization, lowhigh_line[0]);
	DequantizeBandRow(lowhigh+lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[1]);
	DequantizeBandRow(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);

	DequantizeBandRow(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow(highhigh, width, highhigh_quantization, highhigh_line);

	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowlow[column + 0 * lowlow_pitch];
		even -=  4 * lowlow[column + 1 * lowlow_pitch];
		even +=  1 * lowlow[column + 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowlow[column + 0 * lowlow_pitch];
		odd += 4 * lowlow[column + 1 * lowlow_pitch];
		odd -= 1 * lowlow[column + 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowhigh_line[0][column];
		even -=  4 * lowhigh_line[1][column];
		even +=  1 * lowhigh_line[2][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowhigh_line[0][column];
		odd += 4 * lowhigh_line[1][column];
		odd -= 1 * lowhigh_line[2][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

#if (0 && DEBUG)
	if (logfile) {
		DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
		DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
	}
#endif

#if (_LOWPASS_PRESCALE > 0)
	// Apply the inverse horizontal transform to the prescaled even and odd rows
	InvertHorizontalStripPrescaled16s(lowpass, lowpass_pitch,
									  highpass, highpass_pitch,
									  output, (int)output_row_size, strip);
#else
	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, output_row_size, strip);
#endif

	// Advance to the next pair of even and odd output rows
	output += 2 * output_pitch;

	// Do not advance the lowpass row pointers until after the fast loop
	//lowlow += lowlow_pitch;
	//lowhigh += lowhigh_pitch;

	// Always advance the highpass row pointers
	highlow += highlow_pitch;
	highhigh += highhigh_pitch;

	// Advance the row index
	row++;

	// Process the middle rows using the interior reconstruction filters
	for (; row < last_row; row++)
	{

		// Undo quantization to the highpass bands
		DequantizeBandRow(highlow, width, highlow_quantization, highlow_line);
		DequantizeBandRow(highhigh, width, highhigh_quantization, highhigh_line);

		// Start at the first column
		column = 0;


		// Process the rest of the row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			// Compute the vertical inverse for the left two bands //

			// Apply the even reconstruction filter to the lowpass band
			even += lowlow[column + 0 * lowlow_pitch];
			even -= lowlow[column + 2 * lowlow_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += lowlow[column + 1 * lowlow_pitch];

			// Add the highpass correction
			even += highlow_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowlow[column + 0 * lowlow_pitch];
			odd += lowlow[column + 2 * lowlow_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += lowlow[column + 1 * lowlow_pitch];

			// Subtract the highpass correction
			odd -= highlow_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[column] = SATURATE(odd);


			// Compute the vertical inverse for the right two bands //

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lowhigh_line[0][column];
			even -= lowhigh_line[2][column];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += lowhigh_line[1][column];

			// Add the highpass correction
			even += highhigh_line[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowhigh_line[0][column];
			odd += lowhigh_line[2][column];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += lowhigh_line[1][column];

			// Subtract the highpass correction
			odd -= highhigh_line[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[column] = SATURATE(odd);
		}

#if (0 && DEBUG)
	if (logfile) {
		DumpArray16s("Lowpass Strip", lowpass, strip.width, strip.height, lowpass_pitch, logfile);
		DumpArray16s("Highpass Strip", highpass, strip.width, strip.height, highpass_pitch, logfile);
	}
#endif

#if (_LOWPASS_PRESCALE > 0)
	// Apply the inverse horizontal transform to the prescaled even and odd rows
	InvertHorizontalStripPrescaled16s(lowpass, lowpass_pitch,
									  highpass, highpass_pitch,
									  output, (int)output_row_size, strip);
#else
	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, output_row_size, strip);
#endif

		// Advance to the next input rows and skip the next output row
		lowlow += lowlow_pitch;
		lowhigh += lowhigh_pitch;
		highlow += highlow_pitch;
		highhigh += highhigh_pitch;
		output += 2 * output_pitch;

		if (row < last_row - 1) {
			PIXEL *temp = lowhigh_line[0];
			lowhigh_line[0] = lowhigh_line[1];
			lowhigh_line[1] = lowhigh_line[2];
			lowhigh_line[2] = temp;

			// Undo quantization for the new row in the lowhigh band
			DequantizeBandRow(lowhigh+2*lowhigh_pitch, width, lowhigh_quantization, lowhigh_line[2]);
		}
	}

	//_mm_empty();	// Clear the mmx register state


	// Should have exited the loop at the last row
	assert(row == last_row);

	// Undo quantization for the highlow and highhigh bands
	DequantizeBandRow(highlow, width, highlow_quantization, highlow_line);
	DequantizeBandRow(highhigh, width, highhigh_quantization, highhigh_line);

	// Apply the vertical border filter to the last row
	for (column = 0; column < width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowlow[column + 0 * lowlow_pitch];
		even += 4 * lowlow[column - 1 * lowlow_pitch];
		even -= 1 * lowlow[column - 2 * lowlow_pitch];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highlow_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowlow[column + 0 * lowlow_pitch];
		odd -=  4 * lowlow[column - 1 * lowlow_pitch];
		odd +=  1 * lowlow[column - 2 * lowlow_pitch];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highlow_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowhigh_line[2][column];
		even += 4 * lowhigh_line[1][column];
		even -= 1 * lowhigh_line[0][column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highhigh_line[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowhigh_line[2][column];
		odd -=  4 * lowhigh_line[1][column];
		odd +=  1 * lowhigh_line[0][column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highhigh_line[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

#if (_LOWPASS_PRESCALE > 0)
	// Apply the inverse horizontal transform to the prescaled even and odd rows
	InvertHorizontalStripPrescaled16s(lowpass, lowpass_pitch,
									  highpass, highpass_pitch,
									  output, (int)output_row_size, strip);
#else
	// Apply the inverse horizontal transform to the even and odd rows and descale the results
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, output_row_size, strip);
#endif
}

void InvertSpatialPrescaledQuant8s(PIXEL8S *lowlow_band, int lowlow_pitch, PIXEL8S *lowhigh_band, int lowhigh_pitch, PIXEL8S *highlow_band, int highlow_pitch, PIXEL8S *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int quantization[])
{
	g_cfhd_simd.invert_spatial_prescaled_quant8s(lowlow_band, lowlow_pitch, lowhigh_band, lowhigh_pitch, highlow_band, highlow_pitch, highhigh_band, highhigh_pitch, output_image, output_pitch, roi, buffer, buffer_size, quantization);
}









// Apply the inverse spatial (horizontal and vertical) transform by
// performing the inverse horizontal transform as each row is output
// by the inverse vertical transform and produce a 16-but result.
void InvertSpatial8sTo16s_scalar(PIXEL8S *lowlow_band, int lowlow_pitch,
						  PIXEL8S *lowhigh_band, int lowhigh_pitch,
						  PIXEL8S *highlow_band, int highlow_pitch,
						  PIXEL8S *highhigh_band, int highhigh_pitch,
						  PIXEL16S *output_image, int output_pitch,
						  ROI roi, PIXEL *buffer, int quantization[],
						  PIXEL *line_buffer)
{
	PIXEL8S *lowlow = lowlow_band;
	PIXEL8S *lowhigh = lowhigh_band;
	PIXEL8S *highlow = highlow_band;
	PIXEL8S *highhigh = highhigh_band;
	PIXEL16S *output = output_image;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int last_row = roi.height - 1;
	int row, column;

	PIXEL *llline1;		// Dequantized lowlow band row 1
	PIXEL *llline2;		// Dequantized lowlow band row 2
	PIXEL *llline3;		// Dequantized lowlow band row 3
	PIXEL *lhline1;		// Dequantized lowhigh band row 1
	PIXEL *lhline2;		// Dequantized lowhigh band row 2
	PIXEL *lhline3;		// Dequantized lowhigh band row 3
	PIXEL *hlline;		// Dequantized highlow band row
	PIXEL *hhline;		// Dequantized highhigh band row
	PIXEL *temp;

	int lowlow_quantization = quantization[LL_BAND];
	int highlow_quantization = quantization[HL_BAND];
	int lowhigh_quantization = quantization[LH_BAND];
	int highhigh_quantization = quantization[HH_BAND];

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL8S);
	lowhigh_pitch /= sizeof(PIXEL8S);
	highlow_pitch /= sizeof(PIXEL8S);
	highhigh_pitch /= sizeof(PIXEL8S);
	output_pitch /= sizeof(PIXEL16S);

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = roi.width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = roi.width;

	// Check that the buffer is large enough to hold four rows of highpass coefficients
	//assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Compute the positions of the dequantized highpass rows
	llline1 = line_buffer;
	llline2 = llline1 + lowlow_pitch;
	llline3 = llline2 + lowlow_pitch;
	lhline1 = llline3 + lowlow_pitch;
	lhline2 = lhline1 + lowhigh_pitch;
	lhline3 = lhline2 + lowhigh_pitch;
	hlline = lhline3 + lowhigh_pitch;
	hhline = hlline + highlow_pitch;

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Apply the vertical border filter to the first row
	row = 0;

	// Undo quantization
	DequantizeBandRow(lowlow, roi.width, lowlow_quantization, llline1);
	DequantizeBandRow(lowlow+lowlow_pitch, roi.width, lowlow_quantization, llline2);
	DequantizeBandRow(lowlow+2*lowlow_pitch, roi.width, lowlow_quantization, llline3);

	DequantizeBandRow(lowhigh, roi.width, lowhigh_quantization, lhline1);
	DequantizeBandRow(lowhigh+lowhigh_pitch, roi.width, lowhigh_quantization, lhline2);
	DequantizeBandRow(lowhigh+2*lowhigh_pitch, roi.width, lowhigh_quantization, lhline3);

	DequantizeBandRow(highlow, roi.width, highlow_quantization, hlline);

	DequantizeBandRow(highhigh, roi.width, highhigh_quantization, hhline);

	for (column = 0; column < roi.width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * llline1[column];
		even -=  4 * llline2[column];
		even +=  1 * llline3[column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += hlline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * llline1[column];
		odd += 4 * llline2[column];
		odd -= 1 * llline3[column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= hlline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lhline1[column];
		even -=  4 * lhline2[column];
		even +=  1 * lhline3[column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += hhline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lhline1[column];
		odd += 4 * lhline2[column];
		odd -= 1 * lhline3[column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= hhline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, (int)output_row_size, strip);

	// Advance to the next pair of even and odd output rows
	output += 2 * output_pitch;

	// Do not advance the lowpass row pointers until after the fast loop
	//lowlow += lowlow_pitch;
	//lowhigh += lowhigh_pitch;

	// Always advance the highpass row pointers
	highlow += highlow_pitch;
	highhigh += highhigh_pitch;

	// Advance the row index
	row++;

	// Process the middle rows using the interior reconstruction filters
	for (; row < last_row; row++)
	{

		// Undo quantization to highpass bands
		DequantizeBandRow(highlow, roi.width, highlow_quantization, hlline);
		DequantizeBandRow(highhigh, roi.width, highhigh_quantization, hhline);

		// Start at the first column
		column = 0;


		// Process the rest of the row
		for (; column < roi.width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			// Compute the vertical inverse for the left two bands //

			// Apply the even reconstruction filter to the lowpass band
			even += llline1[column];
			even -= llline3[column];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += llline2[column];

			// Add the highpass correction
			even += hlline[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= llline1[column];
			odd += llline3[column];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += llline2[column];

			// Subtract the highpass correction
			odd -= hlline[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[column] = SATURATE(odd);


			// Compute the vertical inverse for the right two bands //

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lhline1[column];
			even -= lhline3[column];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += lhline2[column];

			// Add the highpass correction
			even += hhline[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lhline1[column];
			odd += lhline3[column];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += lhline2[column];

			// Subtract the highpass correction
			odd -= hhline[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[column] = SATURATE(odd);
		}

		// Apply the inverse horizontal transform to the even and odd rows
		InvertHorizontalStrip16s(lowpass, lowpass_pitch,
								 highpass, highpass_pitch,
								 output, (int)output_row_size, strip);

		// Advance to the next input rows and skip the next output row
		lowlow += lowlow_pitch;
		lowhigh += lowhigh_pitch;
		highlow += highlow_pitch;
		highhigh += highhigh_pitch;
		output += 2 * output_pitch;

		if (row < last_row - 1) {
			temp = llline1;
			llline1 = llline2;
			llline2 = llline3;
			llline3 = temp;

			// Undo quantization for the new row in lowlow band
			DequantizeBandRow(lowlow+2*lowlow_pitch, roi.width, lowlow_quantization, llline3);

			temp = lhline1;
			lhline1 = lhline2;
			lhline2 = lhline3;
			lhline3 = temp;

			// Undo quantization for the new row in lowhigh band
			DequantizeBandRow(lowhigh+2*lowhigh_pitch, roi.width, lowhigh_quantization, lhline3);
		}
	}

	//_mm_empty();	// Clear the mmx register state


	// Should have exited the loop at the last row
	assert(row == last_row);

	// Undo quantization for the highlow and highhigh bands
	DequantizeBandRow(highlow, roi.width, highlow_quantization, hlline);
	DequantizeBandRow(highhigh, roi.width, highhigh_quantization, hhline);

	// Apply the vertical border filter to the last row
	for (column = 0; column < roi.width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * llline3[column];
		even += 4 * llline2[column];
		even -= 1 * llline1[column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += hlline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * llline3[column];
		odd -=  4 * llline2[column];
		odd +=  1 * llline1[column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= hlline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lhline3[column];
		even += 4 * lhline2[column];
		even -= 1 * lhline1[column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += hhline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lhline3[column];
		odd -=  4 * lhline2[column];
		odd +=  1 * lhline1[column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= hhline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, (int)output_row_size, strip);
}

void InvertSpatial8sTo16s(PIXEL8S *lowlow_band, int lowlow_pitch, PIXEL8S *lowhigh_band, int lowhigh_pitch, PIXEL8S *highlow_band, int highlow_pitch, PIXEL8S *highhigh_band, int highhigh_pitch, PIXEL16S *output_image, int output_pitch, ROI roi, PIXEL *buffer, int quantization[], PIXEL *line_buffer)
{
	g_cfhd_simd.invert_spatial8s_to16s(lowlow_band, lowlow_pitch, lowhigh_band, lowhigh_pitch, highlow_band, highlow_pitch, highhigh_band, highhigh_pitch, output_image, output_pitch, roi, buffer, quantization, line_buffer);
}









  void InvertSpatial16sTo16s(PIXEL16S *lowlow_band, int lowlow_pitch,
						  PIXEL16S *lowhigh_band, int lowhigh_pitch,
						  PIXEL16S *highlow_band, int highlow_pitch,
						  PIXEL16S *highhigh_band, int highhigh_pitch,
						  PIXEL16S *output_image, int output_pitch,
						  ROI roi, PIXEL *buffer, int quantization[],
						  PIXEL *line_buffer)
  {
	PIXEL16S *lowlow = lowlow_band;
	PIXEL16S *lowhigh = lowhigh_band;
	PIXEL16S *highlow = highlow_band;
	PIXEL16S *highhigh = highhigh_band;
	PIXEL16S *output = output_image;
	PIXEL *even_lowpass;
	PIXEL *even_highpass;
	PIXEL *odd_lowpass;
	PIXEL *odd_highpass;
	PIXEL *lowpass;					// Strip of horizontal coefficients
	PIXEL *highpass;
	int lowpass_pitch;				// Distance between strip rows in bytes
	int highpass_pitch;
	ROI strip;						// Dimensions of the processing strip
	size_t buffer_row_size;
	size_t output_row_size = output_pitch;
	int buffer_half_pitch;
	int buffer_width;
	int buffer_pitch;
	int last_row = roi.height - 1;
	int row, column;

	PIXEL *llline1;		// Dequantized lowlow band row 1
	PIXEL *llline2;		// Dequantized lowlow band row 2
	PIXEL *llline3;		// Dequantized lowlow band row 3
	PIXEL *lhline1;		// Dequantized lowhigh band row 1
	PIXEL *lhline2;		// Dequantized lowhigh band row 2
	PIXEL *lhline3;		// Dequantized lowhigh band row 3
	PIXEL *hlline;		// Dequantized highlow band row
	PIXEL *hhline;		// Dequantized highhigh band row
	PIXEL *temp;

	//int lowlow_quantization = quantization[LL_BAND];
	//int highlow_quantization = quantization[HL_BAND];
	//int lowhigh_quantization = quantization[LH_BAND];
	//int highhigh_quantization = quantization[HH_BAND];

	// Convert pitch from bytes to pixels
	lowlow_pitch /= sizeof(PIXEL16S);
	lowhigh_pitch /= sizeof(PIXEL16S);
	highlow_pitch /= sizeof(PIXEL16S);
	highhigh_pitch /= sizeof(PIXEL16S);
	output_pitch /= sizeof(PIXEL16S);

	// Compute positions within the temporary buffer for each row of horizontal lowpass
	// and highpass intermediate coefficients computed by the vertical inverse transform
	buffer_row_size = roi.width * sizeof(PIXEL);
	buffer_row_size = ALIGN16(buffer_row_size);
	buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
	buffer_pitch = 2 * buffer_half_pitch;
	buffer_width = roi.width;

	// Check that the buffer is large enough to hold four rows of highpass coefficients
	//assert(buffer_size >= (4 * buffer_row_size));

	// Set the dimensions of the processing strip
	strip.width = buffer_width;
	strip.height = 2;

	// Compute the positions of the even and odd rows of coefficients
	even_lowpass = &buffer[0];
	even_highpass = &buffer[buffer_half_pitch];
	odd_lowpass = &buffer[2 * buffer_half_pitch];
	odd_highpass = &buffer[3 * buffer_half_pitch];

	// Compute the positions of the dequantized highpass rows
	llline1 = line_buffer;
	llline2 = llline1 + lowlow_pitch;
	llline3 = llline2 + lowlow_pitch;
	lhline1 = llline3 + lowlow_pitch;
	lhline2 = lhline1 + lowhigh_pitch;
	lhline3 = lhline2 + lowhigh_pitch;
	hlline = lhline3 + lowhigh_pitch;
	hhline = hlline + highlow_pitch;

	// Pointers into the strip of horizontal coefficients
	lowpass = even_lowpass;
	highpass = even_highpass;
	lowpass_pitch = (int)(2 * buffer_row_size);
	highpass_pitch = (int)(2 * buffer_row_size);

	// Apply the vertical border filter to the first row
	row = 0;

	// Undo quantization
#if _DEQUANTIZE_IN_FSM
	llline1 = lowlow;
	llline2 = lowlow+lowlow_pitch;
	llline3 = lowlow+2*lowlow_pitch;

	lhline1 = lowhigh;
	lhline2 = lowhigh+lowhigh_pitch;
	lhline3 = lowhigh+2*lowhigh_pitch;

	hlline = highlow;
	hhline = highhigh;
#else
	DequantizeBandRow16s(lowlow, roi.width, lowlow_quantization, llline1);
	DequantizeBandRow16s(lowlow+lowlow_pitch, roi.width, lowlow_quantization, llline2);
	DequantizeBandRow16s(lowlow+2*lowlow_pitch, roi.width, lowlow_quantization, llline3);

	DequantizeBandRow16s(lowhigh, roi.width, lowhigh_quantization, lhline1);
	DequantizeBandRow16s(lowhigh+lowhigh_pitch, roi.width, lowhigh_quantization, lhline2);
	DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, roi.width, lowhigh_quantization, lhline3);

	DequantizeBandRow16s(highlow, roi.width, highlow_quantization, hlline);
	DequantizeBandRow16s(highhigh, roi.width, highhigh_quantization, hhline);
#endif

	for (column = 0; column < roi.width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * llline1[column];
		even -=  4 * llline2[column];
		even +=  1 * llline3[column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += hlline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * llline1[column];
		odd += 4 * llline2[column];
		odd -= 1 * llline3[column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= hlline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lhline1[column];
		even -=  4 * lhline2[column];
		even +=  1 * lhline3[column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += hhline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lhline1[column];
		odd += 4 * lhline2[column];
		odd -= 1 * lhline3[column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= hhline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, (int)output_row_size, strip);

	// Advance to the next pair of even and odd output rows
	output += 2 * output_pitch;

	// Do not advance the lowpass row pointers until after the fast loop
	//lowlow += lowlow_pitch;
	//lowhigh += lowhigh_pitch;

	// Always advance the highpass row pointers
	highlow += highlow_pitch;
	highhigh += highhigh_pitch;

	// Advance the row index
	row++;

	// Process the middle rows using the interior reconstruction filters
	for (; row < last_row; row++)
	{

		// Undo quantization to highpass bands
	#if _DEQUANTIZE_IN_FSM
		hlline = highlow;
		hhline = highhigh;
	#else
		DequantizeBandRow16s(highlow, roi.width, highlow_quantization, hlline);
		DequantizeBandRow16s(highhigh, roi.width, highhigh_quantization, hhline);
	#endif

		// Start at the first column
		column = 0;


		// Process the rest of the row
		for (; column < roi.width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			// Compute the vertical inverse for the left two bands //

			// Apply the even reconstruction filter to the lowpass band
			even += llline1[column];
			even -= llline3[column];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += llline2[column];

			// Add the highpass correction
			even += hlline[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= llline1[column];
			odd += llline3[column];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += llline2[column];

			// Subtract the highpass correction
			odd -= hlline[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[column] = SATURATE(odd);


			// Compute the vertical inverse for the right two bands //

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lhline1[column];
			even -= lhline3[column];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += lhline2[column];

			// Add the highpass correction
			even += hhline[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lhline1[column];
			odd += lhline3[column];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += lhline2[column];

			// Subtract the highpass correction
			odd -= hhline[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[column] = SATURATE(odd);
		}

		// Apply the inverse horizontal transform to the even and odd rows
		InvertHorizontalStrip16s(lowpass, lowpass_pitch,
								 highpass, highpass_pitch,
								 output, (int)output_row_size, strip);

		// Advance to the next input rows and skip the next output row
		lowlow += lowlow_pitch;
		lowhigh += lowhigh_pitch;
		highlow += highlow_pitch;
		highhigh += highhigh_pitch;
		output += 2 * output_pitch;

		if (row < last_row - 1) {
			temp = llline1;
			llline1 = llline2;
			llline2 = llline3;
			llline3 = temp;

			// Undo quantization for the new row in lowlow band
		#if _DEQUANTIZE_IN_FSM
			llline3 = lowlow+2*lowlow_pitch;
		#else
			DequantizeBandRow16s(lowlow+2*lowlow_pitch, roi.width, lowlow_quantization, llline3);
		#endif

			temp = lhline1;
			lhline1 = lhline2;
			lhline2 = lhline3;
			lhline3 = temp;

			// Undo quantization for the new row in lowhigh band
		#if _DEQUANTIZE_IN_FSM
			lhline3 = lowhigh+2*lowhigh_pitch;
		#else
			DequantizeBandRow16s(lowhigh+2*lowhigh_pitch, roi.width, lowhigh_quantization, lhline3);
		#endif
		}
	}

	//_mm_empty();	// Clear the mmx register state


	// Should have exited the loop at the last row
	assert(row == last_row);

	// Undo quantization for the highlow and highhigh bands
#if _DEQUANTIZE_IN_FSM
	hlline = highlow;
	hhline = highhigh;
#else
	DequantizeBandRow16s(highlow, roi.width, highlow_quantization, hlline);
	DequantizeBandRow16s(highhigh, roi.width, highhigh_quantization, hhline);
#endif

	// Apply the vertical border filter to the last row
	for (column = 0; column < roi.width; column++)
	{
		int32_t even = 0;		// Result of convolution with even filter
		int32_t odd = 0;		// Result of convolution with odd filter


		// Compute the vertical inverse for the left two bands //

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * llline3[column];
		even += 4 * llline2[column];
		even -= 1 * llline1[column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += hlline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_lowpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * llline3[column];
		odd -=  4 * llline2[column];
		odd +=  1 * llline1[column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= hlline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_lowpass[column] = SATURATE(odd);


		// Compute the vertical inverse for the right two bands //

		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lhline3[column];
		even += 4 * lhline2[column];
		even -= 1 * lhline1[column];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += hhline[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even row
		even_highpass[column] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lhline3[column];
		odd -=  4 * lhline2[column];
		odd +=  1 * lhline1[column];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= hhline[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd row
		odd_highpass[column] = SATURATE(odd);
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStrip16s(lowpass, lowpass_pitch,
							 highpass, highpass_pitch,
							 output, (int)output_row_size, strip);
  }

#if 1

// Slow version of InvertHorizontalStrip8s (the MMX instructions are not used)

// Apply the inverse horizontal transform to reconstruct a strip of rows
void InvertHorizontalStrip8s(PIXEL8S *lowpass_band,	// Horizontal lowpass coefficients
						 	 int lowpass_pitch,		// Distance between rows in bytes
							 PIXEL8S *highpass_band,// Horizontal highpass coefficients
							 int highpass_pitch,	// Distance between rows in bytes
							 PIXEL8S *output_image,	// Row of reconstructed results
							 int output_pitch,		// Distance between rows in bytes
							 ROI roi)			// Height and width of the strip
{
	int row, column;
	PIXEL8S *lowpass = lowpass_band;
	PIXEL8S *highpass = highpass_band;
	PIXEL8S *output = output_image;

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL8S);
	highpass_pitch /= sizeof(PIXEL8S);
	output_pitch /= sizeof(PIXEL8S);

	for (row = 0; row < roi.height; row++)
	{
		PIXEL8S *outptr = output;
		const int column_step = 1;
		int last_column = roi.width - column_step;
		int32_t even;
		int32_t odd;

		column = 0;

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
		*(outptr++) = SATURATE_8S(even);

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
		*(outptr++) = SATURATE_8S(odd);

		column++;

		for (; column < last_column; column += column_step)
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
			*(outptr++) = SATURATE_8S(even);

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
			*(outptr++) = SATURATE_8S(odd);
		}

		// Should have exited the loop with the column equal to the last column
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
		*(outptr++) = SATURATE_8S(even);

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
		*(outptr++) = SATURATE_8S(odd);

		// Advance to the next row
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}
#endif






// Apply the inverse spatial filter to the top row and pack the results into 8-bit YUV
void
InvertSpatialTopRow16sToPackedYUV8u(PIXEL *lowlow_band[], int lowlow_band_pitch[],
									PIXEL *lowhigh_band[], int lowhigh_band_pitch[],
									PIXEL *highlow_band[], int highlow_band_pitch[],
									PIXEL *highhigh_band[], int highhigh_band_pitch[],
									uint8_t *output, int output_pitch, int output_width,
									int format, int row, int luma_band_width,
									PIXEL *buffer, size_t buffer_size, int precision)
{
	int num_channels = CODEC_NUM_CHANNELS;

	PIXEL *even_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *even_highpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_highpass[CODEC_MAX_CHANNELS];

	// Distance between strip rows in bytes
	int lowpass_pitch[CODEC_MAX_CHANNELS];
	int highpass_pitch[CODEC_MAX_CHANNELS];

	size_t output_row_size = output_pitch;

	// Set the dimensions of the processing strip
	ROI strip = {luma_band_width, 2};

	int channel;

	// Compute pointers into the buffers for temporary results
	for (channel = 0; channel < num_channels; channel++)
	{
		size_t buffer_row_size;
		int buffer_half_pitch;
		//int buffer_width;
		int buffer_pitch;

		int width = luma_band_width;

		// Compute positions within the temporary buffer for each row of horizontal lowpass
		// and highpass intermediate coefficients computed by the vertical inverse transform
		buffer_row_size = width * sizeof(PIXEL);
		buffer_row_size = ALIGN16(buffer_row_size);
		buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
		buffer_pitch = 2 * buffer_half_pitch;
		//buffer_width = width;

		// Check that the buffer is large enough to hold four rows of coefficients
		assert(buffer_size >= (4 * buffer_row_size));

		// Compute the positions of the even and odd rows of coefficients
		even_lowpass[channel] = &buffer[0];
		even_highpass[channel] = &buffer[buffer_half_pitch];
		odd_lowpass[channel] = &buffer[2 * buffer_half_pitch];
		odd_highpass[channel] = &buffer[3 * buffer_half_pitch];

		// Pointers into the strip of horizontal coefficients
		lowpass_pitch[channel] = (int)(2 * buffer_row_size);
		highpass_pitch[channel] = (int)(2 * buffer_row_size);

		buffer = &buffer[4 * buffer_half_pitch];
		buffer_size -= 4 * buffer_row_size;
	}

	// This routine should be called for the first row
	assert(row == 0);

	for (channel = 0; channel < num_channels; channel++)
	{
		PIXEL *lowlow = lowlow_band[channel];
		PIXEL *lowhigh = lowhigh_band[channel];
		PIXEL *highlow = highlow_band[channel];
		PIXEL *highhigh = highhigh_band[channel];

		// Convert pitch from bytes to pixels
		int lowlow_pitch = lowlow_band_pitch[channel] / sizeof(PIXEL);
		int lowhigh_pitch = lowhigh_band_pitch[channel] / sizeof(PIXEL);
		//int highlow_pitch = highlow_band_pitch[channel] / sizeof(PIXEL);
		//int highhigh_pitch = highhigh_band_pitch[channel] / sizeof(PIXEL);

		int width = luma_band_width;

		// Start at the first column
		int column = 0;

		// Apply the vertical border filter to the first row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			/***** Compute the vertical inverse for the left two bands *****/

			// Apply the even reconstruction filter to the lowpass band
			even += 11 * lowlow[column + 0 * lowlow_pitch];
			even -=  4 * lowlow[column + 1 * lowlow_pitch];
			even +=  1 * lowlow[column + 2 * lowlow_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highlow[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 5 * lowlow[column + 0 * lowlow_pitch];
			odd += 4 * lowlow[column + 1 * lowlow_pitch];
			odd -= 1 * lowlow[column + 2 * lowlow_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highlow[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[channel][column] = SATURATE(odd);


			/***** Compute the vertical inverse for the right two bands *****/

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += 11 * lowhigh[column + 0 * lowhigh_pitch];
			even -=  4 * lowhigh[column + 1 * lowhigh_pitch];
			even +=  1 * lowhigh[column + 2 * lowhigh_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highhigh[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 5 * lowhigh[column + 0 * lowhigh_pitch];
			odd += 4 * lowhigh[column + 1 * lowhigh_pitch];
			odd -= 1 * lowhigh[column + 2 * lowhigh_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highhigh[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[channel][column] = SATURATE(odd);
		}
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStripRGB16sToPackedYUV8u(even_lowpass, lowpass_pitch,
											 even_highpass, highpass_pitch,
											 output, (int)output_row_size, strip,
											 precision);
}



// Apply the inverse spatial filter to the bottom row and pack the results into 8-bit YUV
void
InvertSpatialBottomRow16sToPackedYUV8u(PIXEL *lowlow_band[], int lowlow_band_pitch[],
									   PIXEL *lowhigh_band[], int lowhigh_band_pitch[],
									   PIXEL *highlow_band[], int highlow_band_pitch[],
									   PIXEL *highhigh_band[], int highhigh_band_pitch[],
									   uint8_t *output, int output_pitch, int output_width,
									   int format, int row, int luma_band_width,
									   PIXEL *buffer, size_t buffer_size, int precision)
{
	int num_channels = CODEC_NUM_CHANNELS;

	PIXEL *even_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *even_highpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_highpass[CODEC_MAX_CHANNELS];

	// Distance between strip rows in bytes
	int lowpass_pitch[CODEC_MAX_CHANNELS];
	int highpass_pitch[CODEC_MAX_CHANNELS];

	size_t output_row_size = output_pitch;

	// Set the dimensions of the processing strip
	ROI strip = {luma_band_width, 2};

	int channel;

	// Compute pointers into the buffers for temporary results
	for (channel = 0; channel < num_channels; channel++)
	{
		size_t buffer_row_size;
		int buffer_half_pitch;
		//int buffer_width;
		int buffer_pitch;

		int width = luma_band_width;

		// Compute positions within the temporary buffer for each row of horizontal lowpass
		// and highpass intermediate coefficients computed by the vertical inverse transform
		buffer_row_size = width * sizeof(PIXEL);
		buffer_row_size = ALIGN16(buffer_row_size);
		buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
		buffer_pitch = 2 * buffer_half_pitch;
		//buffer_width = width;

		// Check that the buffer is large enough to hold four rows of coefficients
		assert(buffer_size >= (4 * buffer_row_size));

		// Compute the positions of the even and odd rows of coefficients
		even_lowpass[channel] = &buffer[0];
		even_highpass[channel] = &buffer[buffer_half_pitch];
		odd_lowpass[channel] = &buffer[2 * buffer_half_pitch];
		odd_highpass[channel] = &buffer[3 * buffer_half_pitch];

		// Pointers into the strip of horizontal coefficients
		lowpass_pitch[channel] = (int)(2 * buffer_row_size);
		highpass_pitch[channel] = (int)(2 * buffer_row_size);

		buffer = &buffer[4 * buffer_half_pitch];
		buffer_size -= 4 * buffer_row_size;
	}

	for (channel = 0; channel < num_channels; channel++)
	{
		PIXEL *lowlow = lowlow_band[channel];
		PIXEL *lowhigh = lowhigh_band[channel];
		PIXEL *highlow = highlow_band[channel];
		PIXEL *highhigh = highhigh_band[channel];

		// Convert pitch from bytes to pixels
		int lowlow_pitch = lowlow_band_pitch[channel] / sizeof(PIXEL);
		int lowhigh_pitch = lowhigh_band_pitch[channel] / sizeof(PIXEL);
		int highlow_pitch = highlow_band_pitch[channel] / sizeof(PIXEL);
		int highhigh_pitch = highhigh_band_pitch[channel] / sizeof(PIXEL);

		int width = luma_band_width;

		// Start at the first column
		int column = 0;

		// Compute the address of the first row for processing in each wavelet band
		lowlow += row * lowlow_pitch;
		lowhigh += row * lowhigh_pitch;
		highlow += row * highlow_pitch;
		highhigh += row * highhigh_pitch;

		// Apply the vertical border filter to the last row
		for (column = 0; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			// Compute the vertical inverse for the left two bands //

			// Apply the even reconstruction filter to the lowpass band
			even += 5 * lowlow[column + 0 * lowlow_pitch];
			even += 4 * lowlow[column - 1 * lowlow_pitch];
			even -= 1 * lowlow[column - 2 * lowlow_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highlow[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 11 * lowlow[column + 0 * lowlow_pitch];
			odd -=  4 * lowlow[column - 1 * lowlow_pitch];
			odd +=  1 * lowlow[column - 2 * lowlow_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highlow[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[channel][column] = SATURATE(odd);


			// Compute the vertical inverse for the right two bands //

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += 5 * lowhigh[column + 0 * lowhigh_pitch];
			even += 4 * lowhigh[column - 1 * lowhigh_pitch];
			even -= 1 * lowhigh[column - 2 * lowhigh_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highhigh[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 11 * lowhigh[column + 0 * lowhigh_pitch];
			odd -=  4 * lowhigh[column - 1 * lowhigh_pitch];
			odd +=  1 * lowhigh[column - 2 * lowhigh_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highhigh[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[channel][column] = SATURATE(odd);
		}
	}

	// Apply the inverse horizontal transform to the even and odd rows
	InvertHorizontalStripRGB16sToPackedYUV8u(even_lowpass, lowpass_pitch,
											 even_highpass, highpass_pitch,
											 output, (int)output_row_size, strip,
											 precision);
}

// Adapted from InvertHorizontalStrip16sRGB2YUV
void InvertHorizontalStripRGB16sToPackedYUV8u_scalar(PIXEL *lowpass_band[],	// Horizontal lowpass coefficients
										 int lowpass_pitch[],		// Distance between rows in bytes
										 PIXEL *highpass_band[],	// Horizontal highpass coefficients
										 int highpass_pitch[],	// Distance between rows in bytes
										 uint8_t *output_image,		// Row of reconstructed results
										 int output_pitch,		// Distance between rows in bytes
										 ROI roi,					// Height and width of the strip
										 int precision)			// Precision of the original video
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
	float scale;

	float fy_rmult,fy_gmult,fy_bmult,fy_offset;
	float fu_rmult,fu_gmult,fu_bmult,fu_offset;
	float fv_rmult,fv_gmult,fv_bmult,fv_offset;

	int color_space = COLOR_SPACE_BT_709; // This code is not active, should be  decoder->frame.colorspace;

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
        {0.299f,0.587f,0.114f, 0},
        {-0.172f,-0.339f,0.511f,128.0f/255.0f},
        {0.511f,-0.428f,-0.083f,128.0f/255.0f}
	};
	const float rgb2yuvVS709[3][4] =
	{
        {0.213f,0.715f,0.072f, 0},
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

	//_mm_empty();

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
			ye = ((int)((fy_rmult * (float)re + fy_gmult * (float)ge + fy_bmult * (float)be)) >> (descale_shift + 6)) + 16;
			yo = ((int)((fy_rmult * (float)ro + fy_gmult * (float)go + fy_bmult * (float)bo)) >> (descale_shift + 6)) + 16;
			u  = ((int)((fu_rmult * (float)(re+ro) + fu_gmult * (float)(ge+go) + fu_bmult * (float)(be+bo))) >> (1 + descale_shift + 6)) + 128;
			v  = ((int)((fv_rmult * (float)(re+ro) + fv_gmult * (float)(ge+go) + fv_bmult * (float)(be+bo))) >> (1 + descale_shift + 6)) + 128;

			// Output the luma and chroma values in the correct order
			*(colptr++) = SATURATE_8U(ye);
			*(colptr++) = SATURATE_8U(u);
			*(colptr++) = SATURATE_8U(yo);
			*(colptr++) = SATURATE_8U(v);
		}

		// Should have exited the loop at the column for right border processing
	//	assert(column == last_column);
/*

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
*/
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

	//_mm_empty();	// Clear the mmx register state
}

void InvertHorizontalStripRGB16sToPackedYUV8u(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision)
{
	g_cfhd_simd.invert_horizontal_strip_rgb16s_to_packed_yuv8u(lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, precision);
}

void
InvertHorizontalStripYUV16sToPackedRGB32(HorizontalFilterParams)			// Target pixel format
{
	//int num_channels = CODEC_NUM_CHANNELS;
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *y_lowpass_ptr = lowpass_band[0];
	PIXEL *u_lowpass_ptr = lowpass_band[2];
	PIXEL *v_lowpass_ptr = lowpass_band[1];

	PIXEL *y_highpass_ptr = highpass_band[0];
	PIXEL *u_highpass_ptr = highpass_band[2];
	PIXEL *v_highpass_ptr = highpass_band[1];

	int y_lowpass_pitch = lowpass_pitch[0];
	int u_lowpass_pitch = lowpass_pitch[2];
	int v_lowpass_pitch = lowpass_pitch[1];

	int y_highpass_pitch = highpass_pitch[0];
	int u_highpass_pitch = highpass_pitch[2];
	int v_highpass_pitch = highpass_pitch[1];

	uint8_t *output_row_ptr = output_image;

	// Process eight luma values per loop iteration
	const int column_step = 16;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width - 2;
	int post_column = width - (width % column_step);

	// Need enough luma and chroma values for border processing up to the last column
	const int post_border = 2;

	// Color conversion from YUV to RGB is done using the 709 color space
	int color_space = decoder->frame.colorspace;

	// Coefficients for color conversion (YUV to RGB)
	COLOR_CONVERSION conversion_data;
	COLOR_CONVERSION *conversion = &conversion_data;

	//TODO: Modify this routine to take the color conversion coefficients as an argument


	// Should the value for alpha be passed in the color conversion coefficients?
	const int alpha = 255;

	int ymult;
	int r_vmult;
	int g_umult;
	int g_vmult;
	int b_umult;
	int y_offset;
	int shift;

	int row;

	// The even and odd luma and chroma values yield two sets of RGBA values
	int r1, g1, b1;
	int r2, g2, b2;


	// Compute the shift that reduces the precision of the reconstructed values to 8 bits
	int descale_shift = (precision - 8);

	//TODO: Eliminate descaling in the inverse filter and performing descaling during color conversion

	int luma_offset;
	int chroma_offset;

	//TODO: Move the code for computing the coefficients outside of this routine
	ComputeColorCoefficientsYUVToRGB(&conversion_data, color_space);

	//TODO: Need to scale the precision of the color conversion coefficients to 8-bits if larger
	ymult = conversion->array[0][0];
	r_vmult = conversion->array[0][2];
	g_umult = conversion->array[1][1];
	g_vmult = conversion->array[1][2];
	b_umult = conversion->array[2][1];
	y_offset = conversion->array[0][3];

	// Store the scale of the coefficients
	shift = conversion->shift;

	// Adjust the luma offset for the scale of the coefficients
	//luma_offset = conversion->luma_offset << descale_shift;
	//chroma_offset = (128 << descale_shift);

	// Apply the luma and chroma offsets after descaling
	luma_offset = conversion->luma_offset;
	chroma_offset = 128;

	// Convert the lowpass and highpass pitch to units of pixels
	y_lowpass_pitch /= sizeof(PIXEL);
	u_lowpass_pitch /= sizeof(PIXEL);
	v_lowpass_pitch /= sizeof(PIXEL);

	y_highpass_pitch /= sizeof(PIXEL);
	u_highpass_pitch /= sizeof(PIXEL);
	v_highpass_pitch /= sizeof(PIXEL);

	// Convert the output pitch to units of pixels
	output_pitch /= sizeof(uint8_t);

	// Adjust the end of the fast loop if necessary for border processing
	// DAN08112004 - ignore end row calc -- use SSE to edge.
	while (post_column > (last_column - post_border)) {
		post_column -= column_step;
	}

	// Check that there is enough margin to accommodate border processing
	assert(post_column <= (last_column - post_border));

	//*****DEBUG*****
	//post_column -= 16 * column_step;


	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		uint8_t *outptr = (uint8_t *)&output_row_ptr[0];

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

#if 0
		if (descale_shift)
		{
			//TODO: Change this code to set all values at once rather than using insert
			int mask = (1 << descale_shift) - 1;

			rounding1_epi16 = _mm_insert_epi16(rounding1_epi16, rand() & mask, 0);
			rounding1_epi16 = _mm_insert_epi16(rounding1_epi16, rand() & mask, 1);
			rounding1_epi16 = _mm_insert_epi16(rounding1_epi16, rand() & mask, 2);
			rounding1_epi16 = _mm_insert_epi16(rounding1_epi16, rand() & mask, 3);
			rounding1_epi16 = _mm_insert_epi16(rounding1_epi16, rand() & mask, 4);
			rounding1_epi16 = _mm_insert_epi16(rounding1_epi16, rand() & mask, 5);
			rounding1_epi16 = _mm_insert_epi16(rounding1_epi16, rand() & mask, 6);
			rounding1_epi16 = _mm_insert_epi16(rounding1_epi16, rand() & mask, 7);

			rounding2_epi16 = _mm_insert_epi16(rounding2_epi16, rand() & mask, 0);
			rounding2_epi16 = _mm_insert_epi16(rounding2_epi16, rand() & mask, 1);
			rounding2_epi16 = _mm_insert_epi16(rounding2_epi16, rand() & mask, 2);
			rounding2_epi16 = _mm_insert_epi16(rounding2_epi16, rand() & mask, 3);
			rounding2_epi16 = _mm_insert_epi16(rounding2_epi16, rand() & mask, 4);
			rounding2_epi16 = _mm_insert_epi16(rounding2_epi16, rand() & mask, 5);
			rounding2_epi16 = _mm_insert_epi16(rounding2_epi16, rand() & mask, 6);
			rounding2_epi16 = _mm_insert_epi16(rounding2_epi16, rand() & mask, 7);
		}
#endif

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

		// Have already computed the next luma and chroma output values

		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column++)
		{
			int y1_even_value;
			int y2_even_value;

			int y1_odd_value;
			int y2_odd_value;

			int u1_even_value;
			int v1_even_value;

			int u1_odd_value;
			int v1_odd_value;

			// Chroma is 4:2:2 subsampled relative to the overall image
			int chroma_column = column / 2;


			/***** First pair of even and odd luma values *****/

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


			/***** Even and odd pair of u chroma output values *****/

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
			u1_even_value = even;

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
			u1_odd_value = odd;


			/***** Even and odd pair of v chroma output values *****/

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
			v1_even_value = even;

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
			v1_odd_value = odd;

#if (0 && DEBUG)
			u1_even_value = 128;
			v1_even_value = 128;

			u1_odd_value = 128;
			v1_odd_value = 128;
#endif

			/***** Convert the first set of YUV values to RGBA *****/

			// Remove the luma and chroma offsets from the even and odd values
			y1_even_value -= luma_offset;
			u1_even_value -= chroma_offset;
			v1_even_value -= chroma_offset;

			y1_odd_value -= luma_offset;
			u1_odd_value -= chroma_offset;
			v1_odd_value -= chroma_offset;

			// Convert the even luma and chroma values to RGBA
			y1_even_value = (y1_even_value * ymult) >> 7;

			r1 = (y1_even_value                                   + r_vmult * v1_even_value +  64) >> 7;
			g1 = (y1_even_value * 2 -     g_umult * u1_even_value - g_vmult * v1_even_value + 128) >> 8;
			b1 = (y1_even_value     + 2 * b_umult * u1_even_value                           +  64) >> 7;

			// Output the first RGBA tuple
            *(outptr++) = SATURATE_8U(b1);
			*(outptr++) = SATURATE_8U(g1);
			*(outptr++) = SATURATE_8U(r1);
			*(outptr++) = alpha;

			// Convert the odd luma and chroma values to RGBA
			y1_odd_value = (y1_odd_value * ymult) >> 7;

			r2 = (y1_odd_value                                   + r_vmult * v1_even_value +  64) >> 7;
			g2 = (y1_odd_value * 2 -     g_umult * u1_even_value - g_vmult * v1_even_value + 128) >> 8;
			b2 = (y1_odd_value     + 2 * b_umult * u1_even_value                           +  64) >> 7;

			// Output the first RGBA tuple
            *(outptr++) = SATURATE_8U(b2);
			*(outptr++) = SATURATE_8U(g2);
			*(outptr++) = SATURATE_8U(r2);
			*(outptr++) = alpha;

			column++;

			/***** Second pair of even and odd luma values *****/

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
			y2_even_value = even;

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
			y2_odd_value = odd;


			/***** Convert the second set of YUV values to RGBA *****/

			// Remove the luma offsets from the even and odd values
			y2_even_value -= luma_offset;
			y2_odd_value -= luma_offset;

			// Convert the even luma and chroma values to RGBA
			y2_even_value = (y2_even_value * ymult) >> 7;

			r1 = (y2_even_value                                   + r_vmult * v1_odd_value +  64) >> 7;
			g1 = (y2_even_value * 2 -     g_umult * u1_odd_value  - g_vmult * v1_odd_value + 128) >> 8;
			b1 = (y2_even_value     + 2 * b_umult * u1_odd_value                           +  64) >> 7;

			// Output the first RGBA tuple
            *(outptr++) = SATURATE_8U(b1);
			*(outptr++) = SATURATE_8U(g1);
			*(outptr++) = SATURATE_8U(r1);
			*(outptr++) = alpha;

			// Convert the odd luma and chroma values to RGBA
			y2_odd_value = (y2_odd_value * ymult) >> 7;

			r2 = (y2_odd_value                                  + r_vmult * v1_odd_value +  64) >> 7;
			g2 = (y2_odd_value * 2 -     g_umult * u1_odd_value - g_vmult * v1_odd_value + 128) >> 8;
			b2 = (y2_odd_value     + 2 * b_umult * u1_odd_value                          +  64) >> 7;

			// Output the first RGBA tuple
            *(outptr++) = SATURATE_8U(b2);
			*(outptr++) = SATURATE_8U(g2);
			*(outptr++) = SATURATE_8U(r2);
			*(outptr++) = alpha;


		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		{
			int last_y[4];
			int last_u[2];
			int last_v[2];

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
			last_y[0] = even - luma_offset;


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
			last_y[1] = odd - luma_offset;

			column++;


			/***** Process the last column in the luma channel *****/

			// Compute the last column in the chroma channels
			chroma_column = (width / 2) - 1;

			// Process the last two output points with special filters for the right border
			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the luma lowpass band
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

			// Save the result for color conversion later
			last_y[2] = even - luma_offset;

			// Apply the odd reconstruction filter to the lowpass band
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

			// Save the result for color conversion later
			last_y[3] = odd - luma_offset;


			/***** Process the last column in the u chroma channel *****/

			// Compute the last column in the chroma channels
			chroma_column = (width / 2) - 1;

			// Process the last two output points with special filters for the right border
			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the luma lowpass band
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

			// Save the result for color conversion later
			last_u[0] = even - chroma_offset;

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

			// Save the result for color conversion later
			last_u[1] = odd - chroma_offset;


			/***** Process the last column in the v chroma channel *****/

			// Process the last two output points with special filters for the right border
			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the luma lowpass band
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

			// Save the result for color conversion later
			last_v[0] = even - chroma_offset;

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

			// Save the result for color conversion later
			last_v[1] = odd - chroma_offset;


			// Convert the even luma and chroma values to RGBA
			last_y[0] = (last_y[0] * ymult) >> 7;
			last_y[1] = (last_y[1] * ymult) >> 7;
			last_y[2] = (last_y[2] * ymult) >> 7;
			last_y[3] = (last_y[3] * ymult) >> 7;

			r1 = (last_y[0]                               + r_vmult * last_v[0] +  64) >> 7;
			g1 = (last_y[0] * 2 -     g_umult * last_u[0] - g_vmult * last_v[0] + 128) >> 8;
			b1 = (last_y[0]     + 2 * b_umult * last_u[0]                       +  64) >> 7;

			*(outptr++) = SATURATE_8U(b1);
			*(outptr++) = SATURATE_8U(g1);
			*(outptr++) = SATURATE_8U(r1);
			*(outptr++) = alpha;


			r1 = (last_y[1]                               + r_vmult * last_v[0] +  64) >> 7;
			g1 = (last_y[1] * 2 -     g_umult * last_u[0] - g_vmult * last_v[0] + 128) >> 8;
			b1 = (last_y[1]     + 2 * b_umult * last_u[0]                       +  64) >> 7;

			*(outptr++) = SATURATE_8U(b1);
			*(outptr++) = SATURATE_8U(g1);
			*(outptr++) = SATURATE_8U(r1);
			*(outptr++) = alpha;

			
			r1 = (last_y[2]                               + r_vmult * last_v[1] +  64) >> 7;
			g1 = (last_y[2] * 2 -     g_umult * last_u[1] - g_vmult * last_v[1] + 128) >> 8;
			b1 = (last_y[2]     + 2 * b_umult * last_u[1]                       +  64) >> 7;

			*(outptr++) = SATURATE_8U(b1);
			*(outptr++) = SATURATE_8U(g1);
			*(outptr++) = SATURATE_8U(r1);
			*(outptr++) = alpha;


			r1 = (last_y[3]                               + r_vmult * last_v[1] +  64) >> 7;
			g1 = (last_y[3] * 2 -     g_umult * last_u[1] - g_vmult * last_v[1] + 128) >> 8;
			b1 = (last_y[3]     + 2 * b_umult * last_u[1]                       +  64) >> 7;

			*(outptr++) = SATURATE_8U(b1);
			*(outptr++) = SATURATE_8U(g1);
			*(outptr++) = SATURATE_8U(r1);
			*(outptr++) = alpha;
		}

		// Advance to the next row of coefficients in each channel
		y_lowpass_ptr += y_lowpass_pitch;
		u_lowpass_ptr += u_lowpass_pitch;
		v_lowpass_ptr += v_lowpass_pitch;

		y_highpass_ptr += y_highpass_pitch;
		u_highpass_ptr += u_highpass_pitch;
		v_highpass_ptr += v_highpass_pitch;

		// Advance the output pointer to the next row
		output_row_ptr += output_pitch;
	}
}






// Apply the inverse spatial filter to the top row and convert the results to the output format
void
InvertSpatialTopRow16sToOutput(DECODER *decoder, int thread_index, PIXEL *lowlow_band[], int lowlow_band_pitch[],
							   PIXEL *lowhigh_band[], int lowhigh_band_pitch[],
							   PIXEL *highlow_band[], int highlow_band_pitch[],
							   PIXEL *highhigh_band[], int highhigh_band_pitch[],
							   uint8_t *output, int output_pitch, int output_width,
							   int format, int colorspace, int row, int channel_width[],
							   PIXEL *buffer, size_t buffer_size, int precision,
							   HorizontalInverseFilterOutputProc horizontal_filter_proc)
{
	int num_channels = decoder->codec.num_channels;// = CODEC_NUM_CHANNELS;

	PIXEL *even_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *even_highpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_highpass[CODEC_MAX_CHANNELS];
	
	// Distance between strip rows in bytes
	int lowpass_pitch[CODEC_MAX_CHANNELS];
	int highpass_pitch[CODEC_MAX_CHANNELS];

	size_t output_row_size = output_pitch;

	// The width of the first channel is the overall width
	int luma_band_width = channel_width[0];

	// Set the dimensions of the processing strip
	ROI strip = {luma_band_width, 2};

	int channel;

	// Compute pointers into the buffers for temporary results
	for (channel = 0; channel < num_channels; channel++)
	{
		size_t buffer_row_size;
		int buffer_half_pitch;
		//int buffer_width;
		int buffer_pitch;

		//int width = luma_band_width;
		int width = channel_width[channel];

		// Compute positions within the temporary buffer for each row of horizontal lowpass
		// and highpass intermediate coefficients computed by the vertical inverse transform
		buffer_row_size = width * sizeof(PIXEL);
		buffer_row_size = ALIGN16(buffer_row_size);
		buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
		buffer_pitch = 2 * buffer_half_pitch;
		//buffer_width = width;

		// Check that the buffer is large enough to hold four rows of coefficients
		assert(buffer_size >= (4 * buffer_row_size));

		// Compute the positions of the even and odd rows of coefficients
		even_lowpass[channel] = &buffer[0];
		even_highpass[channel] = &buffer[buffer_half_pitch];
		odd_lowpass[channel] = &buffer[2 * buffer_half_pitch];
		odd_highpass[channel] = &buffer[3 * buffer_half_pitch];

		// Pointers into the strip of horizontal coefficients
		lowpass_pitch[channel] = (int)(2 * buffer_row_size);
		highpass_pitch[channel] = (int)(2 * buffer_row_size);

		buffer = &buffer[4 * buffer_half_pitch];
		buffer_size -= 4 * buffer_row_size;
	}

	// This routine should be called for the first row
	assert(row == 0);

	for (channel = 0; channel < num_channels; channel++)
	{
		PIXEL *lowlow = lowlow_band[channel];
		PIXEL *lowhigh = lowhigh_band[channel];
		PIXEL *highlow = highlow_band[channel];
		PIXEL *highhigh = highhigh_band[channel];

		// Convert pitch from bytes to pixels
		int lowlow_pitch = lowlow_band_pitch[channel] / sizeof(PIXEL);
		int lowhigh_pitch = lowhigh_band_pitch[channel] / sizeof(PIXEL);
		//int highlow_pitch = highlow_band_pitch[channel] / sizeof(PIXEL);
		//int highhigh_pitch = highhigh_band_pitch[channel] / sizeof(PIXEL);

		//int width = luma_band_width;
		int width = channel_width[channel];

		// Start at the first column
		int column = 0;

		// Apply the vertical border filter to the first row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			/***** Compute the vertical inverse for the left two bands *****/

			// Apply the even reconstruction filter to the lowpass band
			even += 11 * lowlow[column + 0 * lowlow_pitch];
			even -=  4 * lowlow[column + 1 * lowlow_pitch];
			even +=  1 * lowlow[column + 2 * lowlow_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highlow[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 5 * lowlow[column + 0 * lowlow_pitch];
			odd += 4 * lowlow[column + 1 * lowlow_pitch];
			odd -= 1 * lowlow[column + 2 * lowlow_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highlow[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[channel][column] = SATURATE(odd);


			/***** Compute the vertical inverse for the right two bands *****/

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += 11 * lowhigh[column + 0 * lowhigh_pitch];
			even -=  4 * lowhigh[column + 1 * lowhigh_pitch];
			even +=  1 * lowhigh[column + 2 * lowhigh_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highhigh[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 5 * lowhigh[column + 0 * lowhigh_pitch];
			odd += 4 * lowhigh[column + 1 * lowhigh_pitch];
			odd -= 1 * lowhigh[column + 2 * lowhigh_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highhigh[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[channel][column] = SATURATE(odd);
		}
	}

	// Apply the inverse horizontal transform to the even and odd rows
	horizontal_filter_proc(decoder, thread_index, even_lowpass, lowpass_pitch,
						   even_highpass, highpass_pitch,
						   output, (int)output_row_size, strip,
						   precision, format);
}

// Apply the inverse spatial filter to the middle row and convert the results to the output format
void
InvertSpatialMiddleRow16sToOutput(DECODER *decoder, int thread_index, PIXEL *lowlow_band[], int lowlow_band_pitch[],
								  PIXEL *lowhigh_band[], int lowhigh_band_pitch[],
								  PIXEL *highlow_band[], int highlow_band_pitch[],
								  PIXEL *highhigh_band[], int highhigh_band_pitch[],
								  uint8_t *output, int output_pitch, int output_width,
								  int format, int colorspace, int row, int channel_width[],
								  PIXEL *buffer, size_t buffer_size, int precision,
								  HorizontalInverseFilterOutputProc horizontal_filter_proc,
								  int outputlines)
{
	int num_channels = decoder->codec.num_channels;//CODEC_NUM_CHANNELS;

	PIXEL *lowlow_band_row[CODEC_MAX_CHANNELS];
	PIXEL *lowhigh_band_row[CODEC_MAX_CHANNELS];
	PIXEL *highlow_band_row[CODEC_MAX_CHANNELS];
	PIXEL *highhigh_band_row[CODEC_MAX_CHANNELS];

	int lowlow_pitch[CODEC_MAX_CHANNELS];
	int lowhigh_pitch[CODEC_MAX_CHANNELS];
	int highlow_pitch[CODEC_MAX_CHANNELS];
	int highhigh_pitch[CODEC_MAX_CHANNELS];

	PIXEL *even_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *even_highpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_highpass[CODEC_MAX_CHANNELS];
	
	// Distance between strip rows in bytes
	int lowpass_pitch[CODEC_MAX_CHANNELS];
	int highpass_pitch[CODEC_MAX_CHANNELS];

	size_t output_row_size = output_pitch;

	// The width of the first channel is the overall width
	int luma_band_width = channel_width[0];

	// Set the dimensions of the processing strip
	ROI strip = {luma_band_width, outputlines};

	int channel;
	int skip_highpass = 0;
	int lowpass_only = 0;

	if(decoder->channel_decodes > 1 && 
		(decoder->channel_blend_type == BLEND_STACKED_ANAMORPHIC || decoder->channel_blend_type == BLEND_LINE_INTERLEAVED)
		 && decoder->frame.format == DECODED_FORMAT_YUYV)
	{
		lowpass_only = 1;
		strip.height = 1;
	}

	if((decoder->channel_blend_type == BLEND_SIDEBYSIDE_ANAMORPHIC || decoder->channel_blend_type == BLEND_FREEVIEW) && decoder->frame.format == DECODED_FORMAT_YUYV)
		skip_highpass = 1;

	if(decoder->frame.resolution == DECODED_RESOLUTION_HALF_HORIZONTAL)
		skip_highpass = 1;



	// Compute pointers into the buffers for temporary results
	for (channel = 0; channel < num_channels; channel++)
	{
		size_t buffer_row_size;
		int buffer_half_pitch;
		//int buffer_width;
		int buffer_pitch;

		//int width = luma_band_width;
		int width = channel_width[channel];

		// Compute positions within the temporary buffer for each row of horizontal lowpass
		// and highpass intermediate coefficients computed by the vertical inverse transform
		buffer_row_size = width * sizeof(PIXEL);
		buffer_row_size = ALIGN16(buffer_row_size);
		buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
		buffer_pitch = 2 * buffer_half_pitch;
		//buffer_width = width;

		// Check that the buffer is large enough to hold four rows of coefficients
		assert(buffer_size >= (4 * buffer_row_size));

		// Compute the positions of the even and odd rows of coefficients
		even_lowpass[channel] = &buffer[0];
		even_highpass[channel] = &buffer[buffer_half_pitch];
		odd_lowpass[channel] = &buffer[2 * buffer_half_pitch];
		odd_highpass[channel] = &buffer[3 * buffer_half_pitch];

		// Pointers into the strip of horizontal coefficients
		lowpass_pitch[channel] = (int)(2 * buffer_row_size);
		highpass_pitch[channel] = (int)(2 * buffer_row_size);

		// Convert pitch from bytes to pixels
		lowlow_pitch[channel] = lowlow_band_pitch[channel] / sizeof(PIXEL);
		lowhigh_pitch[channel] = lowhigh_band_pitch[channel] / sizeof(PIXEL);
		highlow_pitch[channel] = highlow_band_pitch[channel] / sizeof(PIXEL);
		highhigh_pitch[channel] = highhigh_band_pitch[channel] / sizeof(PIXEL);

		// Compute the address of the first row for processing in each wavelet band
		lowlow_band_row[channel] = lowlow_band[channel] + (row - 1) * lowlow_pitch[channel];
		lowhigh_band_row[channel] = lowhigh_band[channel] + (row - 1) * lowhigh_pitch[channel];
		highlow_band_row[channel] = highlow_band[channel] + row * highlow_pitch[channel];
		highhigh_band_row[channel] = highhigh_band[channel] + row * highhigh_pitch[channel];

		buffer = &buffer[4 * buffer_half_pitch];
		buffer_size -= 4 * buffer_row_size;
	}

	// This routine should not be called to process the first row
	assert(row > 0);

	for (channel = 0; channel < num_channels; channel++)
	{
		//int width = luma_band_width;
		int width = channel_width[channel];

		// Start at the first column
		int column = 0;



		// Process the rest of the row
		for (; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			/***** Compute the vertical inverse for the left two bands (first luma) *****/

			// Apply the even reconstruction filter to the lowpass band
			even += lowlow_band_row[channel][column + 0 * lowlow_pitch[channel]];
			even -= lowlow_band_row[channel][column + 2 * lowlow_pitch[channel]];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowlow_band_row[channel][column + 1 * lowlow_pitch[channel]];

			// Add the highpass correction
			even += highlow_band_row[channel][column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowlow_band_row[channel][column + 0 * lowlow_pitch[channel]];
			odd += lowlow_band_row[channel][column + 2 * lowlow_pitch[channel]];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowlow_band_row[channel][column + 1 * lowlow_pitch[channel]];

			// Subtract the highpass correction
			odd -= highlow_band_row[channel][column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[channel][column] = SATURATE(odd);


			/***** Compute the vertical inverse for the right two bands (first luma) *****/

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lowhigh_band_row[channel][column + 0 * lowhigh_pitch[channel]];
			even -= lowhigh_band_row[channel][column + 2 * lowhigh_pitch[channel]];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowhigh_band_row[channel][column + 1 * lowhigh_pitch[channel]];

			// Add the highpass correction
			even += highhigh_band_row[channel][column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowhigh_band_row[channel][column + 0 * lowhigh_pitch[channel]];
			odd += lowhigh_band_row[channel][column + 2 * lowhigh_pitch[channel]];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowhigh_band_row[channel][column + 1 * lowhigh_pitch[channel]];

			// Subtract the highpass correction
			odd -= highhigh_band_row[channel][column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[channel][column] = SATURATE(odd);
		}
	}

	// Apply the inverse horizontal transform to the even and odd rows
	horizontal_filter_proc(decoder, thread_index, even_lowpass, lowpass_pitch,
						   even_highpass, highpass_pitch,
						   output, (int)output_row_size, strip,
						   precision, format);

	//_mm_empty();	// Clear the mmx register state
}

// Apply the inverse spatial filter to the bottom row and convert the results to the output format
void
InvertSpatialBottomRow16sToOutput(DECODER *decoder, int thread_index, PIXEL *lowlow_band[], int lowlow_band_pitch[],
								  PIXEL *lowhigh_band[], int lowhigh_band_pitch[],
								  PIXEL *highlow_band[], int highlow_band_pitch[],
								  PIXEL *highhigh_band[], int highhigh_band_pitch[],
								  uint8_t *output, int output_pitch, int output_width,
								  int format, int colorspace, int row, int channel_width[],
								  PIXEL *buffer, size_t buffer_size, int precision, int odd_height,
								  HorizontalInverseFilterOutputProc horizontal_filter_proc)
{
	int num_channels = decoder->codec.num_channels;//CODEC_NUM_CHANNELS;

	PIXEL *even_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *even_highpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_lowpass[CODEC_MAX_CHANNELS];
	PIXEL *odd_highpass[CODEC_MAX_CHANNELS];
	
	// Distance between strip rows in bytes
	int lowpass_pitch[CODEC_MAX_CHANNELS];
	int highpass_pitch[CODEC_MAX_CHANNELS];

	size_t output_row_size = output_pitch;

	// The width of the first channel is the overall width
	int luma_band_width = channel_width[0];

	// Set the dimensions of the processing strip
	ROI strip = {luma_band_width, 2};

	int channel;

	if(odd_height)
	{
		strip.height = 1;
	}

	// Compute pointers into the buffers for temporary results
	for (channel = 0; channel < num_channels; channel++)
	{
		size_t buffer_row_size;
		int buffer_half_pitch;
		//int buffer_width;
		int buffer_pitch;

		//int width = luma_band_width;
		int width = channel_width[channel];

		// Compute positions within the temporary buffer for each row of horizontal lowpass
		// and highpass intermediate coefficients computed by the vertical inverse transform
		buffer_row_size = width * sizeof(PIXEL);
		buffer_row_size = ALIGN16(buffer_row_size);
		buffer_half_pitch = (int)buffer_row_size/sizeof(PIXEL);
		buffer_pitch = 2 * buffer_half_pitch;
		//buffer_width = width;

		// Check that the buffer is large enough to hold four rows of coefficients
		assert(buffer_size >= (4 * buffer_row_size));

		// Compute the positions of the even and odd rows of coefficients
		even_lowpass[channel] = &buffer[0];
		even_highpass[channel] = &buffer[buffer_half_pitch];
		odd_lowpass[channel] = &buffer[2 * buffer_half_pitch];
		odd_highpass[channel] = &buffer[3 * buffer_half_pitch];

		// Pointers into the strip of horizontal coefficients
		lowpass_pitch[channel] = (int)(2 * buffer_row_size);
		highpass_pitch[channel] = (int)(2 * buffer_row_size);

		buffer = &buffer[4 * buffer_half_pitch];
		buffer_size -= 4 * buffer_row_size;
	}

	for (channel = 0; channel < num_channels; channel++)
	{
		PIXEL *lowlow = lowlow_band[channel];
		PIXEL *lowhigh = lowhigh_band[channel];
		PIXEL *highlow = highlow_band[channel];
		PIXEL *highhigh = highhigh_band[channel];

		// Convert pitch from bytes to pixels
		int lowlow_pitch = lowlow_band_pitch[channel] / sizeof(PIXEL);
		int lowhigh_pitch = lowhigh_band_pitch[channel] / sizeof(PIXEL);
		int highlow_pitch = highlow_band_pitch[channel] / sizeof(PIXEL);
		int highhigh_pitch = highhigh_band_pitch[channel] / sizeof(PIXEL);

		//int width = luma_band_width;
		int width = channel_width[channel];

		// Start at the first column
		int column = 0;

		// Compute the address of the first row for processing in each wavelet band
		lowlow += row * lowlow_pitch;
		lowhigh += row * lowhigh_pitch;
		highlow += row * highlow_pitch;
		highhigh += row * highhigh_pitch;

		// Apply the vertical border filter to the last row
		for (column = 0; column < width; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter


			// Compute the vertical inverse for the left two bands //

			// Apply the even reconstruction filter to the lowpass band
			even += 5 * lowlow[column + 0 * lowlow_pitch];
			even += 4 * lowlow[column - 1 * lowlow_pitch];
			even -= 1 * lowlow[column - 2 * lowlow_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highlow[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_lowpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 11 * lowlow[column + 0 * lowlow_pitch];
			odd -=  4 * lowlow[column - 1 * lowlow_pitch];
			odd +=  1 * lowlow[column - 2 * lowlow_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highlow[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_lowpass[channel][column] = SATURATE(odd);


			// Compute the vertical inverse for the right two bands //

			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += 5 * lowhigh[column + 0 * lowhigh_pitch];
			even += 4 * lowhigh[column - 1 * lowhigh_pitch];
			even -= 1 * lowhigh[column - 2 * lowhigh_pitch];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += highhigh[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even row
			even_highpass[channel][column] = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd += 11 * lowhigh[column + 0 * lowhigh_pitch];
			odd -=  4 * lowhigh[column - 1 * lowhigh_pitch];
			odd +=  1 * lowhigh[column - 2 * lowhigh_pitch];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= highhigh[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd row
			odd_highpass[channel][column] = SATURATE(odd);
		}
	}

	// Apply the inverse horizontal transform to the even and odd rows
	horizontal_filter_proc(decoder, thread_index, even_lowpass, lowpass_pitch,
						   even_highpass, highpass_pitch,
						   output, (int)output_row_size, strip,
						   precision, format);
}

