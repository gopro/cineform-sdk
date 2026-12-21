/*! @file frame_sse2.c
*
*  @brief x86 SSE2 kernels separated from Codec/frame.c.
*/

#include "cfhd_simd.h"

#if CFHD_HAS_X86_SSE2

#include <emmintrin.h>
#include "stdint.h"
typedef union { __m128i m128; uint64_t u64[2]; } m128i;
#include "string.h"
#include "assert.h"
#include "math.h"
#include "stdlib.h"
#include "stdio.h"
#include "config.h"
#include "frame.h"
#include "wavelet.h"
#include "color.h"
#include "timing.h"
#include "convert.h"
#include "decoder.h"
#include "swap.h"
#include "RGB2YUV.h"

#ifndef min
#define min(x,y) (((x)<(y))?(x):(y))
#endif
#ifndef max
#define max(x,y) (((x)>(y))?(x):(y))
#endif
#ifndef SATURATE_10U
#define SATURATE_10U(x) ((x) < 0 ? 0 : ((x) > 1023 ? 1023 : (x)))
#endif
#ifndef SATURATE_12U
#define SATURATE_12U(x) ((x) < 0 ? 0 : ((x) > 4095 ? 4095 : (x)))
#endif

/* ---- ConvertRGB32to10bitYUVFrame_sse2 ---- */
void ConvertRGB32to10bitYUVFrame_sse2(uint8_t *rgb, int pitch, FRAME *frame,  uint8_t *scratch, int scratchsize, int color_space,
								 int precision, int srcHasAlpha, int rgbaswap)
{
	ROI roi;

	int display_height,height,width;

	int shift = 6; // using 10-bit math

	assert(MIN_DECODED_COLOR_SPACE <= color_space && color_space <= MAX_DECODED_COLOR_SPACE);

	{
		PIXEL8U *RGB_row;
		unsigned short *color_plane[3];
		int color_pitch[3];
		PIXEL8U *Y_row, *U_row, *V_row;
		PIXEL *Y_row16, *U_row16, *V_row16;
		int Y_pitch, U_pitch, V_pitch;
		int row;
		int i;
		//int precisionshift = 10 - precision;
		unsigned short *scanline, *scanline2;

		// The frame format should be three channels of YUV (4:2:2 format)
		assert(frame->num_channels == 3);
		assert(frame->format == FRAME_FORMAT_YUV);
		display_height = frame->display_height;
		height = frame->height;
		width = frame->width;

		assert(scratch);
		assert(scratchsize > width * 12);

		scanline = (unsigned short *)scratch;
		scanline2 = scanline + width*3;

		// Get pointers to the image planes and set the pitch for each plane
		for (i = 0; i < 3; i++) {
			IMAGE *image = frame->channel[i];

			// Set the pointer to the individual planes and pitch for each channel
			color_plane[i] = (PIXEL16U *)image->band[0];
			color_pitch[i] = image->pitch;

			// The first channel establishes the processing dimensions
			if (i == 0) {
				roi.width = image->width;
				roi.height = image->height;
			}
		}

		// Input RGB image is upside down so reverse it
		// by starting from the end of the image and going back
		RGB_row = &rgb[0];
		RGB_row += (display_height - 1) * pitch;
		pitch = -pitch;

		//U and V are swapped
		{
			PIXEL16U *t = color_plane[1];
			color_plane[1] = color_plane[2];
			color_plane[2] = t;
		}


		Y_row = (PIXEL8U *)color_plane[0];	Y_pitch = color_pitch[0];
		U_row = (PIXEL8U *)color_plane[1];	U_pitch = color_pitch[1];
		V_row = (PIXEL8U *)color_plane[2];	V_pitch = color_pitch[2];

		for (row = 0; row < display_height; row++)
		{
			//int column = 0;

			if(srcHasAlpha)
			{
				if(rgbaswap)
					ChunkyARGB8toPlanarRGB16((unsigned char *)RGB_row, scanline, width);
				else
					ChunkyBGRA8toPlanarRGB16((unsigned char *)RGB_row, scanline, width);
			}
			else
				ChunkyBGR8toPlanarRGB16((unsigned char *)RGB_row, scanline, width);
			PlanarRGB16toPlanarYUV16(scanline, scanline2, width, color_space);
			PlanarYUV16toChannelYUYV16(scanline2, (unsigned short **)color_plane, width, color_space, shift);

			// Advance the RGB pointers
			RGB_row += pitch;

			// Advance the YUV pointers
			Y_row += Y_pitch;
			U_row += U_pitch;
			V_row += V_pitch;

			color_plane[0] = (PIXEL16U*)Y_row;
			color_plane[1] = (PIXEL16U*)U_row;
			color_plane[2] = (PIXEL16U*)V_row;
		}

		for (; row < height; row++)
		{
			int column = 0;

			int column_step = 16;
			int post_column = roi.width - (roi.width % column_step);

			__m128i *Y_ptr = (__m128i *)Y_row;
			__m128i *U_ptr = (__m128i *)U_row;
			__m128i *V_ptr = (__m128i *)V_row;
			__m128i Y = _mm_set1_epi16(64);
			__m128i UV = _mm_set1_epi16(512);
			// Convert to YUYV in sets of 2 pixels

			for(; column < post_column; column += column_step)
			{
				*Y_ptr++ = Y;
				*Y_ptr++ = Y;
				*U_ptr++ = UV;
				*V_ptr++ = UV;
			}

			// Process the rest of the column

			Y_row16 = (PIXEL *)Y_row;
			U_row16 = (PIXEL *)U_row;
			V_row16 = (PIXEL *)V_row;
			for(; column < roi.width; column += 2)
			{
				int Y = 64, UV = 512;

				Y_row16[column] = Y;

				U_row16[column/2] = UV;
				V_row16[column/2] = UV;
				Y_row16[column+1] = Y;
			}

			// Advance the YUV pointers
			Y_row += Y_pitch;
			U_row += U_pitch;
			V_row += V_pitch;
		}


		// Set the image parameters for each channel
		for (i = 0; i < 3; i++)
		{
			IMAGE *image = frame->channel[i];
			int band;

			// Set the image scale
			for (band = 0; band < IMAGE_NUM_BANDS; band++)
				image->scale[band] = 1;

			// Set the pixel type
			image->pixel_type[0] = PIXEL_TYPE_16S;
		}

#if _MONOCHROME
		// Continue with the gray channel only (useful for debugging)
		frame->num_channels = 1;
		frame->format = FRAME_FORMAT_GRAY;
#endif
	}
}


/* ---- ConvertYUYVToFrame16s_sse2 ---- */
void ConvertYUYVToFrame16s_sse2(uint8_t *yuv, int pitch, FRAME *frame, uint8_t *buffer)
{
	IMAGE *y_image;
	IMAGE *u_image;
	IMAGE *v_image;
	PIXEL8U *yuyv_row_ptr;
	PIXEL16S *y_row_ptr;
	PIXEL16S *u_row_ptr;
	PIXEL16S *v_row_ptr;
	int yuyv_pitch;
	int y_pitch;
	int u_pitch;
	int v_pitch;
	int width;
	int height;
	int row;
	int column;
	int i;
	int display_height;

	// Process sixteen luma values per loop iteration
	const int column_step = 16;

	// Column at which post processing must begin
	int post_column;

	if (frame == NULL) return;

	// The frame format should be three channels of YUV (4:2:2 format)
	assert(frame->num_channels == 3);
	assert(frame->format == FRAME_FORMAT_YUV);

	y_image = frame->channel[0];					// Get the individual planes
	u_image = frame->channel[1];
	v_image = frame->channel[2];

	yuyv_row_ptr = yuv;								// Pointers to the rows
	y_row_ptr = (PIXEL16S *)(y_image->band[0]);
	u_row_ptr = (PIXEL16S *)(u_image->band[0]);
	v_row_ptr = (PIXEL16S *)(v_image->band[0]);

	yuyv_pitch = pitch/sizeof(PIXEL8U);				// Convert pitch from bytes to pixels
	y_pitch = y_image->pitch/sizeof(PIXEL16S);
	u_pitch = u_image->pitch/sizeof(PIXEL16S);
	v_pitch = v_image->pitch/sizeof(PIXEL16S);

	width = y_image->width;							// Dimensions of the luma image
	height = y_image->height;
	display_height = frame->display_height;

	post_column = width - (width % column_step);

	// The output pitch should be a positive number (no image inversion)
	assert(yuyv_pitch > 0);

	for (row = 0; row < display_height; row++)
	{
#if MMXSUPPORTED //TODO DANREMOVE
#if 1
		__m128i *yuyv_ptr = (__m128i *)yuyv_row_ptr;
		__m128i *yyyy_ptr = (__m128i *)y_row_ptr;
		__m128i *uuuu_ptr = (__m128i *)u_row_ptr;
		__m128i *vvvv_ptr = (__m128i *)v_row_ptr;
#endif
#endif
		// Begin processing at the leftmost column
		column = 0;

#if MMXSUPPORTED //TODO DANREMOVE

		for (; column < post_column; column += column_step)
		{
			__m128i yuyv1_epu8;		// Interleaved bytes of luma and chroma
			__m128i yuyv2_epu8;		// Interleaved bytes of luma and chroma
			__m128i yyyy1_epu16;
			__m128i yyyy2_epu16;
			__m128i yyyy1_epu8;
			__m128i yyyy2_epu8;
			__m128i vvvv_epu8;
			__m128i uuuu_epu8;
			__m128i vvvv1_epi32;
			__m128i vvvv2_epi32;
			__m128i uuuu1_epi32;
			__m128i uuuu2_epi32;
			__m128i vvvv1_epi16;
			__m128i vvvv2_epi16;
			__m128i uuuu1_epi16;
			__m128i uuuu2_epi16;
#if 0
			__m128i black_epi16 = _mm_set1_epi16(COLOR_CHROMA_ZERO);
#endif
			// Load sixteen bytes of packed luma and chroma
			yuyv1_epu8 = _mm_load_si128(yuyv_ptr++);

			// Zero the chroma bytes
			//yyyy1_epu16 = _mm_slli_epi16(yuyv1_epu8, 8);
			//yyyy1_epu16 = _mm_srli_epi16(yyyy1_epu16, 8);
			yyyy1_epu16 = _mm_and_si128(yuyv1_epu8, _mm_set1_epi16(0x00FF));

			// Load sixteen bytes of packed luma and chroma
			yuyv2_epu8 = _mm_load_si128(yuyv_ptr++);

			// Store eight words of luma
			_mm_store_si128(yyyy_ptr++, yyyy1_epu16);

			// Zero the chroma bytes
			//yyyy2_epu16 = _mm_slli_epi16(yuyv2_epu8, 8);
			//yyyy2_epu16 = _mm_srli_epi16(yyyy2_epu16, 8);
			yyyy2_epu16 = _mm_and_si128(yuyv2_epu8, _mm_set1_epi16(0x00FF));

			// Pack eight bytes of luma and store
			//yyyy1_epu8 = _mm_packs_epu16(yyyy1_epu16, yyyy2_epu16);
			//*(yyyy_eptr++) = yyyy1_epu8;

			// Store eight words of luma
			_mm_store_si128(yyyy_ptr++, yyyy2_epu16);

			// Zero the luma in each of the yuyv registers
			//uvuv1_epi16 = _mm_srli_epi16(yuyv1_epu8, 8);
			//uvuv2_epi16 = _mm_srli_epi16(yuyv2_epu8, 8);

			// Zero the luma and u chroma
			//vvvv1_epi32 = _mm_slli_epi32(uvuv1_epi16, 24);
			//vvvv1_epi32 = _mm_srli_epi32(vvvv1_epi32, 24);
			vvvv1_epi32 = _mm_and_si128(yuyv1_epu8, _mm_set1_epi32(0x0000FF00));
			vvvv1_epi32 = _mm_srli_si128(vvvv1_epi32, 1);

			//vvvv2_epi32 = _mm_slli_epi32(uvuv2_epi16, 24);
			//vvvv2_epi32 = _mm_srli_epi32(vvvv2_epi32, 24);
			vvvv2_epi32 = _mm_and_si128(yuyv2_epu8, _mm_set1_epi32(0x0000FF00));
			vvvv2_epi32 = _mm_srli_si128(vvvv2_epi32, 1);

			// Pack eight words of v chroma
			vvvv1_epi16 = _mm_packs_epi32(vvvv1_epi32, vvvv2_epi32);

			// Store eight words of v chroma
			_mm_store_si128(vvvv_ptr++, vvvv1_epi16);

			// Zero the luma and v chroma
			//uuuu1_epi32 = _mm_srli_epi32(uvuv1_epi16, 16);
			//uuuu2_epi32 = _mm_srli_epi32(uvuv2_epi16, 16);
			uuuu1_epi32 = _mm_and_si128(yuyv1_epu8, _mm_set1_epi32(0xFF000000));
			uuuu1_epi32 = _mm_srli_si128(uuuu1_epi32, 3);

			uuuu2_epi32 = _mm_and_si128(yuyv2_epu8, _mm_set1_epi32(0xFF000000));
			uuuu2_epi32 = _mm_srli_si128(uuuu2_epi32, 3);

			// Pack eight words of u chroma
			uuuu1_epi16 = _mm_packs_epi32(uuuu1_epi32, uuuu2_epi32);

			// Store eight words of u chroma
			_mm_store_si128(uuuu_ptr++, uuuu1_epi16);
		}

		// Should have exited the loop at the post processing column
		assert(column == post_column);

#endif

		// Process the rest of the column
		for (; column < width; column += 2)
		{
			int index = 2 * column;
			int c0 = column;
			int c1 = column + 1;
			int c2 = column/2;

			// Unpack two luminance values and two chroma (which are reversed)
			PIXEL8U y1 = yuyv_row_ptr[index++];
			PIXEL8U v  = yuyv_row_ptr[index++];
			PIXEL8U y2 = yuyv_row_ptr[index++];
			PIXEL8U u  = yuyv_row_ptr[index++];

			// Output the luminance and chrominance values to separate planes
			y_row_ptr[c0] = y1;
			y_row_ptr[c1] = y2;
			u_row_ptr[c2] = u;
			v_row_ptr[c2] = v;
		}

		// Should have exited the loop just after the last column
		assert(column == width);

		// Advance to the next rows in the input and output images
		yuyv_row_ptr += yuyv_pitch;
		y_row_ptr += y_pitch;
		u_row_ptr += u_pitch;
		v_row_ptr += v_pitch;
	}

#if MMXSUPPORTED //TODO DANREMOVE
	//_mm_empty();		// Clear the mmx register state
#endif

	// Set the image parameters for each channel
	for (i = 0; i < 3; i++)
	{
		IMAGE *image = frame->channel[i];
		int band;

		// Set the image scale
		for (band = 0; band < IMAGE_NUM_BANDS; band++)
			image->scale[band] = 1;

		// Set the pixel type
		image->pixel_type[0] = PIXEL_TYPE_16S;
	}
}


/* ---- ConvertBYR1ToFrame16s_sse2 ---- */
void ConvertBYR1ToFrame16s_sse2(int bayer_format, uint8_t *data, int pitch, FRAME *frame, uint8_t *buffer)
{
	IMAGE *g_image;
	IMAGE *rg_diff_image;
	IMAGE *bg_diff_image;
	IMAGE *gdiff_image;
	uint8_t *byr1_row_ptr;
	PIXEL *g_row_ptr;
	PIXEL *gdiff_row_ptr;
	PIXEL *rg_row_ptr;
	PIXEL *bg_row_ptr;
	int byr1_pitch;
	int width;
	int height;
	int row;
	int i,x;
	int display_height;

	// Process 16 bytes each of luma and chroma per loop iteration
	//const int column_step = 2 * sizeof(__m64);

	// Column at which post processing must begin
	//int post_column;

	if (frame == NULL) return;

	// The frame format should be four channels of RGBA
	assert(frame->num_channels == 4);
	assert(frame->format == FRAME_FORMAT_RGBA);

	g_image = frame->channel[0];					// Get the individual planes
	rg_diff_image = frame->channel[1];
	bg_diff_image = frame->channel[2];
	gdiff_image = frame->channel[3];

	byr1_row_ptr = (uint8_t *)data;					// Pointers to the rows
	g_row_ptr = g_image->band[0];
	rg_row_ptr = rg_diff_image->band[0];
	bg_row_ptr = bg_diff_image->band[0];
	gdiff_row_ptr = gdiff_image->band[0];

	byr1_pitch = g_image->pitch/sizeof(PIXEL16S);

	width = g_image->width;							// Dimensions of the luma image
	height = g_image->height;
	display_height = frame->display_height;

	//post_column = width - (width % column_step);

	// The output pitch should be a positive number (no image inversion)
	assert(byr1_pitch > 0);

	for (row = 0; row < display_height; row++)
	{
		uint8_t *line1 = &byr1_row_ptr[row * pitch];
		uint8_t *line2 = line1 + (pitch>>1);

		__m128i *line1ptr_epi16 = (__m128i *)line1;
		__m128i *line2ptr_epi16 = (__m128i *)line2;
		__m128i *gptr_epi16 = (__m128i *)g_row_ptr;
		__m128i *gdiffptr_epi16 = (__m128i *)gdiff_row_ptr;
		__m128i *rgptr_epi16 = (__m128i *)rg_row_ptr;
		__m128i *bgptr_epi16 = (__m128i *)bg_row_ptr;


		__m128i row_epi16;
		__m128i row1a_epi16;
		__m128i row2a_epi16;
		__m128i row1b_epi16;
		__m128i row2b_epi16;

		__m128i g1_epi16;
		__m128i g2_epi16;
		__m128i r_epi16;
		__m128i b_epi16;

		__m128i temp_epi16;
		__m128i g_epi16;
		__m128i gdiff_epi16;
		__m128i rg_epi16;
		__m128i bg_epi16;

		const __m128i rounding_epi16 = _mm_set1_epi16(512);
		const __m128i rounding256_epi16 = _mm_set1_epi16(256);
		const __m128i zero_epi16 = _mm_set1_epi16(0);
		const __m128i one_epi16 = _mm_set1_epi16(1);

		switch(bayer_format)
		{
			case BAYER_FORMAT_RED_GRN:
				for(x=0; x<width; x+=8)
				{
					// Read the first group of 16 8-bit packed pixels
					row_epi16 = _mm_load_si128(line1ptr_epi16++);
					row1a_epi16 = _mm_unpacklo_epi8(row_epi16,zero_epi16);

					// Read the first group of 8 16-bit packed 12-bit pixels
					//row1a_epi16 = _mm_load_si128(line1ptr_epi16++);
					//g1 and r  r0 g0 r1 g1 r2 g2 r3 g3
					row1a_epi16 = _mm_shufflehi_epi16(row1a_epi16,_MM_SHUFFLE(2,0,3,1));
					//g0 g1 r0 r1 r2 g2 r3 g3  _mm_shufflehi_epi16
					row1a_epi16 = _mm_shufflelo_epi16(row1a_epi16,_MM_SHUFFLE(2,0,3,1));
					//g0 g1 r0 r1 g2 g3 r2 r3  _mm_shufflelo_epi16
					row1a_epi16 = _mm_shuffle_epi32(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 r0r1 r2r3  _mm_shuffle_epi32

					row1b_epi16 = _mm_unpackhi_epi8(row_epi16,zero_epi16);
					//row1b_epi16 = _mm_load_si128(line1ptr_epi16++);
					//g1 and r  r4 g4 r5 g5 r6 g6 r7 g7
					row1b_epi16 = _mm_shufflehi_epi16(row1b_epi16,_MM_SHUFFLE(2,0,3,1));
					//g4 g5 r4 r5 r6 g6 r7 g7  _mm_shufflehi_epi16
					row1b_epi16 = _mm_shufflelo_epi16(row1b_epi16,_MM_SHUFFLE(2,0,3,1));
					//g4 g5 r4 r5 g6 g7 r6 r7  _mm_shufflelo_epi16
					row1b_epi16 = _mm_shuffle_epi32(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
					//g4g5 g6g7 r4r5 r6r7  _mm_shuffle_epi32


					r_epi16 = 	_mm_unpackhi_epi32(row1a_epi16, row1b_epi16);
					//g0g1 g4g5 g2g3 g6g7  _mm_unpackhi_epi32
					r_epi16 = 	_mm_shuffle_epi32(r_epi16, _MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32

					g1_epi16 = 	_mm_unpacklo_epi32(row1a_epi16, row1b_epi16);
					//r0r1 r4r5 r2r3 r6r7  _mm_unpacklo_epi32
					g1_epi16 = 	_mm_shuffle_epi32(g1_epi16, _MM_SHUFFLE(3,1,2,0));
					//r0r1 r2r3 r4r5 r6r7  _mm_shuffle_epi32




					// Read the first group of 16 8-bit packed pixels
					row_epi16 = _mm_load_si128(line2ptr_epi16++);
					row2a_epi16 = _mm_unpacklo_epi8(row_epi16,zero_epi16);

					//row2a_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  g b g b g b g b
					row2a_epi16 = _mm_shufflehi_epi16(row2a_epi16,_MM_SHUFFLE(2,0,3,1));
					row2a_epi16 = _mm_shufflelo_epi16(row2a_epi16,_MM_SHUFFLE(2,0,3,1));
					row2a_epi16 = _mm_shuffle_epi32(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
					//b0b1 b2b3 g0g1 g2g3  _mm_shuffle_epi32

					row2b_epi16 = _mm_unpackhi_epi8(row_epi16,zero_epi16);
					//row2b_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  g b g b g b g b
					row2b_epi16 = _mm_shufflehi_epi16(row2b_epi16,_MM_SHUFFLE(2,0,3,1));
					row2b_epi16 = _mm_shufflelo_epi16(row2b_epi16,_MM_SHUFFLE(2,0,3,1));
					row2b_epi16 = _mm_shuffle_epi32(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
					//b4b5 b6b7 g4g5 g6g7  _mm_shuffle_epi32


					g2_epi16 = 	_mm_unpackhi_epi32(row2a_epi16, row2b_epi16);
					//b0b1 b4b5 b2b3 b6b7  _mm_unpackhi_epi32
					g2_epi16 = 	_mm_shuffle_epi32(g2_epi16, _MM_SHUFFLE(3,1,2,0));
					//b0b1 b2b3 b4b5 b6b7  _mm_shuffle_epi32


					b_epi16 = 	_mm_unpacklo_epi32(row2a_epi16, row2b_epi16);
					//g0g1 g4g5 g2g3 g6g7  _mm_unpacklo_epi32
					b_epi16 = 	_mm_shuffle_epi32(b_epi16, _MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32


					//*g_row_ptr++ = (g<<1)+1;
					g_epi16 = _mm_adds_epi16(g1_epi16,g2_epi16);
					temp_epi16 = _mm_slli_epi16(g_epi16, 1);
					temp_epi16 = _mm_adds_epi16(temp_epi16,one_epi16);
					_mm_store_si128(gptr_epi16++, temp_epi16);

					//*rg_row_ptr++ = (r<<1)-g+512;
					rg_epi16 = _mm_slli_epi16(r_epi16, 1);
					rg_epi16 = _mm_subs_epi16(rg_epi16, g_epi16);
					rg_epi16 = _mm_adds_epi16(rg_epi16,rounding_epi16);
					_mm_store_si128(rgptr_epi16++, rg_epi16);

					//*bg_row_ptr++ = (b<<1)-g+512;
					bg_epi16 = _mm_slli_epi16(b_epi16, 1);
					bg_epi16 = _mm_subs_epi16(bg_epi16, g_epi16);
					bg_epi16 = _mm_adds_epi16(bg_epi16,rounding_epi16);
					_mm_store_si128(bgptr_epi16++, bg_epi16);

					//*gdiff_row_ptr++ = (g1-g2+256)<<1;
					gdiff_epi16 = _mm_subs_epi16(g1_epi16, g2_epi16);
					gdiff_epi16 = _mm_adds_epi16(gdiff_epi16,rounding256_epi16);
					gdiff_epi16 = _mm_slli_epi16(gdiff_epi16, 1);
					_mm_store_si128(gdiffptr_epi16++, gdiff_epi16);



				/*	r = *line1++;
					g1 = *line1++;
					g2 = *line2++;
					b = *line2++;

					// 10 bit
					g = (g1+g2);
					*g_row_ptr++ = (g<<1)+1;
					*rg_row_ptr++ = (r<<1)-g+512;
					*bg_row_ptr++ = (b<<1)-g+512;
					*gdiff_row_ptr++ = (g1-g2+256)<<1;
					*/
				}
				break;

			case BAYER_FORMAT_GRN_RED:
				for(x=0; x<width; x+=8)
				{
					// Read the first group of 16 8-bit packed pixels
					row_epi16 = _mm_load_si128(line1ptr_epi16++);
					row1a_epi16 = _mm_unpacklo_epi8(row_epi16,zero_epi16);

					// Read the first group of 8 16-bit packed 12-bit pixels
					//row1a_epi16 = _mm_load_si128(line1ptr_epi16++);
					//g1 and r  g0 r0 g1 r1 g2 r2 g3 r3
					row1a_epi16 = _mm_shufflehi_epi16(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
					//g0 g1 r0 r1 g2 r2 g3 r3  _mm_shufflehi_epi16
					row1a_epi16 = _mm_shufflelo_epi16(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
					//g0 g1 r0 r1 g2 g3 r2 r3  _mm_shufflelo_epi16
					row1a_epi16 = _mm_shuffle_epi32(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 r0r1 r2r3  _mm_shuffle_epi32

					row1b_epi16 = _mm_unpackhi_epi8(row_epi16,zero_epi16);
					//row1b_epi16 = _mm_load_si128(line1ptr_epi16++);
					//g1 and r  g4 r4 g5 r5 g6 r6 g7 r7
					row1b_epi16 = _mm_shufflehi_epi16(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
					//g4 g5 r4 r5 g6 r6 g7 r7  _mm_shufflehi_epi16
					row1b_epi16 = _mm_shufflelo_epi16(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
					//g4 g5 r4 r5 g6 g7 r6 r7  _mm_shufflelo_epi16
					row1b_epi16 = _mm_shuffle_epi32(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
					//g4g5 g6g7 r4r5 r6r7  _mm_shuffle_epi32


					r_epi16 = 	_mm_unpackhi_epi32(row1a_epi16, row1b_epi16);
					//g0g1 g4g5 g2g3 g6g7  _mm_unpackhi_epi32
					r_epi16 = 	_mm_shuffle_epi32(r_epi16, _MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32

					g1_epi16 = 	_mm_unpacklo_epi32(row1a_epi16, row1b_epi16);
					//r0r1 r4r5 r2r3 r6r7  _mm_unpacklo_epi32
					g1_epi16 = 	_mm_shuffle_epi32(g1_epi16, _MM_SHUFFLE(3,1,2,0));
					//r0r1 r2r3 r4r5 r6r7  _mm_shuffle_epi32




					// Read the first group of 16 8-bit packed pixels
					row_epi16 = _mm_load_si128(line2ptr_epi16++);
					row2a_epi16 = _mm_unpacklo_epi8(row_epi16,zero_epi16);

					//row2a_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  b g b g b g b g
					row2a_epi16 = _mm_shufflehi_epi16(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
					row2a_epi16 = _mm_shufflelo_epi16(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
					row2a_epi16 = _mm_shuffle_epi32(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
					//b0b1 b2b3 g0g1 g2g3  _mm_shuffle_epi32

					row2b_epi16 = _mm_unpackhi_epi8(row_epi16,zero_epi16);
					//row2b_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  b g b g b g b g
					row2b_epi16 = _mm_shufflehi_epi16(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
					row2b_epi16 = _mm_shufflelo_epi16(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
					row2b_epi16 = _mm_shuffle_epi32(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
					//b4b5 b6b7 g4g5 g6g7  _mm_shuffle_epi32


					g2_epi16 = 	_mm_unpackhi_epi32(row2a_epi16, row2b_epi16);
					//b0b1 b4b5 b2b3 b6b7  _mm_unpackhi_epi32
					g2_epi16 = 	_mm_shuffle_epi32(g2_epi16, _MM_SHUFFLE(3,1,2,0));
					//b0b1 b2b3 b4b5 b6b7  _mm_shuffle_epi32


					b_epi16 = 	_mm_unpacklo_epi32(row2a_epi16, row2b_epi16);
					//g0g1 g4g5 g2g3 g6g7  _mm_unpacklo_epi32
					b_epi16 = 	_mm_shuffle_epi32(b_epi16, _MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32


					//*g_row_ptr++ = (g<<1)+1;
					g_epi16 = _mm_adds_epi16(g1_epi16,g2_epi16);
					temp_epi16 = _mm_slli_epi16(g_epi16, 1);
					temp_epi16 = _mm_adds_epi16(temp_epi16,one_epi16);
					_mm_store_si128(gptr_epi16++, temp_epi16);

					//*rg_row_ptr++ = (r<<1)-g+512;
					rg_epi16 = _mm_slli_epi16(r_epi16, 1);
					rg_epi16 = _mm_subs_epi16(rg_epi16, g_epi16);
					rg_epi16 = _mm_adds_epi16(rg_epi16,rounding_epi16);
					_mm_store_si128(rgptr_epi16++, rg_epi16);

					//*bg_row_ptr++ = (b<<1)-g+512;
					bg_epi16 = _mm_slli_epi16(b_epi16, 1);
					bg_epi16 = _mm_subs_epi16(bg_epi16, g_epi16);
					bg_epi16 = _mm_adds_epi16(bg_epi16,rounding_epi16);
					_mm_store_si128(bgptr_epi16++, bg_epi16);

					//*gdiff_row_ptr++ = (g1-g2+256)<<1;
					gdiff_epi16 = _mm_subs_epi16(g1_epi16, g2_epi16);
					gdiff_epi16 = _mm_adds_epi16(gdiff_epi16,rounding256_epi16);
					gdiff_epi16 = _mm_slli_epi16(gdiff_epi16, 1);
					_mm_store_si128(gdiffptr_epi16++, gdiff_epi16);



				/*	g1 = *line1++;
					r = *line1++;
					b = *line2++;
					g2 = *line2++;

					// 10 bit
					g = (g1+g2);
					*g_row_ptr++ = (g<<1)+1;
					*rg_row_ptr++ = (r<<1)-g+512;
					*bg_row_ptr++ = (b<<1)-g+512;
					*gdiff_row_ptr++ = (g1-g2+256)<<1;
					*/
				}
				break;

			case BAYER_FORMAT_BLU_GRN:
				for(x=0; x<width; x+=8)
				{
					// Read the first group of 16 8-bit packed pixels
					row_epi16 = _mm_load_si128(line1ptr_epi16++);
					row1a_epi16 = _mm_unpacklo_epi8(row_epi16,zero_epi16);

					// Read the first group of 8 16-bit packed 12-bit pixels
					//row1a_epi16 = _mm_load_si128(line1ptr_epi16++);
					//g1 and r  r0 g0 r1 g1 r2 g2 r3 g3
					row1a_epi16 = _mm_shufflehi_epi16(row1a_epi16,_MM_SHUFFLE(2,0,3,1));
					//g0 g1 r0 r1 r2 g2 r3 g3  _mm_shufflehi_epi16
					row1a_epi16 = _mm_shufflelo_epi16(row1a_epi16,_MM_SHUFFLE(2,0,3,1));
					//g0 g1 r0 r1 g2 g3 r2 r3  _mm_shufflelo_epi16
					row1a_epi16 = _mm_shuffle_epi32(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 r0r1 r2r3  _mm_shuffle_epi32

					row1b_epi16 = _mm_unpackhi_epi8(row_epi16,zero_epi16);
					//row1b_epi16 = _mm_load_si128(line1ptr_epi16++);
					//g1 and r  r4 g4 r5 g5 r6 g6 r7 g7
					row1b_epi16 = _mm_shufflehi_epi16(row1b_epi16,_MM_SHUFFLE(2,0,3,1));
					//g4 g5 r4 r5 r6 g6 r7 g7  _mm_shufflehi_epi16
					row1b_epi16 = _mm_shufflelo_epi16(row1b_epi16,_MM_SHUFFLE(2,0,3,1));
					//g4 g5 r4 r5 g6 g7 r6 r7  _mm_shufflelo_epi16
					row1b_epi16 = _mm_shuffle_epi32(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
					//g4g5 g6g7 r4r5 r6r7  _mm_shuffle_epi32


					b_epi16 = 	_mm_unpackhi_epi32(row1a_epi16, row1b_epi16);
					//g0g1 g4g5 g2g3 g6g7  _mm_unpackhi_epi32
					b_epi16 = 	_mm_shuffle_epi32(b_epi16, _MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32

					g1_epi16 = 	_mm_unpacklo_epi32(row1a_epi16, row1b_epi16);
					//r0r1 r4r5 r2r3 r6r7  _mm_unpacklo_epi32
					g1_epi16 = 	_mm_shuffle_epi32(g1_epi16, _MM_SHUFFLE(3,1,2,0));
					//r0r1 r2r3 r4r5 r6r7  _mm_shuffle_epi32




					// Read the first group of 16 8-bit packed pixels
					row_epi16 = _mm_load_si128(line2ptr_epi16++);
					row2a_epi16 = _mm_unpacklo_epi8(row_epi16,zero_epi16);

					//row2a_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  g b g b g b g b
					row2a_epi16 = _mm_shufflehi_epi16(row2a_epi16,_MM_SHUFFLE(2,0,3,1));
					row2a_epi16 = _mm_shufflelo_epi16(row2a_epi16,_MM_SHUFFLE(2,0,3,1));
					row2a_epi16 = _mm_shuffle_epi32(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
					//b0b1 b2b3 g0g1 g2g3  _mm_shuffle_epi32

					row2b_epi16 = _mm_unpackhi_epi8(row_epi16,zero_epi16);
					//row2b_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  g b g b g b g b
					row2b_epi16 = _mm_shufflehi_epi16(row2b_epi16,_MM_SHUFFLE(2,0,3,1));
					row2b_epi16 = _mm_shufflelo_epi16(row2b_epi16,_MM_SHUFFLE(2,0,3,1));
					row2b_epi16 = _mm_shuffle_epi32(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
					//b4b5 b6b7 g4g5 g6g7  _mm_shuffle_epi32


					g2_epi16 = 	_mm_unpackhi_epi32(row2a_epi16, row2b_epi16);
					//b0b1 b4b5 b2b3 b6b7  _mm_unpackhi_epi32
					g2_epi16 = 	_mm_shuffle_epi32(g2_epi16, _MM_SHUFFLE(3,1,2,0));
					//b0b1 b2b3 b4b5 b6b7  _mm_shuffle_epi32


					r_epi16 = 	_mm_unpacklo_epi32(row2a_epi16, row2b_epi16);
					//g0g1 g4g5 g2g3 g6g7  _mm_unpacklo_epi32
					r_epi16 = 	_mm_shuffle_epi32(r_epi16, _MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32


					//*g_row_ptr++ = (g<<1)+1;
					g_epi16 = _mm_adds_epi16(g1_epi16,g2_epi16);
					temp_epi16 = _mm_slli_epi16(g_epi16, 1);
					temp_epi16 = _mm_adds_epi16(temp_epi16,one_epi16);
					_mm_store_si128(gptr_epi16++, temp_epi16);

					//*rg_row_ptr++ = (r<<1)-g+512;
					rg_epi16 = _mm_slli_epi16(r_epi16, 1);
					rg_epi16 = _mm_subs_epi16(rg_epi16, g_epi16);
					rg_epi16 = _mm_adds_epi16(rg_epi16,rounding_epi16);
					_mm_store_si128(rgptr_epi16++, rg_epi16);

					//*bg_row_ptr++ = (b<<1)-g+512;
					bg_epi16 = _mm_slli_epi16(b_epi16, 1);
					bg_epi16 = _mm_subs_epi16(bg_epi16, g_epi16);
					bg_epi16 = _mm_adds_epi16(bg_epi16,rounding_epi16);
					_mm_store_si128(bgptr_epi16++, bg_epi16);

					//*gdiff_row_ptr++ = (g1-g2+256)<<1;
					gdiff_epi16 = _mm_subs_epi16(g1_epi16, g2_epi16);
					gdiff_epi16 = _mm_adds_epi16(gdiff_epi16,rounding256_epi16);
					gdiff_epi16 = _mm_slli_epi16(gdiff_epi16, 1);
					_mm_store_si128(gdiffptr_epi16++, gdiff_epi16);


				/*	b = *line1++;
					g1 = *line1++;
					g2 = *line2++;
					r = *line2++;

					// 10 bit
					g = (g1+g2);
					*g_row_ptr++ = (g<<1)+1;
					*rg_row_ptr++ = (r<<1)-g+512;
					*bg_row_ptr++ = (b<<1)-g+512;
					*gdiff_row_ptr++ = (g1-g2+256)<<1;
					*/
				}
				break;

			case BAYER_FORMAT_GRN_BLU:
				for(x=0; x<width; x+=8)
				{
					// Read the first group of 16 8-bit packed pixels
					row_epi16 = _mm_load_si128(line1ptr_epi16++);
					row1a_epi16 = _mm_unpacklo_epi8(row_epi16,zero_epi16);

					// Read the first group of 8 16-bit packed 12-bit pixels
					//row1a_epi16 = _mm_load_si128(line1ptr_epi16++);
					//g1 and r  g0 r0 g1 r1 g2 r2 g3 r3
					row1a_epi16 = _mm_shufflehi_epi16(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
					//g0 g1 r0 r1 g2 r2 g3 r3  _mm_shufflehi_epi16
					row1a_epi16 = _mm_shufflelo_epi16(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
					//g0 g1 r0 r1 g2 g3 r2 r3  _mm_shufflelo_epi16
					row1a_epi16 = _mm_shuffle_epi32(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 r0r1 r2r3  _mm_shuffle_epi32

					row1b_epi16 = _mm_unpackhi_epi8(row_epi16,zero_epi16);
					//row1b_epi16 = _mm_load_si128(line1ptr_epi16++);
					//g1 and r  g4 r4 g5 r5 g6 r6 g7 r7
					row1b_epi16 = _mm_shufflehi_epi16(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
					//g4 g5 r4 r5 g6 r6 g7 r7  _mm_shufflehi_epi16
					row1b_epi16 = _mm_shufflelo_epi16(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
					//g4 g5 r4 r5 g6 g7 r6 r7  _mm_shufflelo_epi16
					row1b_epi16 = _mm_shuffle_epi32(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
					//g4g5 g6g7 r4r5 r6r7  _mm_shuffle_epi32


					b_epi16 = 	_mm_unpackhi_epi32(row1a_epi16, row1b_epi16);
					//g0g1 g4g5 g2g3 g6g7  _mm_unpackhi_epi32
					b_epi16 = 	_mm_shuffle_epi32(b_epi16, _MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32

					g1_epi16 = 	_mm_unpacklo_epi32(row1a_epi16, row1b_epi16);
					//r0r1 r4r5 r2r3 r6r7  _mm_unpacklo_epi32
					g1_epi16 = 	_mm_shuffle_epi32(g1_epi16, _MM_SHUFFLE(3,1,2,0));
					//r0r1 r2r3 r4r5 r6r7  _mm_shuffle_epi32




					// Read the first group of 16 8-bit packed pixels
					row_epi16 = _mm_load_si128(line2ptr_epi16++);
					row2a_epi16 = _mm_unpacklo_epi8(row_epi16,zero_epi16);

					//row2a_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  b g b g b g b g
					row2a_epi16 = _mm_shufflehi_epi16(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
					row2a_epi16 = _mm_shufflelo_epi16(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
					row2a_epi16 = _mm_shuffle_epi32(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
					//b0b1 b2b3 g0g1 g2g3  _mm_shuffle_epi32

					row2b_epi16 = _mm_unpackhi_epi8(row_epi16,zero_epi16);
					//row2b_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  b g b g b g b g
					row2b_epi16 = _mm_shufflehi_epi16(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
					row2b_epi16 = _mm_shufflelo_epi16(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
					row2b_epi16 = _mm_shuffle_epi32(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
					//b4b5 b6b7 g4g5 g6g7  _mm_shuffle_epi32


					g2_epi16 = 	_mm_unpackhi_epi32(row2a_epi16, row2b_epi16);
					//b0b1 b4b5 b2b3 b6b7  _mm_unpackhi_epi32
					g2_epi16 = 	_mm_shuffle_epi32(g2_epi16, _MM_SHUFFLE(3,1,2,0));
					//b0b1 b2b3 b4b5 b6b7  _mm_shuffle_epi32


					r_epi16 = 	_mm_unpacklo_epi32(row2a_epi16, row2b_epi16);
					//g0g1 g4g5 g2g3 g6g7  _mm_unpacklo_epi32
					r_epi16 = 	_mm_shuffle_epi32(r_epi16, _MM_SHUFFLE(3,1,2,0));
					//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32


					//*g_row_ptr++ = (g<<1)+1;
					g_epi16 = _mm_adds_epi16(g1_epi16,g2_epi16);
					temp_epi16 = _mm_slli_epi16(g_epi16, 1);
					temp_epi16 = _mm_adds_epi16(temp_epi16,one_epi16);
					_mm_store_si128(gptr_epi16++, temp_epi16);

					//*rg_row_ptr++ = (r<<1)-g+512;
					rg_epi16 = _mm_slli_epi16(r_epi16, 1);
					rg_epi16 = _mm_subs_epi16(rg_epi16, g_epi16);
					rg_epi16 = _mm_adds_epi16(rg_epi16,rounding_epi16);
					_mm_store_si128(rgptr_epi16++, rg_epi16);

					//*bg_row_ptr++ = (b<<1)-g+512;
					bg_epi16 = _mm_slli_epi16(b_epi16, 1);
					bg_epi16 = _mm_subs_epi16(bg_epi16, g_epi16);
					bg_epi16 = _mm_adds_epi16(bg_epi16,rounding_epi16);
					_mm_store_si128(bgptr_epi16++, bg_epi16);

					//*gdiff_row_ptr++ = (g1-g2+256)<<1;
					gdiff_epi16 = _mm_subs_epi16(g1_epi16, g2_epi16);
					gdiff_epi16 = _mm_adds_epi16(gdiff_epi16,rounding256_epi16);
					gdiff_epi16 = _mm_slli_epi16(gdiff_epi16, 1);
					_mm_store_si128(gdiffptr_epi16++, gdiff_epi16);


				/*	g1 = *line1++;
					b = *line1++;
					r = *line2++;
					g2 = *line2++;

					// 10 bit
					g = (g1+g2);
					*g_row_ptr++ = (g<<1)+1;
					*rg_row_ptr++ = (r<<1)-g+512;
					*bg_row_ptr++ = (b<<1)-g+512;
					*gdiff_row_ptr++ = (g1-g2+256)<<1;
					*/
				}
				break;

		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch;// - width;
		rg_row_ptr += byr1_pitch;// - width;
		bg_row_ptr += byr1_pitch;// - width;
		gdiff_row_ptr += byr1_pitch;// - width;
	}

	// Set the image parameters for each channel
	for (i = 0; i < 4; i++)
	{
		IMAGE *image = frame->channel[i];
		int band;

		// Set the image scale
		for (band = 0; band < IMAGE_NUM_BANDS; band++)
			image->scale[band] = 1;

		// Set the pixel type
		image->pixel_type[0] = PIXEL_TYPE_16S;
	}
}


/* ---- ConvertBYR2ToFrame16s_sse2 ---- */
void ConvertBYR2ToFrame16s_sse2(uint8_t *data, int pitch, FRAME *frame, uint8_t *buffer)
{
	IMAGE *g_image;
	IMAGE *rg_diff_image;
	IMAGE *bg_diff_image;
	IMAGE *gdiff_image;
	PIXEL *byr2_row_ptr;
	PIXEL *g_row_ptr;
	PIXEL *gdiff_row_ptr;
	PIXEL *rg_row_ptr;
	PIXEL *bg_row_ptr;
	int byr1_pitch;
	int width;
	int height;
	int display_height;
	int row;
	int i,x;
#if BYR2_USE_GAMMA_TABLE
	unsigned short gamma12bit[4096];
#endif

	// Process 16 bytes each of luma and chroma per loop iteration
	//const int column_step = 2 * sizeof(__m64);

	// Column at which post processing must begin
	//int post_column;

	if (frame == NULL) return;

	// The frame format should be four channels of RGBA
	assert(frame->num_channels == 4);
	assert(frame->format == FRAME_FORMAT_RGBA);

	g_image = frame->channel[0];					// Get the individual planes
#if BYR2_SWAP_R_B
	rg_diff_image = frame->channel[2];
	bg_diff_image = frame->channel[1];
#else
	rg_diff_image = frame->channel[1];
	bg_diff_image = frame->channel[2];
#endif
	gdiff_image = frame->channel[3];

	byr2_row_ptr = (PIXEL *)data;					// Pointers to the rows
	g_row_ptr = g_image->band[0];
	rg_row_ptr = rg_diff_image->band[0];
	bg_row_ptr = bg_diff_image->band[0];
	gdiff_row_ptr = gdiff_image->band[0];

	byr1_pitch = g_image->pitch/sizeof(PIXEL16S);

	width = g_image->width;							// Dimensions of the luma image
	height = g_image->height;
	display_height = frame->display_height;

	//post_column = width - (width % column_step);

	// The output pitch should be a positive number (no image inversion)
	assert(byr1_pitch > 0);

	// for the SEQ speed test on my 2.5 P4 I get 56fps this the C code.
#if BYR2_USE_GAMMA_TABLE

 #define BYR2_GAMMATABLE(x,y)  (  (int)(pow( (double)(x)/4095.0, (y) )*1023.0)  )

// #define BYR2_GAMMA2(x)  ((x)>>2)
#define BYR2_GAMMA2(x)  ( gamma12bit[(x)] )
//#define BYR2_GAMMA2(x)  (  (int)(pow( double(x)/4096.0, 1.0/2.0 )*256.0)  )
//inline int BYR2_GAMMA2(int x)  {  int v = 4095-(int)(x);  return ((4095 - ((v*v)>>12))>>4);  }

	{
		int blacklevel = 0;//100;
		float fgamma = 2.2;

		for(i=0;i<4096;i++)
		{
			int j = (i - blacklevel)*4096/(4096-blacklevel);
			if(j<0) j=0;
			gamma12bit[i] = BYR2_GAMMATABLE(j, 1.0/fgamma);
		}
	}

	{
	#define LINMAX 40
		float linearmax = (float)gamma12bit[LINMAX];
		float linearstep = linearmax/(float)LINMAX;
		float accum = 0.0;

		for(i=0; i<40; i++)
		{
			gamma12bit[i] = accum;
			accum += linearstep;
		}
	}

	for (row = 0; row < display_height; row++)
	{
		PIXEL g, g1, g2, r, b;
		PIXEL *line1,*line2;

		line1 = &byr2_row_ptr[row * pitch/2];
		line2 = line1 + (pitch>>2);

		for(x=0; x<width; x++)
		{
		/*	g1 = *line1++ >> 2;
			r = *line1++ >> 2;
			b = *line2++ >> 2;
			g2 = *line2++ >> 2;*/
		#if BYR2_HORIZONTAL_BAYER_SHIFT
			r= BYR2_GAMMA2(*line1++);
			g1 = BYR2_GAMMA2(*line1++);
			g2 = BYR2_GAMMA2(*line2++);
			b= BYR2_GAMMA2(*line2++);
		#else
			g1= BYR2_GAMMA2(*line1++);
			r = BYR2_GAMMA2(*line1++);
			b = BYR2_GAMMA2(*line2++);
			g2= BYR2_GAMMA2(*line2++);
		#endif

			/* 10 bit */
			g = (g1+g2)>>1;
			*g_row_ptr++ = g;
			*rg_row_ptr++ = ((r-g)>>1)+512;
			*bg_row_ptr++ = ((b-g)>>1)+512;
			*gdiff_row_ptr++ = (g1-g2+1024)>>1;
		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch - width;
		rg_row_ptr += byr1_pitch - width;
		bg_row_ptr += byr1_pitch - width;
		gdiff_row_ptr += byr1_pitch - width;
	}
	for (; row < height; row++)
	{
		PIXEL g, g1, g2, r, b;
		PIXEL *line1,*line2;

		for(x=0; x<width; x++)
		{
			*g_row_ptr++ = 0;
			*rg_row_ptr++ = 0;
			*bg_row_ptr++ = 0;
			*gdiff_row_ptr++ = 0;
		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch - width;
		rg_row_ptr += byr1_pitch - width;
		bg_row_ptr += byr1_pitch - width;
		gdiff_row_ptr += byr1_pitch - width;
	}


#else

	// for the SEQ speed test on my 2.5 P4 I get 65fps in the SSE2 code.
	for (row = 0; row < display_height; row++)
	{

		PIXEL *line1 = &byr2_row_ptr[row * pitch/2];
		PIXEL *line2 = line1 + (pitch>>2);

		__m128i *line1ptr_epi16 = (__m128i *)line1;
		__m128i *line2ptr_epi16 = (__m128i *)line2;
		__m128i *gptr_epi16 = (__m128i *)g_row_ptr;
		__m128i *gdiffptr_epi16 = (__m128i *)gdiff_row_ptr;
		__m128i *rgptr_epi16 = (__m128i *)rg_row_ptr;
		__m128i *bgptr_epi16 = (__m128i *)bg_row_ptr;

		__m128i row1a_epi16;
		__m128i row2a_epi16;
		__m128i row1b_epi16;
		__m128i row2b_epi16;

		__m128i g1_epi16;
		__m128i g2_epi16;
		__m128i r_epi16;
		__m128i b_epi16;

		__m128i g_epi16;
		__m128i gdiff_epi16;
		__m128i rg_epi16;
		__m128i bg_epi16;

		const __m128i rounding_epi16 = _mm_set1_epi16(512);


		for(x=0; x<width; x+=8)
		{
			// Read the first group of 8 16-bit packed 12-bit pixels
			row1a_epi16 = _mm_load_si128(line1ptr_epi16++);
			//g1 and r  g0 r0 g1 r1 g2 r2 g3 r3
			row1a_epi16 = _mm_shufflehi_epi16(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
			//g0 g1 r0 r1 g2 r2 g3 r3  _mm_shufflehi_epi16
			row1a_epi16 = _mm_shufflelo_epi16(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
			//g0 g1 r0 r1 g2 g3 r2 r3  _mm_shufflelo_epi16
			row1a_epi16 = _mm_shuffle_epi32(row1a_epi16,_MM_SHUFFLE(3,1,2,0));
			//g0g1 g2g3 r0r1 r2r3  _mm_shuffle_epi32

			row1b_epi16 = _mm_load_si128(line1ptr_epi16++);
			//g1 and r  g4 r4 g5 r5 g6 r6 g7 r7
			row1b_epi16 = _mm_shufflehi_epi16(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
			//g4 g5 r4 r5 g6 r6 g7 r7  _mm_shufflehi_epi16
			row1b_epi16 = _mm_shufflelo_epi16(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
			//g4 g5 r4 r5 g6 g7 r6 r7  _mm_shufflelo_epi16
			row1b_epi16 = _mm_shuffle_epi32(row1b_epi16,_MM_SHUFFLE(3,1,2,0));
			//g4g5 g6g7 r4r5 r6r7  _mm_shuffle_epi32

#if	BYR2_HORIZONTAL_BAYER_SHIFT
			g1_epi16 = 	_mm_unpackhi_epi32(row1a_epi16, row1b_epi16);
			//g0g1 g4g5 g2g3 g6g7  _mm_unpackhi_epi32
			g1_epi16 = 	_mm_shuffle_epi32(g1_epi16, _MM_SHUFFLE(3,1,2,0));
			//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32

			r_epi16 = 	_mm_unpacklo_epi32(row1a_epi16, row1b_epi16);
			//r0r1 r4r5 r2r3 r6r7  _mm_unpacklo_epi32
			r_epi16 = 	_mm_shuffle_epi32(r_epi16, _MM_SHUFFLE(3,1,2,0));
			//r0r1 r2r3 r4r5 r6r7  _mm_shuffle_epi32
#else
			r_epi16 = 	_mm_unpackhi_epi32(row1a_epi16, row1b_epi16);
			//g0g1 g4g5 g2g3 g6g7  _mm_unpackhi_epi32
			r_epi16 = 	_mm_shuffle_epi32(r_epi16, _MM_SHUFFLE(3,1,2,0));
			//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32

			g1_epi16 = 	_mm_unpacklo_epi32(row1a_epi16, row1b_epi16);
			//r0r1 r4r5 r2r3 r6r7  _mm_unpacklo_epi32
			g1_epi16 = 	_mm_shuffle_epi32(g1_epi16, _MM_SHUFFLE(3,1,2,0));
			//r0r1 r2r3 r4r5 r6r7  _mm_shuffle_epi32
#endif



			// Read the first group of 8 16-bit packed 12-bit pixels
			row2a_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  b g b g b g b g
			row2a_epi16 = _mm_shufflehi_epi16(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
			row2a_epi16 = _mm_shufflelo_epi16(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
			row2a_epi16 = _mm_shuffle_epi32(row2a_epi16,_MM_SHUFFLE(3,1,2,0));
			//b0b1 b2b3 g0g1 g2g3  _mm_shuffle_epi32

			row2b_epi16 = _mm_load_si128(line2ptr_epi16++);  //b and g2  b g b g b g b g
			row2b_epi16 = _mm_shufflehi_epi16(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
			row2b_epi16 = _mm_shufflelo_epi16(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
			row2b_epi16 = _mm_shuffle_epi32(row2b_epi16,_MM_SHUFFLE(3,1,2,0));
			//b4b5 b6b7 g4g5 g6g7  _mm_shuffle_epi32


#if	BYR2_HORIZONTAL_BAYER_SHIFT
			b_epi16 = 	_mm_unpackhi_epi32(row2a_epi16, row2b_epi16);
			//b0b1 b4b5 b2b3 b6b7  _mm_unpackhi_epi32
			b_epi16 = 	_mm_shuffle_epi32(b_epi16, _MM_SHUFFLE(3,1,2,0));
			//b0b1 b2b3 b4b5 b6b7  _mm_shuffle_epi32

			g2_epi16 = 	_mm_unpacklo_epi32(row2a_epi16, row2b_epi16);
			//g0g1 g4g5 g2g3 g6g7  _mm_unpacklo_epi32
			g2_epi16 = 	_mm_shuffle_epi32(g2_epi16, _MM_SHUFFLE(3,1,2,0));
			//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32
#else
			g2_epi16 = 	_mm_unpackhi_epi32(row2a_epi16, row2b_epi16);
			//b0b1 b4b5 b2b3 b6b7  _mm_unpackhi_epi32
			g2_epi16 = 	_mm_shuffle_epi32(g2_epi16, _MM_SHUFFLE(3,1,2,0));
			//b0b1 b2b3 b4b5 b6b7  _mm_shuffle_epi32

			b_epi16 = 	_mm_unpacklo_epi32(row2a_epi16, row2b_epi16);
			//g0g1 g4g5 g2g3 g6g7  _mm_unpacklo_epi32
			b_epi16 = 	_mm_shuffle_epi32(b_epi16, _MM_SHUFFLE(3,1,2,0));
			//g0g1 g2g3 g4g5 g6g7  _mm_shuffle_epi32
#endif

			g1_epi16 = _mm_srai_epi16(g1_epi16, 2);
			g2_epi16 = _mm_srai_epi16(g2_epi16, 2);
			r_epi16 = _mm_srai_epi16(r_epi16, 2);
			b_epi16 = _mm_srai_epi16(b_epi16, 2);

			g_epi16 = _mm_adds_epi16(g1_epi16,g2_epi16);
			g_epi16 = _mm_srai_epi16(g_epi16, 1);
			_mm_store_si128(gptr_epi16++, g_epi16);

			rg_epi16 = _mm_subs_epi16(r_epi16, g_epi16);
			rg_epi16 = _mm_srai_epi16(rg_epi16, 1);
			rg_epi16 = _mm_adds_epi16(rg_epi16,rounding_epi16);
			_mm_store_si128(rgptr_epi16++, rg_epi16);

			bg_epi16 = _mm_subs_epi16(b_epi16, g_epi16);
			bg_epi16 = _mm_srai_epi16(bg_epi16, 1);
			bg_epi16 = _mm_adds_epi16(bg_epi16,rounding_epi16);
			_mm_store_si128(bgptr_epi16++, bg_epi16);

			gdiff_epi16 = _mm_subs_epi16(g1_epi16, g2_epi16);
			gdiff_epi16 = _mm_adds_epi16(gdiff_epi16,rounding_epi16);
			gdiff_epi16 = _mm_adds_epi16(gdiff_epi16,rounding_epi16);
			gdiff_epi16 = _mm_srai_epi16(gdiff_epi16, 1);
			_mm_store_si128(gdiffptr_epi16++, gdiff_epi16);



		/*	g1 = *line1++ >> 2;
			r = *line1++ >> 2;
			b = *line2++ >> 2;
			g2 = *line2++ >> 2;

			// 10 bit
			g = (g1+g2)>>1;
			*g_row_ptr++ = g;
			*rg_row_ptr++ = ((r-g)>>1)+512;
			*bg_row_ptr++ = ((b-g)>>1)+512;
			*gdiff_row_ptr++ = (g1-g2+1024)>>1;
			*/
		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch;// - width;
		rg_row_ptr += byr1_pitch;// - width;
		bg_row_ptr += byr1_pitch;// - width;
		gdiff_row_ptr += byr1_pitch;// - width;
	}
#endif


	// Set the image parameters for each channel
	for (i = 0; i < 4; i++)
	{
		IMAGE *image = frame->channel[i];
		int band;

		// Set the image scale
		for (band = 0; band < IMAGE_NUM_BANDS; band++)
			image->scale[band] = 1;

		// Set the pixel type
		image->pixel_type[0] = PIXEL_TYPE_16S;
	}
}


/* ---- ConvertPackedToBYR2_sse2 ---- */
int ConvertPackedToBYR2_sse2(int width, int height, uint32_t *uncompressed_chunk, uint32_t uncompressed_size, uint8_t *output_buffer, int output_pitch, unsigned short *curve)
{
	int row, x;	

	if (uncompressed_size < ((uint32_t)width * height * 4 * 3/2)) {
		// Not the correct data format
		return 0;
	}

	for (row = 0; row < height; row++)
	{
		PIXEL16U *dptrRG, *dptrGB;
		uint8_t *outB, *outN;

		dptrRG = (PIXEL16U *)output_buffer;
		dptrRG += row * (width*4);
		dptrGB = dptrRG;
		dptrGB += (width*2);

		outB = (uint8_t *)uncompressed_chunk;
		outB += row * width * 4 * 3/2; //12-bit
		outN = outB;
		outN += width * 4;

		{
			__m128i gA1_epi16;
			__m128i gA2_epi16;
			__m128i gA3_epi16;
			__m128i gA4_epi16;

			__m128i gB1_epi16;
			__m128i gB2_epi16;
			__m128i gB3_epi16;
			__m128i gB4_epi16;

			__m128i r1_epi16;
			__m128i r2_epi16;
			__m128i r3_epi16;
			__m128i r4_epi16;

			__m128i b1_epi16;
			__m128i b2_epi16;
			__m128i b3_epi16;
			__m128i b4_epi16;

			__m128i B1_epi16;
			__m128i N1_epi16;
			__m128i B2_epi16;
			__m128i N2_epi16;
			__m128i B3_epi16;
			__m128i N3_epi16;
			__m128i B4_epi16;
			__m128i N4_epi16;
			__m128i zero = _mm_set1_epi16(0);
			__m128i MaskUp = _mm_set1_epi16(0xf0f0);
			__m128i MaskDn = _mm_set1_epi16(0x0f0f);

			__m128i *dstRG_epi16 = (__m128i *)dptrRG;
			__m128i *dstGB_epi16 = (__m128i *)dptrGB;
			__m128i *outBr_epi16 = (__m128i *)outB;
			__m128i *outNr_epi16 = (__m128i *)outN;
			__m128i *outBgA_epi16;
			__m128i *outNgA_epi16;
			__m128i *outBgB_epi16;
			__m128i *outNgB_epi16;
			__m128i *outBb_epi16;
			__m128i *outNb_epi16;

			outB += width;
			outN += width>>1;
			outBgA_epi16 = (__m128i *)outB;
			outNgA_epi16 = (__m128i *)outN;

			outB += width;
			outN += width>>1;
			outBgB_epi16 = (__m128i *)outB;
			outNgB_epi16 = (__m128i *)outN;

			outB += width;
			outN += width>>1;
			outBb_epi16 = (__m128i *)outB;
			outNb_epi16 = (__m128i *)outN;


			for(x=0; x<width; x+=32)
			{
				B1_epi16 = _mm_loadu_si128(outBr_epi16++);
				B2_epi16 = _mm_loadu_si128(outBr_epi16++);
				N1_epi16 = _mm_loadu_si128(outNr_epi16++);

				N2_epi16 = _mm_and_si128(N1_epi16, MaskDn);
				N1_epi16 = _mm_and_si128(N1_epi16, MaskUp);
				N1_epi16 = _mm_srli_epi16(N1_epi16, 4);

				N3_epi16 = _mm_unpacklo_epi8(N2_epi16, N1_epi16);
				N4_epi16 = _mm_unpackhi_epi8(N2_epi16, N1_epi16);

				r4_epi16 = _mm_unpackhi_epi8 (N4_epi16, zero);
				r3_epi16 = _mm_unpacklo_epi8 (N4_epi16, zero);
				r2_epi16 = _mm_unpackhi_epi8 (N3_epi16, zero);
				r1_epi16 = _mm_unpacklo_epi8 (N3_epi16, zero);

				B4_epi16 = _mm_unpackhi_epi8 (B2_epi16, zero);
				B3_epi16 = _mm_unpacklo_epi8 (B2_epi16, zero);
				B2_epi16 = _mm_unpackhi_epi8 (B1_epi16, zero);
				B1_epi16 = _mm_unpacklo_epi8 (B1_epi16, zero);

				B4_epi16 = _mm_slli_epi16(B4_epi16, 4);
				B3_epi16 = _mm_slli_epi16(B3_epi16, 4);
				B2_epi16 = _mm_slli_epi16(B2_epi16, 4);
				B1_epi16 = _mm_slli_epi16(B1_epi16, 4);

				r1_epi16 = _mm_or_si128(r1_epi16, B1_epi16);
				r2_epi16 = _mm_or_si128(r2_epi16, B2_epi16);
				r3_epi16 = _mm_or_si128(r3_epi16, B3_epi16);
				r4_epi16 = _mm_or_si128(r4_epi16, B4_epi16);

				r1_epi16 = _mm_slli_epi16(r1_epi16, 4);
				r2_epi16 = _mm_slli_epi16(r2_epi16, 4);
				r3_epi16 = _mm_slli_epi16(r3_epi16, 4);
				r4_epi16 = _mm_slli_epi16(r4_epi16, 4);




				B1_epi16 = _mm_loadu_si128(outBgA_epi16++);
				B2_epi16 = _mm_loadu_si128(outBgA_epi16++);
				N1_epi16 = _mm_loadu_si128(outNgA_epi16++);

				N2_epi16 = _mm_and_si128(N1_epi16, MaskDn);
				N1_epi16 = _mm_and_si128(N1_epi16, MaskUp);
				N1_epi16 = _mm_srli_epi16(N1_epi16, 4);

				N3_epi16 = _mm_unpacklo_epi8(N2_epi16, N1_epi16);
				N4_epi16 = _mm_unpackhi_epi8(N2_epi16, N1_epi16);

				gA4_epi16 = _mm_unpackhi_epi8 (N4_epi16, zero);
				gA3_epi16 = _mm_unpacklo_epi8 (N4_epi16, zero);
				gA2_epi16 = _mm_unpackhi_epi8 (N3_epi16, zero);
				gA1_epi16 = _mm_unpacklo_epi8 (N3_epi16, zero);

				B4_epi16 = _mm_unpackhi_epi8 (B2_epi16, zero);
				B3_epi16 = _mm_unpacklo_epi8 (B2_epi16, zero);
				B2_epi16 = _mm_unpackhi_epi8 (B1_epi16, zero);
				B1_epi16 = _mm_unpacklo_epi8 (B1_epi16, zero);

				B4_epi16 = _mm_slli_epi16(B4_epi16, 4);
				B3_epi16 = _mm_slli_epi16(B3_epi16, 4);
				B2_epi16 = _mm_slli_epi16(B2_epi16, 4);
				B1_epi16 = _mm_slli_epi16(B1_epi16, 4);

				gA1_epi16 = _mm_or_si128(gA1_epi16, B1_epi16);
				gA2_epi16 = _mm_or_si128(gA2_epi16, B2_epi16);
				gA3_epi16 = _mm_or_si128(gA3_epi16, B3_epi16);
				gA4_epi16 = _mm_or_si128(gA4_epi16, B4_epi16);

				gA1_epi16 = _mm_slli_epi16(gA1_epi16, 4);
				gA2_epi16 = _mm_slli_epi16(gA2_epi16, 4);
				gA3_epi16 = _mm_slli_epi16(gA3_epi16, 4);
				gA4_epi16 = _mm_slli_epi16(gA4_epi16, 4);


				_mm_store_si128(dstRG_epi16++, _mm_unpacklo_epi16(r1_epi16, gA1_epi16));
				_mm_store_si128(dstRG_epi16++, _mm_unpackhi_epi16(r1_epi16, gA1_epi16));
				_mm_store_si128(dstRG_epi16++, _mm_unpacklo_epi16(r2_epi16, gA2_epi16));
				_mm_store_si128(dstRG_epi16++, _mm_unpackhi_epi16(r2_epi16, gA2_epi16));
				_mm_store_si128(dstRG_epi16++, _mm_unpacklo_epi16(r3_epi16, gA3_epi16));
				_mm_store_si128(dstRG_epi16++, _mm_unpackhi_epi16(r3_epi16, gA3_epi16));
				_mm_store_si128(dstRG_epi16++, _mm_unpacklo_epi16(r4_epi16, gA4_epi16));
				_mm_store_si128(dstRG_epi16++, _mm_unpackhi_epi16(r4_epi16, gA4_epi16));


				B1_epi16 = _mm_loadu_si128(outBgB_epi16++);
				B2_epi16 = _mm_loadu_si128(outBgB_epi16++);
				N1_epi16 = _mm_loadu_si128(outNgB_epi16++);

				N2_epi16 = _mm_and_si128(N1_epi16, MaskDn);
				N1_epi16 = _mm_and_si128(N1_epi16, MaskUp);
				N1_epi16 = _mm_srli_epi16(N1_epi16, 4);

				N3_epi16 = _mm_unpacklo_epi8(N2_epi16, N1_epi16);
				N4_epi16 = _mm_unpackhi_epi8(N2_epi16, N1_epi16);

				gB4_epi16 = _mm_unpackhi_epi8 (N4_epi16, zero);
				gB3_epi16 = _mm_unpacklo_epi8 (N4_epi16, zero);
				gB2_epi16 = _mm_unpackhi_epi8 (N3_epi16, zero);
				gB1_epi16 = _mm_unpacklo_epi8 (N3_epi16, zero);

				B4_epi16 = _mm_unpackhi_epi8 (B2_epi16, zero);
				B3_epi16 = _mm_unpacklo_epi8 (B2_epi16, zero);
				B2_epi16 = _mm_unpackhi_epi8 (B1_epi16, zero);
				B1_epi16 = _mm_unpacklo_epi8 (B1_epi16, zero);

				B4_epi16 = _mm_slli_epi16(B4_epi16, 4);
				B3_epi16 = _mm_slli_epi16(B3_epi16, 4);
				B2_epi16 = _mm_slli_epi16(B2_epi16, 4);
				B1_epi16 = _mm_slli_epi16(B1_epi16, 4);

				gB1_epi16 = _mm_or_si128(gB1_epi16, B1_epi16);
				gB2_epi16 = _mm_or_si128(gB2_epi16, B2_epi16);
				gB3_epi16 = _mm_or_si128(gB3_epi16, B3_epi16);
				gB4_epi16 = _mm_or_si128(gB4_epi16, B4_epi16);

				gB1_epi16 = _mm_slli_epi16(gB1_epi16, 4);
				gB2_epi16 = _mm_slli_epi16(gB2_epi16, 4);
				gB3_epi16 = _mm_slli_epi16(gB3_epi16, 4);
				gB4_epi16 = _mm_slli_epi16(gB4_epi16, 4);




				B1_epi16 = _mm_loadu_si128(outBb_epi16++);
				B2_epi16 = _mm_loadu_si128(outBb_epi16++);
				N1_epi16 = _mm_loadu_si128(outNb_epi16++);

				N2_epi16 = _mm_and_si128(N1_epi16, MaskDn);
				N1_epi16 = _mm_and_si128(N1_epi16, MaskUp);
				N1_epi16 = _mm_srli_epi16(N1_epi16, 4);

				N3_epi16 = _mm_unpacklo_epi8(N2_epi16, N1_epi16);
				N4_epi16 = _mm_unpackhi_epi8(N2_epi16, N1_epi16);

				b4_epi16 = _mm_unpackhi_epi8 (N4_epi16, zero);
				b3_epi16 = _mm_unpacklo_epi8 (N4_epi16, zero);
				b2_epi16 = _mm_unpackhi_epi8 (N3_epi16, zero);
				b1_epi16 = _mm_unpacklo_epi8 (N3_epi16, zero);

				B4_epi16 = _mm_unpackhi_epi8 (B2_epi16, zero);
				B3_epi16 = _mm_unpacklo_epi8 (B2_epi16, zero);
				B2_epi16 = _mm_unpackhi_epi8 (B1_epi16, zero);
				B1_epi16 = _mm_unpacklo_epi8 (B1_epi16, zero);

				B4_epi16 = _mm_slli_epi16(B4_epi16, 4);
				B3_epi16 = _mm_slli_epi16(B3_epi16, 4);
				B2_epi16 = _mm_slli_epi16(B2_epi16, 4);
				B1_epi16 = _mm_slli_epi16(B1_epi16, 4);

				b1_epi16 = _mm_or_si128(b1_epi16, B1_epi16);
				b2_epi16 = _mm_or_si128(b2_epi16, B2_epi16);
				b3_epi16 = _mm_or_si128(b3_epi16, B3_epi16);
				b4_epi16 = _mm_or_si128(b4_epi16, B4_epi16);

				b1_epi16 = _mm_slli_epi16(b1_epi16, 4);
				b2_epi16 = _mm_slli_epi16(b2_epi16, 4);
				b3_epi16 = _mm_slli_epi16(b3_epi16, 4);
				b4_epi16 = _mm_slli_epi16(b4_epi16, 4);



				_mm_store_si128(dstGB_epi16++, _mm_unpacklo_epi16(gB1_epi16, b1_epi16));
				_mm_store_si128(dstGB_epi16++, _mm_unpackhi_epi16(gB1_epi16, b1_epi16));
				_mm_store_si128(dstGB_epi16++, _mm_unpacklo_epi16(gB2_epi16, b2_epi16));
				_mm_store_si128(dstGB_epi16++, _mm_unpackhi_epi16(gB2_epi16, b2_epi16));
				_mm_store_si128(dstGB_epi16++, _mm_unpacklo_epi16(gB3_epi16, b3_epi16));
				_mm_store_si128(dstGB_epi16++, _mm_unpackhi_epi16(gB3_epi16, b3_epi16));
				_mm_store_si128(dstGB_epi16++, _mm_unpacklo_epi16(gB4_epi16, b4_epi16));
				_mm_store_si128(dstGB_epi16++, _mm_unpackhi_epi16(gB4_epi16, b4_epi16));
			}
		}

		if(curve)
		{
			for(x=0; x<width*2; x++)
			{
				dptrRG[x] = curve[dptrRG[x]>>2];
				dptrGB[x] = curve[dptrGB[x]>>2];
			}
		}
	}

	return 0;
}


/* ---- ConvertPackedToBYR3_sse2 ---- */
int ConvertPackedToBYR3_sse2(int width, int height, uint32_t *uncompressed_chunk, uint32_t uncompressed_size, uint8_t *output_buffer, int output_pitch)
{
	int row, x;

	if (uncompressed_size < ((uint32_t)width * height * 4 * 3/2)) {
		// Not the correct data format
		return 0;
	}

	for (row = 0; row < height; row++)
	{
		PIXEL16U *dptr;
		uint8_t *outB, *outN;

		dptr = (PIXEL16U *)output_buffer;
		dptr += row * (width*4);

		outB = (uint8_t *)uncompressed_chunk;
		outB += row * width * 4 * 3/2; //12-bit
		outN = outB;
		outN += width * 4;

		{
			__m128i g1_epi16;
			__m128i g2_epi16;
			__m128i g3_epi16;
			__m128i g4_epi16;
			__m128i B1_epi16;
			__m128i N1_epi16;
			__m128i B2_epi16;
			__m128i N2_epi16;
			__m128i B3_epi16;
			__m128i N3_epi16;
			__m128i B4_epi16;
			__m128i N4_epi16;
			__m128i zero = _mm_set1_epi16(0);
			__m128i MaskUp = _mm_set1_epi16(0xf0f0);
			__m128i MaskDn = _mm_set1_epi16(0x0f0f);

			__m128i *dst_epi16 = (__m128i *)dptr;
			__m128i *outB_epi16 = (__m128i *)outB;
			__m128i *outN_epi16 = (__m128i *)outN;


			for(x=0; x<width*4; x+=32)
			{
				B1_epi16 = _mm_loadu_si128(outB_epi16++);
				B2_epi16 = _mm_loadu_si128(outB_epi16++);
				N1_epi16 = _mm_loadu_si128(outN_epi16++);

				N2_epi16 = _mm_and_si128(N1_epi16, MaskDn);
				N1_epi16 = _mm_and_si128(N1_epi16, MaskUp);
				N1_epi16 = _mm_srli_epi16(N1_epi16, 4);

				N3_epi16 = _mm_unpacklo_epi8(N2_epi16, N1_epi16);
				N4_epi16 = _mm_unpackhi_epi8(N2_epi16, N1_epi16);

				g4_epi16 = _mm_unpackhi_epi8 (N4_epi16, zero);
				g3_epi16 = _mm_unpacklo_epi8 (N4_epi16, zero);
				g2_epi16 = _mm_unpackhi_epi8 (N3_epi16, zero);
				g1_epi16 = _mm_unpacklo_epi8 (N3_epi16, zero);

				B4_epi16 = _mm_unpackhi_epi8 (B2_epi16, zero);
				B3_epi16 = _mm_unpacklo_epi8 (B2_epi16, zero);
				B2_epi16 = _mm_unpackhi_epi8 (B1_epi16, zero);
				B1_epi16 = _mm_unpacklo_epi8 (B1_epi16, zero);

				B4_epi16 = _mm_slli_epi16(B4_epi16, 4);
				B3_epi16 = _mm_slli_epi16(B3_epi16, 4);
				B2_epi16 = _mm_slli_epi16(B2_epi16, 4);
				B1_epi16 = _mm_slli_epi16(B1_epi16, 4);

				g1_epi16 = _mm_or_si128(g1_epi16, B1_epi16);
				g2_epi16 = _mm_or_si128(g2_epi16, B2_epi16);
				g3_epi16 = _mm_or_si128(g3_epi16, B3_epi16);
				g4_epi16 = _mm_or_si128(g4_epi16, B4_epi16);

				g1_epi16 = _mm_srli_epi16(g1_epi16, 2); //12-bit down 10-bit.
				g2_epi16 = _mm_srli_epi16(g2_epi16, 2);
				g3_epi16 = _mm_srli_epi16(g3_epi16, 2);
				g4_epi16 = _mm_srli_epi16(g4_epi16, 2);

				_mm_store_si128(dst_epi16++, g1_epi16);
				_mm_store_si128(dst_epi16++, g2_epi16);
				_mm_store_si128(dst_epi16++, g3_epi16);
				_mm_store_si128(dst_epi16++, g4_epi16);
			}
		}
	}

	return 0;
}


/* ---- ConvertBYR3ToPacked_sse2 ---- */
int ConvertBYR3ToPacked_sse2(uint8_t *data, int pitch, int width, int height, uint8_t *buffer)
{
	int row,x;


	for(row=0; row<height; row++)
	{
		PIXEL16U *sptr;
		uint8_t *outB, *outN;

		sptr = (PIXEL16U *)data;
		sptr += row * (pitch>>1);

		outB = (uint8_t *)buffer;
		outB += row * width * 4 * 3/2; //12-bit
		outN = outB;
		outN += width * 4;

		{
			__m128i g1_epi16;
			__m128i g2_epi16;
			__m128i g3_epi16;
			__m128i g4_epi16;
			__m128i B1_epi16;
			__m128i N1_epi16;
			__m128i B2_epi16;
			__m128i N2_epi16;
			__m128i B3_epi16;
			__m128i N3_epi16;
			__m128i B4_epi16;
			__m128i N4_epi16;
			__m128i MaskHi = _mm_set1_epi16(0x00f0);

			__m128i *src_epi16 = (__m128i *)sptr;
			__m128i *outB_epi16 = (__m128i *)outB;
			__m128i *outN_epi16 = (__m128i *)outN;


			for(x=0; x<width*4; x+=32)
			{
				// Read the first group of 8 16-bit packed 12-bit pixels
				g1_epi16 = _mm_load_si128(src_epi16++);
				g2_epi16 = _mm_load_si128(src_epi16++);
				g3_epi16 = _mm_load_si128(src_epi16++);
				g4_epi16 = _mm_load_si128(src_epi16++);

				// boost to 12-bit first
				g1_epi16 = _mm_slli_epi16(g1_epi16, 2);
				g2_epi16 = _mm_slli_epi16(g2_epi16, 2);
				g3_epi16 = _mm_slli_epi16(g3_epi16, 2);
				g4_epi16 = _mm_slli_epi16(g4_epi16, 2);

				B1_epi16 = _mm_srli_epi16(g1_epi16, 4);
				N1_epi16 = _mm_slli_epi16(g1_epi16, 4);
				B2_epi16 = _mm_srli_epi16(g2_epi16, 4);
				N2_epi16 = _mm_slli_epi16(g2_epi16, 4);
				B3_epi16 = _mm_srli_epi16(g3_epi16, 4);
				N3_epi16 = _mm_slli_epi16(g3_epi16, 4);
				B4_epi16 = _mm_srli_epi16(g4_epi16, 4);
				N4_epi16 = _mm_slli_epi16(g4_epi16, 4);

				N1_epi16 = _mm_and_si128(N1_epi16, MaskHi);
				N2_epi16 = _mm_and_si128(N2_epi16, MaskHi);
				N3_epi16 = _mm_and_si128(N3_epi16, MaskHi);
				N4_epi16 = _mm_and_si128(N4_epi16, MaskHi);

				B1_epi16 = _mm_packus_epi16(B1_epi16, B2_epi16);
				N1_epi16 = _mm_packus_epi16(N1_epi16, N2_epi16);

				B2_epi16 = _mm_packus_epi16(B3_epi16, B4_epi16);
				N2_epi16 = _mm_packus_epi16(N3_epi16, N4_epi16);

				N2_epi16 = _mm_srli_epi16(N2_epi16, 4);
				N1_epi16 = _mm_or_si128(N1_epi16, N2_epi16);

				_mm_store_si128(outB_epi16++, B1_epi16);
				_mm_store_si128(outB_epi16++, B2_epi16);
				_mm_store_si128(outN_epi16++, N1_epi16);
			}
		}
	}

	return 3 * width * 4 * height / 2;
}


/* ---- ConvertBYR4ToPacked_sse2 ---- */
int ConvertBYR4ToPacked_sse2(uint8_t *data, int pitch, int width, int height, uint8_t *buffer, int bayer_format)
{
	int row,x;


	for(row=0; row<height; row++)
	{
		PIXEL16U *sptr1, *sptr2;
		uint8_t *outB, *outN;
		uint8_t *outBR, *outNR;
		uint8_t *outBG1, *outNG1;
		uint8_t *outBG2, *outNG2;
		uint8_t *outBB, *outNB;

		sptr1 = (PIXEL16U *)data;
		sptr1 += row * (pitch>>1);
		sptr2 = sptr1 + (pitch>>2);

		outB = (uint8_t *)buffer;
		outB += row * width * 4 * 3/2; //12-bit
		outN = outB;
		outN += width * 4;

		outBR = outB;
		outBG1 = outBR + width;
		outBG2 = outBG1 + width;
		outBB = outBG2 + width;
		outNR = outBB + width;
		outNG1 = outNR + (width>>1);
		outNG2 = outNG1 + (width>>1);
		outNB = outNG2 + (width>>1);

		{
			__m128i rg_epi16;
			__m128i gb_epi16;
			__m128i gr_epi16;
			__m128i bg_epi16;
			__m128i t_epi16;
			__m128i r_epi16;
			__m128i g1_epi16;
			__m128i g2_epi16;
			__m128i b_epi16;
			__m128i Br_epi16;
			__m128i Bg1_epi16;
			__m128i Bg2_epi16;
			__m128i Bb_epi16;
			__m128i Nr_epi16;
			__m128i Ng1_epi16;
			__m128i Ng2_epi16;
			__m128i Nb_epi16;
			__m128i Brb_epi16;
			__m128i Bg1b_epi16;
			__m128i Bg2b_epi16;
			__m128i Bbb_epi16;
			__m128i Nra_epi16;
			__m128i Ng1a_epi16;
			__m128i Ng2a_epi16;
			__m128i Nba_epi16;
			__m128i Nrb_epi16;
			__m128i Ng1b_epi16;
			__m128i Ng2b_epi16;
			__m128i Nbb_epi16;
			__m128i Nrc_epi16;
			__m128i Ng1c_epi16;
			__m128i Ng2c_epi16;
			__m128i Nbc_epi16;
			__m128i Nrd_epi16;
			__m128i Ng1d_epi16;
			__m128i Ng2d_epi16;
			__m128i Nbd_epi16;
			__m128i ZeroHi = _mm_set1_epi32(0x0000ffff);
			__m128i MaskHi = _mm_set1_epi16(0x00f0);

			__m128i *src1_epi16 = (__m128i *)sptr1;
			__m128i *src2_epi16 = (__m128i *)sptr2;
			__m128i *outBR_epi16 = (__m128i *)outBR;
			__m128i *outBG1_epi16 = (__m128i *)outBG1;
			__m128i *outBG2_epi16 = (__m128i *)outBG2;
			__m128i *outBB_epi16 = (__m128i *)outBB;
			__m128i *outNR_epi16 = (__m128i *)outNR;
			__m128i *outNG1_epi16 = (__m128i *)outNG1;
			__m128i *outNG2_epi16 = (__m128i *)outNG2;
			__m128i *outNB_epi16 = (__m128i *)outNB;


			switch(bayer_format)
			{
				case BAYER_FORMAT_RED_GRN: //Red-grn phase
					for(x=0; x<width; x+=32) //R,G1,R,G1... G2,B,G2,B...
					{
					/*	int xx;
						sptr1 = (PIXEL16U *)src1_epi16;
						sptr2 = (PIXEL16U *)src2_epi16;
						for(xx=0;xx<32;xx++)
						{
							sptr1[xx*2] = (x+xx)<<4;
							sptr1[xx*2+1] = (x+xx)<<4;
							sptr2[xx*2] = (x+xx)<<4;
							sptr2[xx*2+1] = (x+xx)<<4;
						}*/

						rg_epi16 = _mm_load_si128(src1_epi16++);
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);	 //shift 16-bit to 12-bit
						g1_epi16 = _mm_srli_epi32(rg_epi16, 16);
						r_epi16 = _mm_and_si128(rg_epi16, ZeroHi);
						rg_epi16 = _mm_load_si128(src1_epi16++);
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(rg_epi16, 16);
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);
						t_epi16 = _mm_and_si128(rg_epi16, ZeroHi);
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);


						gb_epi16 = _mm_load_si128(src2_epi16++);
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);	 //shift 16-bit to 12-bit
						b_epi16 = _mm_srli_epi32(gb_epi16, 16);
						g2_epi16 = _mm_and_si128(gb_epi16, ZeroHi);
						gb_epi16 = _mm_load_si128(src2_epi16++);
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gb_epi16, 16);
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);
						t_epi16 = _mm_and_si128(gb_epi16, ZeroHi);
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);


						Br_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_and_si128(Nra_epi16, MaskHi); //0x00f0
						Bg1_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_and_si128(Ng1a_epi16, MaskHi); //0x00f0
						Bg2_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_and_si128(Ng2a_epi16, MaskHi); //0x00f0
						Bb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_and_si128(Nba_epi16, MaskHi); //0x00f0



						rg_epi16 = _mm_load_si128(src1_epi16++);
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);	 //shift 16-bit to 12-bit
						g1_epi16 = _mm_srli_epi32(rg_epi16, 16);
						r_epi16 = _mm_and_si128(rg_epi16, ZeroHi);
						rg_epi16 = _mm_load_si128(src1_epi16++);
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(rg_epi16, 16);
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);
						t_epi16 = _mm_and_si128(rg_epi16, ZeroHi);
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);


						gb_epi16 = _mm_load_si128(src2_epi16++);
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);	 //shift 16-bit to 12-bit
						b_epi16 = _mm_srli_epi32(gb_epi16, 16);
						g2_epi16 = _mm_and_si128(gb_epi16, ZeroHi);
						gb_epi16 = _mm_load_si128(src2_epi16++);
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gb_epi16, 16);
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);
						t_epi16 = _mm_and_si128(gb_epi16, ZeroHi);
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);

						Brb_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_and_si128(Nrb_epi16, MaskHi); //0x00f0
						Bg1b_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_and_si128(Ng1b_epi16, MaskHi); //0x00f0
						Bg2b_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_and_si128(Ng2b_epi16, MaskHi); //0x00f0
						Bbb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_and_si128(Nbb_epi16, MaskHi); //0x00f0


						Br_epi16 = _mm_packus_epi16(Br_epi16, Brb_epi16);
						Bg1_epi16 = _mm_packus_epi16(Bg1_epi16, Bg1b_epi16);
						Bg2_epi16 = _mm_packus_epi16(Bg2_epi16, Bg2b_epi16);
						Bb_epi16 = _mm_packus_epi16(Bb_epi16, Bbb_epi16);

						_mm_store_si128(outBR_epi16++, Br_epi16);
						_mm_store_si128(outBG1_epi16++, Bg1_epi16);
						_mm_store_si128(outBG2_epi16++, Bg2_epi16);
						_mm_store_si128(outBB_epi16++, Bb_epi16);

						Nrc_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Ng1c_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng2c_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Nbc_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);


						rg_epi16 = _mm_load_si128(src1_epi16++);
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);	 //shift 16-bit to 12-bit
						g1_epi16 = _mm_srli_epi32(rg_epi16, 16);
						r_epi16 = _mm_and_si128(rg_epi16, ZeroHi);
						rg_epi16 = _mm_load_si128(src1_epi16++);
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(rg_epi16, 16);
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);
						t_epi16 = _mm_and_si128(rg_epi16, ZeroHi);
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);


						gb_epi16 = _mm_load_si128(src2_epi16++);
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);	 //shift 16-bit to 12-bit
						b_epi16 = _mm_srli_epi32(gb_epi16, 16);
						g2_epi16 = _mm_and_si128(gb_epi16, ZeroHi);
						gb_epi16 = _mm_load_si128(src2_epi16++);
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gb_epi16, 16);
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);
						t_epi16 = _mm_and_si128(gb_epi16, ZeroHi);
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);

						Br_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_and_si128(Nra_epi16, MaskHi); //0x00f0
						Bg1_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_and_si128(Ng1a_epi16, MaskHi); //0x00f0
						Bg2_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_and_si128(Ng2a_epi16, MaskHi); //0x00f0
						Bb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_and_si128(Nba_epi16, MaskHi); //0x00f0



						rg_epi16 = _mm_load_si128(src1_epi16++);
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);	 //shift 16-bit to 12-bit
						g1_epi16 = _mm_srli_epi32(rg_epi16, 16);
						r_epi16 = _mm_and_si128(rg_epi16, ZeroHi);
						rg_epi16 = _mm_load_si128(src1_epi16++);
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(rg_epi16, 16);
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);
						t_epi16 = _mm_and_si128(rg_epi16, ZeroHi);
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);


						gb_epi16 = _mm_load_si128(src2_epi16++);
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);	 //shift 16-bit to 12-bit
						b_epi16 = _mm_srli_epi32(gb_epi16, 16);
						g2_epi16 = _mm_and_si128(gb_epi16, ZeroHi);
						gb_epi16 = _mm_load_si128(src2_epi16++);
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gb_epi16, 16);
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);
						t_epi16 = _mm_and_si128(gb_epi16, ZeroHi);
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);

						Brb_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_and_si128(Nrb_epi16, MaskHi); //0x00f0
						Bg1b_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_and_si128(Ng1b_epi16, MaskHi); //0x00f0
						Bg2b_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_and_si128(Ng2b_epi16, MaskHi); //0x00f0
						Bbb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_and_si128(Nbb_epi16, MaskHi); //0x00f0


						Br_epi16 = _mm_packus_epi16(Br_epi16, Brb_epi16);
						Bg1_epi16 = _mm_packus_epi16(Bg1_epi16, Bg1b_epi16);
						Bg2_epi16 = _mm_packus_epi16(Bg2_epi16, Bg2b_epi16);
						Bb_epi16 = _mm_packus_epi16(Bb_epi16, Bbb_epi16);

						_mm_store_si128(outBR_epi16++, Br_epi16);
						_mm_store_si128(outBG1_epi16++, Bg1_epi16);
						_mm_store_si128(outBG2_epi16++, Bg2_epi16);
						_mm_store_si128(outBB_epi16++, Bb_epi16);

						Nrd_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Ng1d_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng2d_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Nbd_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);


						Nra_epi16 = _mm_and_si128(Nrc_epi16, MaskHi); //00600040002000000
						Nrc_epi16 = _mm_srli_epi16(Nrc_epi16, 8);	  //00706050403020100
						Nrc_epi16 = _mm_and_si128(Nrc_epi16, MaskHi); //00700050003000100
						Nrb_epi16 = _mm_and_si128(Nrd_epi16, MaskHi); //00e000c000a000800
						Nrd_epi16 = _mm_srli_epi16(Nrd_epi16, 8);	  //00f0e0d0c0b0a0908
						Nrd_epi16 = _mm_and_si128(Nrd_epi16, MaskHi); //00f000d000b000900
						Nra_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Nra_epi16 = _mm_srli_epi16(Nra_epi16,4);
						Nrb_epi16 = _mm_packus_epi16(Nrc_epi16,Nrd_epi16);
						Nr_epi16 = _mm_or_si128(Nra_epi16, Nrb_epi16);

						Ng1a_epi16 = _mm_and_si128(Ng1c_epi16, MaskHi); //00600040002000000
						Ng1c_epi16 = _mm_srli_epi16(Ng1c_epi16, 8);	  //00706050403020100
						Ng1c_epi16 = _mm_and_si128(Ng1c_epi16, MaskHi); //00700050003000100
						Ng1b_epi16 = _mm_and_si128(Ng1d_epi16, MaskHi); //00e000c000a000800
						Ng1d_epi16 = _mm_srli_epi16(Ng1d_epi16, 8);	  //00f0e0d0c0b0a0908
						Ng1d_epi16 = _mm_and_si128(Ng1d_epi16, MaskHi); //00f000d000b000900
						Ng1a_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng1a_epi16 = _mm_srli_epi16(Ng1a_epi16,4);
						Ng1b_epi16 = _mm_packus_epi16(Ng1c_epi16,Ng1d_epi16);
						Ng1_epi16 = _mm_or_si128(Ng1a_epi16, Ng1b_epi16);

						Ng2a_epi16 = _mm_and_si128(Ng2c_epi16, MaskHi); //00600040002000000
						Ng2c_epi16 = _mm_srli_epi16(Ng2c_epi16, 8);	  //00706050403020100
						Ng2c_epi16 = _mm_and_si128(Ng2c_epi16, MaskHi); //00700050003000100
						Ng2b_epi16 = _mm_and_si128(Ng2d_epi16, MaskHi); //00e000c000a000800
						Ng2d_epi16 = _mm_srli_epi16(Ng2d_epi16, 8);	  //00f0e0d0c0b0a0908
						Ng2d_epi16 = _mm_and_si128(Ng2d_epi16, MaskHi); //00f000d000b000900
						Ng2a_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Ng2a_epi16 = _mm_srli_epi16(Ng2a_epi16,4);
						Ng2b_epi16 = _mm_packus_epi16(Ng2c_epi16,Ng2d_epi16);
						Ng2_epi16 = _mm_or_si128(Ng2a_epi16, Ng2b_epi16);

						Nba_epi16 = _mm_and_si128(Nbc_epi16, MaskHi); //00600040002000000
						Nbc_epi16 = _mm_srli_epi16(Nbc_epi16, 8);	  //00706050403020100
						Nbc_epi16 = _mm_and_si128(Nbc_epi16, MaskHi); //00700050003000100
						Nbb_epi16 = _mm_and_si128(Nbd_epi16, MaskHi); //00e000c000a000800
						Nbd_epi16 = _mm_srli_epi16(Nbd_epi16, 8);	  //00f0e0d0c0b0a0908
						Nbd_epi16 = _mm_and_si128(Nbd_epi16, MaskHi); //00f000d000b000900
						Nba_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);
						Nba_epi16 = _mm_srli_epi16(Nba_epi16,4);
						Nbb_epi16 = _mm_packus_epi16(Nbc_epi16,Nbd_epi16);
						Nb_epi16 = _mm_or_si128(Nba_epi16, Nbb_epi16);


						_mm_store_si128(outNR_epi16++, Nr_epi16);
						_mm_store_si128(outNG1_epi16++, Ng1_epi16);
						_mm_store_si128(outNG2_epi16++, Ng2_epi16);
						_mm_store_si128(outNB_epi16++, Nb_epi16);

					}
					break;
				case BAYER_FORMAT_GRN_RED:// grn-red
					for(x=0; x<width; x+=32) //R,G1,R,G1... G2,B,G2,B...
					{
					/*	int xx;
						sptr1 = (PIXEL16U *)src1_epi16;
						sptr2 = (PIXEL16U *)src2_epi16;
						for(xx=0;xx<32;xx++)
						{
							sptr1[xx*2] = (x+xx)<<4;
							sptr1[xx*2+1] = (x+xx)<<4;
							sptr2[xx*2] = (x+xx)<<4;
							sptr2[xx*2+1] = (x+xx)<<4;
						}*/

						rg_epi16 = _mm_load_si128(src1_epi16++);		//r,g,r,g,r,g,r,g
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);			//shift 16-bit to 12-bit
						r_epi16 = _mm_srli_epi32(rg_epi16, 16);			//0,r,0,r,0,r,0,r
						g1_epi16 = _mm_and_si128(rg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						rg_epi16 = _mm_load_si128(src1_epi16++);  		//r,g,r,g,r,g,r,g
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(rg_epi16, 16);			//0,r,0,r,0,r,0,r
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);	//r,r,r,r,r,r,r,r
						t_epi16 = _mm_and_si128(rg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);	//g,g,g,g,g,g,g,g


						gb_epi16 = _mm_load_si128(src2_epi16++);		//g,b,g,b,g,b,g,b
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);			//shift 16-bit to 12-bit
						g2_epi16 = _mm_srli_epi32(gb_epi16, 16);		//0,g,0,g,0,g,0,g
						b_epi16 = _mm_and_si128(gb_epi16, ZeroHi);		//0,b,0,b,0,b,0,b
						gb_epi16 = _mm_load_si128(src2_epi16++);  		//g,b,g,b,g,b,g,b
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gb_epi16, 16);			//0,g,0,g,0,g,0,g
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);	//g,g,g,g,g,g,g,g
						t_epi16 = _mm_and_si128(gb_epi16, ZeroHi);		//0,b,0,b,0,b,0,b
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);	//b,b,b,b,b,b,b,b


						Br_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_and_si128(Nra_epi16, MaskHi); //0x00f0
						Bg1_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_and_si128(Ng1a_epi16, MaskHi); //0x00f0
						Bg2_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_and_si128(Ng2a_epi16, MaskHi); //0x00f0
						Bb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_and_si128(Nba_epi16, MaskHi); //0x00f0



						rg_epi16 = _mm_load_si128(src1_epi16++);		//r,g,r,g,r,g,r,g
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);			//shift 16-bit to 12-bit
						r_epi16 = _mm_srli_epi32(rg_epi16, 16);			//0,r,0,r,0,r,0,r
						g1_epi16 = _mm_and_si128(rg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						rg_epi16 = _mm_load_si128(src1_epi16++);  		//r,g,r,g,r,g,r,g
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(rg_epi16, 16);			//0,r,0,r,0,r,0,r
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);	//r,r,r,r,r,r,r,r
						t_epi16 = _mm_and_si128(rg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);	//g,g,g,g,g,g,g,g


						gb_epi16 = _mm_load_si128(src2_epi16++);		//g,b,g,b,g,b,g,b
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);			//shift 16-bit to 12-bit
						g2_epi16 = _mm_srli_epi32(gb_epi16, 16);		//0,g,0,g,0,g,0,g
						b_epi16 = _mm_and_si128(gb_epi16, ZeroHi);		//0,b,0,b,0,b,0,b
						gb_epi16 = _mm_load_si128(src2_epi16++);  		//g,b,g,b,g,b,g,b
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gb_epi16, 16);			//0,g,0,g,0,g,0,g
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);	//g,g,g,g,g,g,g,g
						t_epi16 = _mm_and_si128(gb_epi16, ZeroHi);		//0,b,0,b,0,b,0,b
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);	//b,b,b,b,b,b,b,b

						Brb_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_and_si128(Nrb_epi16, MaskHi); //0x00f0
						Bg1b_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_and_si128(Ng1b_epi16, MaskHi); //0x00f0
						Bg2b_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_and_si128(Ng2b_epi16, MaskHi); //0x00f0
						Bbb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_and_si128(Nbb_epi16, MaskHi); //0x00f0


						Br_epi16 = _mm_packus_epi16(Br_epi16, Brb_epi16);
						Bg1_epi16 = _mm_packus_epi16(Bg1_epi16, Bg1b_epi16);
						Bg2_epi16 = _mm_packus_epi16(Bg2_epi16, Bg2b_epi16);
						Bb_epi16 = _mm_packus_epi16(Bb_epi16, Bbb_epi16);

						_mm_store_si128(outBR_epi16++, Br_epi16);
						_mm_store_si128(outBG1_epi16++, Bg1_epi16);
						_mm_store_si128(outBG2_epi16++, Bg2_epi16);
						_mm_store_si128(outBB_epi16++, Bb_epi16);

						Nrc_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Ng1c_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng2c_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Nbc_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);


						rg_epi16 = _mm_load_si128(src1_epi16++);		//r,g,r,g,r,g,r,g
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);			//shift 16-bit to 12-bit
						r_epi16 = _mm_srli_epi32(rg_epi16, 16);			//0,r,0,r,0,r,0,r
						g1_epi16 = _mm_and_si128(rg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						rg_epi16 = _mm_load_si128(src1_epi16++);  		//r,g,r,g,r,g,r,g
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(rg_epi16, 16);			//0,r,0,r,0,r,0,r
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);	//r,r,r,r,r,r,r,r
						t_epi16 = _mm_and_si128(rg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);	//g,g,g,g,g,g,g,g


						gb_epi16 = _mm_load_si128(src2_epi16++);		//g,b,g,b,g,b,g,b
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);			//shift 16-bit to 12-bit
						g2_epi16 = _mm_srli_epi32(gb_epi16, 16);		//0,g,0,g,0,g,0,g
						b_epi16 = _mm_and_si128(gb_epi16, ZeroHi);		//0,b,0,b,0,b,0,b
						gb_epi16 = _mm_load_si128(src2_epi16++);  		//g,b,g,b,g,b,g,b
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gb_epi16, 16);			//0,g,0,g,0,g,0,g
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);	//g,g,g,g,g,g,g,g
						t_epi16 = _mm_and_si128(gb_epi16, ZeroHi);		//0,b,0,b,0,b,0,b
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);	//b,b,b,b,b,b,b,b

						Br_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_and_si128(Nra_epi16, MaskHi); //0x00f0
						Bg1_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_and_si128(Ng1a_epi16, MaskHi); //0x00f0
						Bg2_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_and_si128(Ng2a_epi16, MaskHi); //0x00f0
						Bb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_and_si128(Nba_epi16, MaskHi); //0x00f0



						rg_epi16 = _mm_load_si128(src1_epi16++);		//r,g,r,g,r,g,r,g
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);			//shift 16-bit to 12-bit
						r_epi16 = _mm_srli_epi32(rg_epi16, 16);			//0,r,0,r,0,r,0,r
						g1_epi16 = _mm_and_si128(rg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						rg_epi16 = _mm_load_si128(src1_epi16++);  		//r,g,r,g,r,g,r,g
						rg_epi16 = _mm_srli_epi16(rg_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(rg_epi16, 16);			//0,r,0,r,0,r,0,r
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);	//r,r,r,r,r,r,r,r
						t_epi16 = _mm_and_si128(rg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);	//g,g,g,g,g,g,g,g


						gb_epi16 = _mm_load_si128(src2_epi16++);		//g,b,g,b,g,b,g,b
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);			//shift 16-bit to 12-bit
						g2_epi16 = _mm_srli_epi32(gb_epi16, 16);		//0,g,0,g,0,g,0,g
						b_epi16 = _mm_and_si128(gb_epi16, ZeroHi);		//0,b,0,b,0,b,0,b
						gb_epi16 = _mm_load_si128(src2_epi16++);  		//g,b,g,b,g,b,g,b
						gb_epi16 = _mm_srli_epi16(gb_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gb_epi16, 16);			//0,g,0,g,0,g,0,g
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);	//g,g,g,g,g,g,g,g
						t_epi16 = _mm_and_si128(gb_epi16, ZeroHi);		//0,b,0,b,0,b,0,b
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);	//b,b,b,b,b,b,b,b

						Brb_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_and_si128(Nrb_epi16, MaskHi); //0x00f0
						Bg1b_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_and_si128(Ng1b_epi16, MaskHi); //0x00f0
						Bg2b_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_and_si128(Ng2b_epi16, MaskHi); //0x00f0
						Bbb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_and_si128(Nbb_epi16, MaskHi); //0x00f0


						Br_epi16 = _mm_packus_epi16(Br_epi16, Brb_epi16);
						Bg1_epi16 = _mm_packus_epi16(Bg1_epi16, Bg1b_epi16);
						Bg2_epi16 = _mm_packus_epi16(Bg2_epi16, Bg2b_epi16);
						Bb_epi16 = _mm_packus_epi16(Bb_epi16, Bbb_epi16);

						_mm_store_si128(outBR_epi16++, Br_epi16);
						_mm_store_si128(outBG1_epi16++, Bg1_epi16);
						_mm_store_si128(outBG2_epi16++, Bg2_epi16);
						_mm_store_si128(outBB_epi16++, Bb_epi16);

						Nrd_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Ng1d_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng2d_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Nbd_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);


						Nra_epi16 = _mm_and_si128(Nrc_epi16, MaskHi); //00600040002000000
						Nrc_epi16 = _mm_srli_epi16(Nrc_epi16, 8);	  //00706050403020100
						Nrc_epi16 = _mm_and_si128(Nrc_epi16, MaskHi); //00700050003000100
						Nrb_epi16 = _mm_and_si128(Nrd_epi16, MaskHi); //00e000c000a000800
						Nrd_epi16 = _mm_srli_epi16(Nrd_epi16, 8);	  //00f0e0d0c0b0a0908
						Nrd_epi16 = _mm_and_si128(Nrd_epi16, MaskHi); //00f000d000b000900
						Nra_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Nra_epi16 = _mm_srli_epi16(Nra_epi16,4);
						Nrb_epi16 = _mm_packus_epi16(Nrc_epi16,Nrd_epi16);
						Nr_epi16 = _mm_or_si128(Nra_epi16, Nrb_epi16);

						Ng1a_epi16 = _mm_and_si128(Ng1c_epi16, MaskHi); //00600040002000000
						Ng1c_epi16 = _mm_srli_epi16(Ng1c_epi16, 8);	  //00706050403020100
						Ng1c_epi16 = _mm_and_si128(Ng1c_epi16, MaskHi); //00700050003000100
						Ng1b_epi16 = _mm_and_si128(Ng1d_epi16, MaskHi); //00e000c000a000800
						Ng1d_epi16 = _mm_srli_epi16(Ng1d_epi16, 8);	  //00f0e0d0c0b0a0908
						Ng1d_epi16 = _mm_and_si128(Ng1d_epi16, MaskHi); //00f000d000b000900
						Ng1a_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng1a_epi16 = _mm_srli_epi16(Ng1a_epi16,4);
						Ng1b_epi16 = _mm_packus_epi16(Ng1c_epi16,Ng1d_epi16);
						Ng1_epi16 = _mm_or_si128(Ng1a_epi16, Ng1b_epi16);

						Ng2a_epi16 = _mm_and_si128(Ng2c_epi16, MaskHi); //00600040002000000
						Ng2c_epi16 = _mm_srli_epi16(Ng2c_epi16, 8);	  //00706050403020100
						Ng2c_epi16 = _mm_and_si128(Ng2c_epi16, MaskHi); //00700050003000100
						Ng2b_epi16 = _mm_and_si128(Ng2d_epi16, MaskHi); //00e000c000a000800
						Ng2d_epi16 = _mm_srli_epi16(Ng2d_epi16, 8);	  //00f0e0d0c0b0a0908
						Ng2d_epi16 = _mm_and_si128(Ng2d_epi16, MaskHi); //00f000d000b000900
						Ng2a_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Ng2a_epi16 = _mm_srli_epi16(Ng2a_epi16,4);
						Ng2b_epi16 = _mm_packus_epi16(Ng2c_epi16,Ng2d_epi16);
						Ng2_epi16 = _mm_or_si128(Ng2a_epi16, Ng2b_epi16);

						Nba_epi16 = _mm_and_si128(Nbc_epi16, MaskHi); //00600040002000000
						Nbc_epi16 = _mm_srli_epi16(Nbc_epi16, 8);	  //00706050403020100
						Nbc_epi16 = _mm_and_si128(Nbc_epi16, MaskHi); //00700050003000100
						Nbb_epi16 = _mm_and_si128(Nbd_epi16, MaskHi); //00e000c000a000800
						Nbd_epi16 = _mm_srli_epi16(Nbd_epi16, 8);	  //00f0e0d0c0b0a0908
						Nbd_epi16 = _mm_and_si128(Nbd_epi16, MaskHi); //00f000d000b000900
						Nba_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);
						Nba_epi16 = _mm_srli_epi16(Nba_epi16,4);
						Nbb_epi16 = _mm_packus_epi16(Nbc_epi16,Nbd_epi16);
						Nb_epi16 = _mm_or_si128(Nba_epi16, Nbb_epi16);


						_mm_store_si128(outNR_epi16++, Nr_epi16);
						_mm_store_si128(outNG1_epi16++, Ng1_epi16);
						_mm_store_si128(outNG2_epi16++, Ng2_epi16);
						_mm_store_si128(outNB_epi16++, Nb_epi16);

					}
					break;
				case BAYER_FORMAT_GRN_BLU:
					for(x=0; x<width; x+=32) //G1,B,G1,B... R,G2,R,G2...
					{
					/*	int xx;
						sptr1 = (PIXEL16U *)src1_epi16;
						sptr2 = (PIXEL16U *)src2_epi16;
						for(xx=0;xx<32;xx++)
						{
							sptr1[xx*2] = (x+xx)<<4;
							sptr1[xx*2+1] = (x+xx)<<4;
							sptr2[xx*2] = (x+xx)<<4;
							sptr2[xx*2+1] = (x+xx)<<4;
						}*/

						bg_epi16 = _mm_load_si128(src1_epi16++);		//b,g,b,g,b,g,b,g
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);			//shift 16-bit to 12-bit
						b_epi16 = _mm_srli_epi32(bg_epi16, 16);			//0,b,0,b,0,b,0,b
						g1_epi16 = _mm_and_si128(bg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						bg_epi16 = _mm_load_si128(src1_epi16++);  		//b,g,b,g,b,g,b,g
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(bg_epi16, 16);			//0,b,0,b,0,b,0,b
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);	//b,b,b,b,b,b,b,b
						t_epi16 = _mm_and_si128(bg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);	//g,g,g,g,g,g,g,g


						gr_epi16 = _mm_load_si128(src2_epi16++);		//g,r,g,r,g,r,g,r
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);			//shift 16-bit to 12-bit
						g2_epi16 = _mm_srli_epi32(gr_epi16, 16);		//0,g,0,g,0,g,0,g
						r_epi16 = _mm_and_si128(gr_epi16, ZeroHi);		//0,r,0,r,0,r,0,r
						gr_epi16 = _mm_load_si128(src2_epi16++);  		//g,r,g,r,g,r,g,r
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gr_epi16, 16);			//0,g,0,g,0,g,0,g
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);	//g,g,g,g,g,g,g,g
						t_epi16 = _mm_and_si128(gr_epi16, ZeroHi);		//0,r,0,r,0,r,0,r
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);	//r,r,r,r,r,r,r,r


						Br_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_and_si128(Nra_epi16, MaskHi); //0x00f0
						Bg1_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_and_si128(Ng1a_epi16, MaskHi); //0x00f0
						Bg2_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_and_si128(Ng2a_epi16, MaskHi); //0x00f0
						Bb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_and_si128(Nba_epi16, MaskHi); //0x00f0



						bg_epi16 = _mm_load_si128(src1_epi16++);		//b,g,b,g,b,g,b,g
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);			//shift 16-bit to 12-bit
						b_epi16 = _mm_srli_epi32(bg_epi16, 16);			//0,b,0,b,0,b,0,b
						g1_epi16 = _mm_and_si128(bg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						bg_epi16 = _mm_load_si128(src1_epi16++);  		//b,g,b,g,b,g,b,g
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(bg_epi16, 16);			//0,b,0,b,0,b,0,b
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);	//b,b,b,b,b,b,b,b
						t_epi16 = _mm_and_si128(bg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);	//g,g,g,g,g,g,g,g


						gr_epi16 = _mm_load_si128(src2_epi16++);		//g,r,g,r,g,r,g,r
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);			//shift 16-bit to 12-bit
						g2_epi16 = _mm_srli_epi32(gr_epi16, 16);		//0,g,0,g,0,g,0,g
						r_epi16 = _mm_and_si128(gr_epi16, ZeroHi);		//0,r,0,r,0,r,0,r
						gr_epi16 = _mm_load_si128(src2_epi16++);  		//g,r,g,r,g,r,g,r
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gr_epi16, 16);			//0,g,0,g,0,g,0,g
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);	//g,g,g,g,g,g,g,g
						t_epi16 = _mm_and_si128(gr_epi16, ZeroHi);		//0,r,0,r,0,r,0,r
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);	//r,r,r,r,r,r,r,r


						Brb_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_and_si128(Nrb_epi16, MaskHi); //0x00f0
						Bg1b_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_and_si128(Ng1b_epi16, MaskHi); //0x00f0
						Bg2b_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_and_si128(Ng2b_epi16, MaskHi); //0x00f0
						Bbb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_and_si128(Nbb_epi16, MaskHi); //0x00f0


						Br_epi16 = _mm_packus_epi16(Br_epi16, Brb_epi16);
						Bg1_epi16 = _mm_packus_epi16(Bg1_epi16, Bg1b_epi16);
						Bg2_epi16 = _mm_packus_epi16(Bg2_epi16, Bg2b_epi16);
						Bb_epi16 = _mm_packus_epi16(Bb_epi16, Bbb_epi16);

						_mm_store_si128(outBR_epi16++, Br_epi16);
						_mm_store_si128(outBG1_epi16++, Bg1_epi16);
						_mm_store_si128(outBG2_epi16++, Bg2_epi16);
						_mm_store_si128(outBB_epi16++, Bb_epi16);

						Nrc_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Ng1c_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng2c_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Nbc_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);


						bg_epi16 = _mm_load_si128(src1_epi16++);		//b,g,b,g,b,g,b,g
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);			//shift 16-bit to 12-bit
						b_epi16 = _mm_srli_epi32(bg_epi16, 16);			//0,b,0,b,0,b,0,b
						g1_epi16 = _mm_and_si128(bg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						bg_epi16 = _mm_load_si128(src1_epi16++);  		//b,g,b,g,b,g,b,g
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(bg_epi16, 16);			//0,b,0,b,0,b,0,b
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);	//b,b,b,b,b,b,b,b
						t_epi16 = _mm_and_si128(bg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);	//g,g,g,g,g,g,g,g


						gr_epi16 = _mm_load_si128(src2_epi16++);		//g,r,g,r,g,r,g,r
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);			//shift 16-bit to 12-bit
						g2_epi16 = _mm_srli_epi32(gr_epi16, 16);		//0,g,0,g,0,g,0,g
						r_epi16 = _mm_and_si128(gr_epi16, ZeroHi);		//0,r,0,r,0,r,0,r
						gr_epi16 = _mm_load_si128(src2_epi16++);  		//g,r,g,r,g,r,g,r
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gr_epi16, 16);			//0,g,0,g,0,g,0,g
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);	//g,g,g,g,g,g,g,g
						t_epi16 = _mm_and_si128(gr_epi16, ZeroHi);		//0,r,0,r,0,r,0,r
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);	//r,r,r,r,r,r,r,r

						Br_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_and_si128(Nra_epi16, MaskHi); //0x00f0
						Bg1_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_and_si128(Ng1a_epi16, MaskHi); //0x00f0
						Bg2_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_and_si128(Ng2a_epi16, MaskHi); //0x00f0
						Bb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_and_si128(Nba_epi16, MaskHi); //0x00f0



						bg_epi16 = _mm_load_si128(src1_epi16++);		//b,g,b,g,b,g,b,g
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);			//shift 16-bit to 12-bit
						b_epi16 = _mm_srli_epi32(bg_epi16, 16);			//0,b,0,b,0,b,0,b
						g1_epi16 = _mm_and_si128(bg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						bg_epi16 = _mm_load_si128(src1_epi16++);  		//b,g,b,g,b,g,b,g
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(bg_epi16, 16);			//0,b,0,b,0,b,0,b
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);	//b,b,b,b,b,b,b,b
						t_epi16 = _mm_and_si128(bg_epi16, ZeroHi);		//0,g,0,g,0,g,0,g
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);	//g,g,g,g,g,g,g,g


						gr_epi16 = _mm_load_si128(src2_epi16++);		//g,r,g,r,g,r,g,r
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);			//shift 16-bit to 12-bit
						g2_epi16 = _mm_srli_epi32(gr_epi16, 16);		//0,g,0,g,0,g,0,g
						r_epi16 = _mm_and_si128(gr_epi16, ZeroHi);		//0,r,0,r,0,r,0,r
						gr_epi16 = _mm_load_si128(src2_epi16++);  		//g,r,g,r,g,r,g,r
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);			//shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gr_epi16, 16);			//0,g,0,g,0,g,0,g
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);	//g,g,g,g,g,g,g,g
						t_epi16 = _mm_and_si128(gr_epi16, ZeroHi);		//0,r,0,r,0,r,0,r
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);	//r,r,r,r,r,r,r,r

						Brb_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_and_si128(Nrb_epi16, MaskHi); //0x00f0
						Bg1b_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_and_si128(Ng1b_epi16, MaskHi); //0x00f0
						Bg2b_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_and_si128(Ng2b_epi16, MaskHi); //0x00f0
						Bbb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_and_si128(Nbb_epi16, MaskHi); //0x00f0


						Br_epi16 = _mm_packus_epi16(Br_epi16, Brb_epi16);
						Bg1_epi16 = _mm_packus_epi16(Bg1_epi16, Bg1b_epi16);
						Bg2_epi16 = _mm_packus_epi16(Bg2_epi16, Bg2b_epi16);
						Bb_epi16 = _mm_packus_epi16(Bb_epi16, Bbb_epi16);

						_mm_store_si128(outBR_epi16++, Br_epi16);
						_mm_store_si128(outBG1_epi16++, Bg1_epi16);
						_mm_store_si128(outBG2_epi16++, Bg2_epi16);
						_mm_store_si128(outBB_epi16++, Bb_epi16);

						Nrd_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Ng1d_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng2d_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Nbd_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);


						Nra_epi16 = _mm_and_si128(Nrc_epi16, MaskHi); //00600040002000000
						Nrc_epi16 = _mm_srli_epi16(Nrc_epi16, 8);	  //00706050403020100
						Nrc_epi16 = _mm_and_si128(Nrc_epi16, MaskHi); //00700050003000100
						Nrb_epi16 = _mm_and_si128(Nrd_epi16, MaskHi); //00e000c000a000800
						Nrd_epi16 = _mm_srli_epi16(Nrd_epi16, 8);	  //00f0e0d0c0b0a0908
						Nrd_epi16 = _mm_and_si128(Nrd_epi16, MaskHi); //00f000d000b000900
						Nra_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Nra_epi16 = _mm_srli_epi16(Nra_epi16,4);
						Nrb_epi16 = _mm_packus_epi16(Nrc_epi16,Nrd_epi16);
						Nr_epi16 = _mm_or_si128(Nra_epi16, Nrb_epi16);

						Ng1a_epi16 = _mm_and_si128(Ng1c_epi16, MaskHi); //00600040002000000
						Ng1c_epi16 = _mm_srli_epi16(Ng1c_epi16, 8);	  //00706050403020100
						Ng1c_epi16 = _mm_and_si128(Ng1c_epi16, MaskHi); //00700050003000100
						Ng1b_epi16 = _mm_and_si128(Ng1d_epi16, MaskHi); //00e000c000a000800
						Ng1d_epi16 = _mm_srli_epi16(Ng1d_epi16, 8);	  //00f0e0d0c0b0a0908
						Ng1d_epi16 = _mm_and_si128(Ng1d_epi16, MaskHi); //00f000d000b000900
						Ng1a_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng1a_epi16 = _mm_srli_epi16(Ng1a_epi16,4);
						Ng1b_epi16 = _mm_packus_epi16(Ng1c_epi16,Ng1d_epi16);
						Ng1_epi16 = _mm_or_si128(Ng1a_epi16, Ng1b_epi16);

						Ng2a_epi16 = _mm_and_si128(Ng2c_epi16, MaskHi); //00600040002000000
						Ng2c_epi16 = _mm_srli_epi16(Ng2c_epi16, 8);	  //00706050403020100
						Ng2c_epi16 = _mm_and_si128(Ng2c_epi16, MaskHi); //00700050003000100
						Ng2b_epi16 = _mm_and_si128(Ng2d_epi16, MaskHi); //00e000c000a000800
						Ng2d_epi16 = _mm_srli_epi16(Ng2d_epi16, 8);	  //00f0e0d0c0b0a0908
						Ng2d_epi16 = _mm_and_si128(Ng2d_epi16, MaskHi); //00f000d000b000900
						Ng2a_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Ng2a_epi16 = _mm_srli_epi16(Ng2a_epi16,4);
						Ng2b_epi16 = _mm_packus_epi16(Ng2c_epi16,Ng2d_epi16);
						Ng2_epi16 = _mm_or_si128(Ng2a_epi16, Ng2b_epi16);

						Nba_epi16 = _mm_and_si128(Nbc_epi16, MaskHi); //00600040002000000
						Nbc_epi16 = _mm_srli_epi16(Nbc_epi16, 8);	  //00706050403020100
						Nbc_epi16 = _mm_and_si128(Nbc_epi16, MaskHi); //00700050003000100
						Nbb_epi16 = _mm_and_si128(Nbd_epi16, MaskHi); //00e000c000a000800
						Nbd_epi16 = _mm_srli_epi16(Nbd_epi16, 8);	  //00f0e0d0c0b0a0908
						Nbd_epi16 = _mm_and_si128(Nbd_epi16, MaskHi); //00f000d000b000900
						Nba_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);
						Nba_epi16 = _mm_srli_epi16(Nba_epi16,4);
						Nbb_epi16 = _mm_packus_epi16(Nbc_epi16,Nbd_epi16);
						Nb_epi16 = _mm_or_si128(Nba_epi16, Nbb_epi16);


						_mm_store_si128(outNR_epi16++, Nr_epi16);
						_mm_store_si128(outNG1_epi16++, Ng1_epi16);
						_mm_store_si128(outNG2_epi16++, Ng2_epi16);
						_mm_store_si128(outNB_epi16++, Nb_epi16);
					}
					break;

				case BAYER_FORMAT_BLU_GRN:
					for(x=0; x<width; x+=32) //B,G1,B,G1... G2,R,G2,R...
					{
					/*	int xx;
						sptr1 = (PIXEL16U *)src1_epi16;
						sptr2 = (PIXEL16U *)src2_epi16;
						for(xx=0;xx<32;xx++)
						{
							sptr1[xx*2] = (x+xx)<<4;
							sptr1[xx*2+1] = (x+xx)<<4;
							sptr2[xx*2] = (x+xx)<<4;
							sptr2[xx*2+1] = (x+xx)<<4;
						}*/

						bg_epi16 = _mm_load_si128(src1_epi16++);
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);	 //shift 16-bit to 12-bit
						g1_epi16 = _mm_srli_epi32(bg_epi16, 16);
						b_epi16 = _mm_and_si128(bg_epi16, ZeroHi);
						bg_epi16 = _mm_load_si128(src1_epi16++);
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(bg_epi16, 16);
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);
						t_epi16 = _mm_and_si128(bg_epi16, ZeroHi);
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);


						gr_epi16 = _mm_load_si128(src2_epi16++);
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);	 //shift 16-bit to 12-bit
						r_epi16 = _mm_srli_epi32(gr_epi16, 16);
						g2_epi16 = _mm_and_si128(gr_epi16, ZeroHi);
						gr_epi16 = _mm_load_si128(src2_epi16++);
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gr_epi16, 16);
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);
						t_epi16 = _mm_and_si128(gr_epi16, ZeroHi);
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);


						Br_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_and_si128(Nra_epi16, MaskHi); //0x00f0
						Bg1_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_and_si128(Ng1a_epi16, MaskHi); //0x00f0
						Bg2_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_and_si128(Ng2a_epi16, MaskHi); //0x00f0
						Bb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_and_si128(Nba_epi16, MaskHi); //0x00f0



						bg_epi16 = _mm_load_si128(src1_epi16++);
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);	 //shift 16-bit to 12-bit
						g1_epi16 = _mm_srli_epi32(bg_epi16, 16);
						b_epi16 = _mm_and_si128(bg_epi16, ZeroHi);
						bg_epi16 = _mm_load_si128(src1_epi16++);
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(bg_epi16, 16);
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);
						t_epi16 = _mm_and_si128(bg_epi16, ZeroHi);
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);


						gr_epi16 = _mm_load_si128(src2_epi16++);
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);	 //shift 16-bit to 12-bit
						r_epi16 = _mm_srli_epi32(gr_epi16, 16);
						g2_epi16 = _mm_and_si128(gr_epi16, ZeroHi);
						gr_epi16 = _mm_load_si128(src2_epi16++);
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gr_epi16, 16);
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);
						t_epi16 = _mm_and_si128(gr_epi16, ZeroHi);
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);

						Brb_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_and_si128(Nrb_epi16, MaskHi); //0x00f0
						Bg1b_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_and_si128(Ng1b_epi16, MaskHi); //0x00f0
						Bg2b_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_and_si128(Ng2b_epi16, MaskHi); //0x00f0
						Bbb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_and_si128(Nbb_epi16, MaskHi); //0x00f0


						Br_epi16 = _mm_packus_epi16(Br_epi16, Brb_epi16);
						Bg1_epi16 = _mm_packus_epi16(Bg1_epi16, Bg1b_epi16);
						Bg2_epi16 = _mm_packus_epi16(Bg2_epi16, Bg2b_epi16);
						Bb_epi16 = _mm_packus_epi16(Bb_epi16, Bbb_epi16);

						_mm_store_si128(outBR_epi16++, Br_epi16);
						_mm_store_si128(outBG1_epi16++, Bg1_epi16);
						_mm_store_si128(outBG2_epi16++, Bg2_epi16);
						_mm_store_si128(outBB_epi16++, Bb_epi16);

						Nrc_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Ng1c_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng2c_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Nbc_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);


						bg_epi16 = _mm_load_si128(src1_epi16++);
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);	 //shift 16-bit to 12-bit
						g1_epi16 = _mm_srli_epi32(bg_epi16, 16);
						b_epi16 = _mm_and_si128(bg_epi16, ZeroHi);
						bg_epi16 = _mm_load_si128(src1_epi16++);
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(bg_epi16, 16);
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);
						t_epi16 = _mm_and_si128(bg_epi16, ZeroHi);
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);


						gr_epi16 = _mm_load_si128(src2_epi16++);
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);	 //shift 16-bit to 12-bit
						r_epi16 = _mm_srli_epi32(gr_epi16, 16);
						g2_epi16 = _mm_and_si128(gr_epi16, ZeroHi);
						gr_epi16 = _mm_load_si128(src2_epi16++);
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gr_epi16, 16);
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);
						t_epi16 = _mm_and_si128(gr_epi16, ZeroHi);
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);

						Br_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nra_epi16 = _mm_and_si128(Nra_epi16, MaskHi); //0x00f0
						Bg1_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1a_epi16 = _mm_and_si128(Ng1a_epi16, MaskHi); //0x00f0
						Bg2_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2a_epi16 = _mm_and_si128(Ng2a_epi16, MaskHi); //0x00f0
						Bb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nba_epi16 = _mm_and_si128(Nba_epi16, MaskHi); //0x00f0



						bg_epi16 = _mm_load_si128(src1_epi16++);
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);	 //shift 16-bit to 12-bit
						g1_epi16 = _mm_srli_epi32(bg_epi16, 16);
						b_epi16 = _mm_and_si128(bg_epi16, ZeroHi);
						bg_epi16 = _mm_load_si128(src1_epi16++);
						bg_epi16 = _mm_srli_epi16(bg_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(bg_epi16, 16);
						g1_epi16 = _mm_packs_epi32(g1_epi16, t_epi16);
						t_epi16 = _mm_and_si128(bg_epi16, ZeroHi);
						b_epi16 = _mm_packs_epi32(b_epi16, t_epi16);


						gr_epi16 = _mm_load_si128(src2_epi16++);
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);	 //shift 16-bit to 12-bit
						r_epi16 = _mm_srli_epi32(gr_epi16, 16);
						g2_epi16 = _mm_and_si128(gr_epi16, ZeroHi);
						gr_epi16 = _mm_load_si128(src2_epi16++);
						gr_epi16 = _mm_srli_epi16(gr_epi16, 4);	 //shift 16-bit to 12-bit
						t_epi16 = _mm_srli_epi32(gr_epi16, 16);
						r_epi16 = _mm_packs_epi32(r_epi16, t_epi16);
						t_epi16 = _mm_and_si128(gr_epi16, ZeroHi);
						g2_epi16 = _mm_packs_epi32(g2_epi16, t_epi16);

						Brb_epi16 = _mm_srli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_slli_epi16(r_epi16, 4);
						Nrb_epi16 = _mm_and_si128(Nrb_epi16, MaskHi); //0x00f0
						Bg1b_epi16 = _mm_srli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_slli_epi16(g1_epi16, 4);
						Ng1b_epi16 = _mm_and_si128(Ng1b_epi16, MaskHi); //0x00f0
						Bg2b_epi16 = _mm_srli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_slli_epi16(g2_epi16, 4);
						Ng2b_epi16 = _mm_and_si128(Ng2b_epi16, MaskHi); //0x00f0
						Bbb_epi16 = _mm_srli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_slli_epi16(b_epi16, 4);
						Nbb_epi16 = _mm_and_si128(Nbb_epi16, MaskHi); //0x00f0


						Br_epi16 = _mm_packus_epi16(Br_epi16, Brb_epi16);
						Bg1_epi16 = _mm_packus_epi16(Bg1_epi16, Bg1b_epi16);
						Bg2_epi16 = _mm_packus_epi16(Bg2_epi16, Bg2b_epi16);
						Bb_epi16 = _mm_packus_epi16(Bb_epi16, Bbb_epi16);

						_mm_store_si128(outBR_epi16++, Br_epi16);
						_mm_store_si128(outBG1_epi16++, Bg1_epi16);
						_mm_store_si128(outBG2_epi16++, Bg2_epi16);
						_mm_store_si128(outBB_epi16++, Bb_epi16);

						Nrd_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Ng1d_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng2d_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Nbd_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);


						Nra_epi16 = _mm_and_si128(Nrc_epi16, MaskHi); //00600040002000000
						Nrc_epi16 = _mm_srli_epi16(Nrc_epi16, 8);	  //00706050403020100
						Nrc_epi16 = _mm_and_si128(Nrc_epi16, MaskHi); //00700050003000100
						Nrb_epi16 = _mm_and_si128(Nrd_epi16, MaskHi); //00e000c000a000800
						Nrd_epi16 = _mm_srli_epi16(Nrd_epi16, 8);	  //00f0e0d0c0b0a0908
						Nrd_epi16 = _mm_and_si128(Nrd_epi16, MaskHi); //00f000d000b000900
						Nra_epi16 = _mm_packus_epi16(Nra_epi16,Nrb_epi16);
						Nra_epi16 = _mm_srli_epi16(Nra_epi16,4);
						Nrb_epi16 = _mm_packus_epi16(Nrc_epi16,Nrd_epi16);
						Nr_epi16 = _mm_or_si128(Nra_epi16, Nrb_epi16);

						Ng1a_epi16 = _mm_and_si128(Ng1c_epi16, MaskHi); //00600040002000000
						Ng1c_epi16 = _mm_srli_epi16(Ng1c_epi16, 8);	  //00706050403020100
						Ng1c_epi16 = _mm_and_si128(Ng1c_epi16, MaskHi); //00700050003000100
						Ng1b_epi16 = _mm_and_si128(Ng1d_epi16, MaskHi); //00e000c000a000800
						Ng1d_epi16 = _mm_srli_epi16(Ng1d_epi16, 8);	  //00f0e0d0c0b0a0908
						Ng1d_epi16 = _mm_and_si128(Ng1d_epi16, MaskHi); //00f000d000b000900
						Ng1a_epi16 = _mm_packus_epi16(Ng1a_epi16,Ng1b_epi16);
						Ng1a_epi16 = _mm_srli_epi16(Ng1a_epi16,4);
						Ng1b_epi16 = _mm_packus_epi16(Ng1c_epi16,Ng1d_epi16);
						Ng1_epi16 = _mm_or_si128(Ng1a_epi16, Ng1b_epi16);

						Ng2a_epi16 = _mm_and_si128(Ng2c_epi16, MaskHi); //00600040002000000
						Ng2c_epi16 = _mm_srli_epi16(Ng2c_epi16, 8);	  //00706050403020100
						Ng2c_epi16 = _mm_and_si128(Ng2c_epi16, MaskHi); //00700050003000100
						Ng2b_epi16 = _mm_and_si128(Ng2d_epi16, MaskHi); //00e000c000a000800
						Ng2d_epi16 = _mm_srli_epi16(Ng2d_epi16, 8);	  //00f0e0d0c0b0a0908
						Ng2d_epi16 = _mm_and_si128(Ng2d_epi16, MaskHi); //00f000d000b000900
						Ng2a_epi16 = _mm_packus_epi16(Ng2a_epi16,Ng2b_epi16);
						Ng2a_epi16 = _mm_srli_epi16(Ng2a_epi16,4);
						Ng2b_epi16 = _mm_packus_epi16(Ng2c_epi16,Ng2d_epi16);
						Ng2_epi16 = _mm_or_si128(Ng2a_epi16, Ng2b_epi16);

						Nba_epi16 = _mm_and_si128(Nbc_epi16, MaskHi); //00600040002000000
						Nbc_epi16 = _mm_srli_epi16(Nbc_epi16, 8);	  //00706050403020100
						Nbc_epi16 = _mm_and_si128(Nbc_epi16, MaskHi); //00700050003000100
						Nbb_epi16 = _mm_and_si128(Nbd_epi16, MaskHi); //00e000c000a000800
						Nbd_epi16 = _mm_srli_epi16(Nbd_epi16, 8);	  //00f0e0d0c0b0a0908
						Nbd_epi16 = _mm_and_si128(Nbd_epi16, MaskHi); //00f000d000b000900
						Nba_epi16 = _mm_packus_epi16(Nba_epi16,Nbb_epi16);
						Nba_epi16 = _mm_srli_epi16(Nba_epi16,4);
						Nbb_epi16 = _mm_packus_epi16(Nbc_epi16,Nbd_epi16);
						Nb_epi16 = _mm_or_si128(Nba_epi16, Nbb_epi16);


						_mm_store_si128(outNR_epi16++, Nr_epi16);
						_mm_store_si128(outNG1_epi16++, Ng1_epi16);
						_mm_store_si128(outNG2_epi16++, Ng2_epi16);
						_mm_store_si128(outNB_epi16++, Nb_epi16);
					}
					break;
			}
		}
	}

	return 3 * width * 4 * height / 2;
}


/* ---- ConvertBYR3ToFrame16s_sse2 ---- */
void ConvertBYR3ToFrame16s_sse2(uint8_t *data, int pitch, FRAME *frame, uint8_t *buffer)
{
	IMAGE *g_image;
	IMAGE *rg_diff_image;
	IMAGE *bg_diff_image;
	IMAGE *gdiff_image;
	PIXEL *byr2_row_ptr;
	PIXEL *g_row_ptr;
	PIXEL *gdiff_row_ptr;
	PIXEL *rg_row_ptr;
	PIXEL *bg_row_ptr;
	int byr1_pitch;
	int width;
	int height;
	int display_height;
	int row;
	int i,x;
#if USE_GAMMA_TABLE
	unsigned short gamma12bit[4096];
#endif

	// Process 16 bytes each of luma and chroma per loop iteration
	//const int column_step = 2 * sizeof(__m64);

	// Column at which post processing must begin
	//int post_column;

	if (frame == NULL) return;

	// The frame format should be four channels of RGBA
	assert(frame->num_channels == 4);
	assert(frame->format == FRAME_FORMAT_RGBA);

	g_image = frame->channel[0];					// Get the individual planes
	rg_diff_image = frame->channel[1];
	bg_diff_image = frame->channel[2];
	gdiff_image = frame->channel[3];

	byr2_row_ptr = (PIXEL *)data;					// Pointers to the rows
	g_row_ptr = g_image->band[0];
	rg_row_ptr = rg_diff_image->band[0];
	bg_row_ptr = bg_diff_image->band[0];
	gdiff_row_ptr = gdiff_image->band[0];

	byr1_pitch = g_image->pitch/sizeof(PIXEL16S);

	width = g_image->width;							// Dimensions of the luma image
	height = g_image->height;
	display_height = frame->display_height;

	//post_column = width - (width % column_step);

	// The output pitch should be a positive number (no image inversion)
	assert(byr1_pitch > 0);

	// for the SEQ speed test on my 2.5 P4 I get 56fps this the C code.
#if BYR3_USE_GAMMA_TABLE

 #define BYR3_GAMMATABLE(x,y)  (  (int)(pow( (double)(x)/4095.0, (y) )*1023.0)  )

 #define BYR3_GAMMA2(x)  ((x)>>2)
//#define GAMMA2(x)  ( gamma12bit[(x)] )
//#define GAMMA2(x)  (  (int)(pow( double(x)/4096.0, 1.0/2.0 )*256.0)  )
//inline int GAMMA2(int x)  {  int v = 4095-(int)(x);  return ((4095 - ((v*v)>>12))>>4);  }

	{
		int blacklevel = 0;//100;
		float fgamma = 1.0;//2.2;

		for(i=0;i<4096;i++)
		{
			int j = (i - blacklevel)*4096/(4096-blacklevel);
			if(j<0) j=0;
			gamma12bit[i] = BYR3_GAMMATABLE(j, 1.0/fgamma);
		}
	}

	{
	#define LINMAX 40
		float linearmax = (float)gamma12bit[LINMAX];
		float linearstep = linearmax/(float)LINMAX;
		float accum = 0.0;

		for(i=0; i<40; i++)
		{
			gamma12bit[i] = accum;
			accum += linearstep;
		}
	}

	for (row = 0; row < display_height; row++)
	{
		PIXEL g, g1, g2, r, b;
		PIXEL *line1,*line2;

		line1 = &byr2_row_ptr[row * pitch/2];
		line2 = line1 + (pitch>>2);

		for(x=0; x<width; x++)
		{
		/*	g1 = *line1++ >> 2;
			r = *line1++ >> 2;
			b = *line2++ >> 2;
			g2 = *line2++ >> 2;*/
		#if BYR3_HORIZONTAL_BAYER_SHIFT
			r= BYR3_GAMMA2(*line1++);
			g1 = BYR3_GAMMA2(*line1++);
			g2 = BYR3_GAMMA2(*line2++);
			b= BYR3_GAMMA2(*line2++);
		#else
			g1= BYR3_GAMMA2(*line1++);
			r = BYR3_GAMMA2(*line1++);
			b = BYR3_GAMMA2(*line2++);
			g2= BYR3_GAMMA2(*line2++);
		#endif

			/* 10 bit */
			g = (g1+g2)>>1;
			*g_row_ptr++ = g;
			*rg_row_ptr++ = ((r-g)>>1)+512;
			*bg_row_ptr++ = ((b-g)>>1)+512;
			*gdiff_row_ptr++ = (g1-g2+1024)>>1;
		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch - width;
		rg_row_ptr += byr1_pitch - width;
		bg_row_ptr += byr1_pitch - width;
		gdiff_row_ptr += byr1_pitch - width;
	}
	for (; row < height; row++)
	{
		PIXEL g, g1, g2, r, b;
		PIXEL *line1,*line2;

		for(x=0; x<width; x++)
		{
			*g_row_ptr++ = 0;
			*rg_row_ptr++ = 0;
			*bg_row_ptr++ = 0;
			*gdiff_row_ptr++ = 0;
		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch - width;
		rg_row_ptr += byr1_pitch - width;
		bg_row_ptr += byr1_pitch - width;
		gdiff_row_ptr += byr1_pitch - width;
	}


#else

  #if 0 // non-MMX   approx 32fps Medium

 	for (row = 0; row < display_height; row++)
	{
		PIXEL g, g1, g2, r, b;
		PIXEL *line1a,*line2a;
		PIXEL *line1b,*line2b;

		line1a = &byr2_row_ptr[row * pitch/2];
		line2a = line1a + (pitch>>2);
		line1b = line1a + (pitch>>3);
		line2b = line2a + (pitch>>3);

		for(x=0; x<width; x++)
		{
			r = (*line1a++);
			g1= (*line1b++);
			g2= (*line2a++);
			b = (*line2b++);

			/* 10 bit */
			g = (g1+g2)>>1;
			*g_row_ptr++ = g;
			*rg_row_ptr++ = ((r-g)>>1)+512;
			*bg_row_ptr++ = ((b-g)>>1)+512;
			*gdiff_row_ptr++ = (g1-g2+1024)>>1;
		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch - width;
		rg_row_ptr += byr1_pitch - width;
		bg_row_ptr += byr1_pitch - width;
		gdiff_row_ptr += byr1_pitch - width;
	}
	for (; row < height; row++)
	{
		PIXEL g, g1, g2, r, b;
		PIXEL *line1,*line2;

		for(x=0; x<width; x++)
		{
			*g_row_ptr++ = 0;
			*rg_row_ptr++ = 0;
			*bg_row_ptr++ = 0;
			*gdiff_row_ptr++ = 0;
		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch - width;
		rg_row_ptr += byr1_pitch - width;
		bg_row_ptr += byr1_pitch - width;
		gdiff_row_ptr += byr1_pitch - width;
	}

  #else  // 38fps Medium

	for (row = 0; row < display_height; row++)
	{
		PIXEL *line1a,*line2a;
		PIXEL *line1b,*line2b;

		line1a = &byr2_row_ptr[row * pitch/2];
		line2a = line1a + (pitch>>2);
		line1b = line1a + (pitch>>3);
		line2b = line2a + (pitch>>3);

		{
			__m128i *line1aptr_epi16 = (__m128i *)line1a;
			__m128i *line2aptr_epi16 = (__m128i *)line2a;
			__m128i *line1bptr_epi16 = (__m128i *)line1b;
			__m128i *line2bptr_epi16 = (__m128i *)line2b;
			__m128i *gptr_epi16 = (__m128i *)g_row_ptr;
			__m128i *gdiffptr_epi16 = (__m128i *)gdiff_row_ptr;
			__m128i *rgptr_epi16 = (__m128i *)rg_row_ptr;
			__m128i *bgptr_epi16 = (__m128i *)bg_row_ptr;

			__m128i g1_epi16;
			__m128i g2_epi16;
			__m128i r_epi16;
			__m128i b_epi16;

			__m128i g_epi16;
			__m128i gdiff_epi16;
			__m128i rg_epi16;
			__m128i bg_epi16;

			const __m128i rounding_epi16 = _mm_set1_epi16(512);


			for(x=0; x<width; x+=8)
			{
				// Read the first group of 8 16-bit packed 12-bit pixels
				r_epi16 = _mm_load_si128(line1aptr_epi16++);
				g1_epi16 = _mm_load_si128(line1bptr_epi16++);
				g2_epi16 = _mm_load_si128(line2aptr_epi16++);
				b_epi16 = _mm_load_si128(line2bptr_epi16++);

				g_epi16 = _mm_adds_epi16(g1_epi16,g2_epi16);
				g_epi16 = _mm_srai_epi16(g_epi16, 1);
				_mm_store_si128(gptr_epi16++, g_epi16);

				rg_epi16 = _mm_subs_epi16(r_epi16, g_epi16);
				rg_epi16 = _mm_srai_epi16(rg_epi16, 1);
				rg_epi16 = _mm_adds_epi16(rg_epi16,rounding_epi16);
				_mm_store_si128(rgptr_epi16++, rg_epi16);

				bg_epi16 = _mm_subs_epi16(b_epi16, g_epi16);
				bg_epi16 = _mm_srai_epi16(bg_epi16, 1);
				bg_epi16 = _mm_adds_epi16(bg_epi16,rounding_epi16);
				_mm_store_si128(bgptr_epi16++, bg_epi16);

				gdiff_epi16 = _mm_subs_epi16(g1_epi16, g2_epi16);
				gdiff_epi16 = _mm_adds_epi16(gdiff_epi16,rounding_epi16);
				gdiff_epi16 = _mm_adds_epi16(gdiff_epi16,rounding_epi16);
				gdiff_epi16 = _mm_srai_epi16(gdiff_epi16, 1);
				_mm_store_si128(gdiffptr_epi16++, gdiff_epi16);

			}
		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch;// - width;
		rg_row_ptr += byr1_pitch;// - width;
		bg_row_ptr += byr1_pitch;// - width;
		gdiff_row_ptr += byr1_pitch;// - width;
	}
	for (; row < height; row++)
	{
		for(x=0; x<width; x++)
		{
			*g_row_ptr++ = 0;
			*rg_row_ptr++ = 0;
			*bg_row_ptr++ = 0;
			*gdiff_row_ptr++ = 0;
		}

		// Advance to the next rows in the input and output images
		g_row_ptr += byr1_pitch - width;
		rg_row_ptr += byr1_pitch - width;
		bg_row_ptr += byr1_pitch - width;
		gdiff_row_ptr += byr1_pitch - width;
	}
  #endif
#endif


	// Set the image parameters for each channel
	for (i = 0; i < 4; i++)
	{
		IMAGE *image = frame->channel[i];
		int band;

		// Set the image scale
		for (band = 0; band < IMAGE_NUM_BANDS; band++)
			image->scale[band] = 1;

		// Set the pixel type
		image->pixel_type[0] = PIXEL_TYPE_16S;
	}
}


/* ---- ConvertLowpassRGB444ToRGBA64_sse2 ---- */
void ConvertLowpassRGB444ToRGBA64_sse2(PIXEL *plane_array[], int pitch_array[],
								  uint8_t *output_buffer, int output_pitch,
								  ROI roi, bool inverted, int shift)
{
	PIXEL *r_row_ptr;
	PIXEL *g_row_ptr;
	PIXEL *b_row_ptr;
	PIXEL *a_row_ptr;
	int r_row_pitch;
	int g_row_pitch;
	int b_row_pitch;
	int a_row_pitch;
	//int r_prescale;
	//int g_prescale;
	//int b_prescale;
	PIXEL16U *argb_row_ptr;

	int output_height = roi.height;

	//size_t output_row_size = output_pitch;

	int row;
	int column;

	const bool saturate = true;
	const int rgb_max = USHRT_MAX;
	//const int alpha = USHRT_MAX;

	//alpha_Companded likely doesn't set as the is not does to go through Convert4444LinesToOutput

	// Get pointers to the rows in the lowpass band of each channel
	r_row_ptr = plane_array[1];		r_row_pitch = pitch_array[1]/sizeof(PIXEL);
	g_row_ptr = plane_array[0];		g_row_pitch = pitch_array[0]/sizeof(PIXEL);
	b_row_ptr = plane_array[2];		b_row_pitch = pitch_array[2]/sizeof(PIXEL);
	a_row_ptr = plane_array[3];		a_row_pitch = pitch_array[3]/sizeof(PIXEL);

	// Convert the output pitch to units of pixels
	output_pitch /= sizeof(PIXEL);

	argb_row_ptr = (PIXEL16U *)output_buffer;
	if (inverted) {
		argb_row_ptr += (output_height - 1) * output_pitch;
		output_pitch = NEG(output_pitch);
	}

	for (row = 0; row < output_height; row++)
	{
		PIXEL16U *argb_ptr = argb_row_ptr;
		// Start at the leftmost column
		column = 0;

		// Clear the output row (for debugging)
		//memset(argb_row_ptr, 0, output_row_size);

		// Process the rest of the row
		for(; column < roi.width; column++)
		{
			int r;
			int g;
			int b;
			int a;

			// Load the tuple of RGB values
			r = r_row_ptr[column];
			g = g_row_ptr[column];
			b = b_row_ptr[column];
			a = a_row_ptr[column];

			//r >>= r_prescale;
			//g >>= g_prescale;
			//b >>= b_prescale;

			// Scale the lowpass values to 16 bits
			r <<= shift;
			g <<= shift;
			b <<= shift;
			a <<= shift;

			// Remove the alpha encoding curve.
			//a -= 16<<8;
			//a <<= 8;
			//a += 111;
			//a /= 223;
			//12-bit SSE calibrated code
			//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
			//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
			//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));

			a >>= 4; //12-bit
			a -= alphacompandDCoffset;
			a <<= 3; //15-bit
			a *= alphacompandGain;
			a >>= 16; //12-bit
			a <<= 4; // 16-bit;

			if (saturate)
			{
				if (r < 0) r = 0; else if (r > rgb_max) r = rgb_max;
				if (g < 0) g = 0; else if (g > rgb_max) g = rgb_max;
				if (b < 0) b = 0; else if (b > rgb_max) b = rgb_max;
				if (a < 0) a = 0; else if (a > rgb_max) a = rgb_max;
			}

			*(argb_ptr++) = r;
			*(argb_ptr++) = g;
			*(argb_ptr++) = b;
			*(argb_ptr++) = a;
		}

		// Advance the row pointers into each lowpass band
		r_row_ptr += r_row_pitch;
		g_row_ptr += g_row_pitch;
		b_row_ptr += b_row_pitch;
		a_row_ptr += a_row_pitch;

		// Advance the row pointer into the output buffer
		argb_row_ptr += output_pitch;
	}
}


/* ---- ConvertLowpassRGB444ToB64A_sse2 ---- */
void ConvertLowpassRGB444ToB64A_sse2(PIXEL *plane_array[], int pitch_array[],
								uint8_t *output_buffer, int output_pitch,
								ROI roi, bool inverted, int shift, int num_channels)
{
	PIXEL *r_row_ptr;
	PIXEL *g_row_ptr;
	PIXEL *b_row_ptr;
	PIXEL *a_row_ptr = NULL;
	int r_row_pitch;
	int g_row_pitch;
	int b_row_pitch;
	int a_row_pitch;
	//int r_prescale;
	//int g_prescale;
	//int b_prescale;
	PIXEL16U *argb_row_ptr;

	int output_height = roi.height;

	//size_t output_row_size = output_pitch;

	int row;
	int column;

	const bool saturate = 1;
	const int rgb_max = USHRT_MAX;
	const int alpha = USHRT_MAX;

	// Get pointers to the rows in the lowpass band of each channel
	r_row_ptr = (PIXEL *)plane_array[1];		r_row_pitch = pitch_array[1]/sizeof(PIXEL);
	g_row_ptr = (PIXEL *)plane_array[0];		g_row_pitch = pitch_array[0]/sizeof(PIXEL);
	b_row_ptr = (PIXEL *)plane_array[2];		b_row_pitch = pitch_array[2]/sizeof(PIXEL);
	if (num_channels == 4) {
		a_row_ptr = (PIXEL *)plane_array[3];	a_row_pitch = pitch_array[3]/sizeof(PIXEL);
	}

	// Convert the output pitch to units of pixels
	output_pitch /= sizeof(PIXEL);

	argb_row_ptr = (PIXEL16U *)output_buffer;
	if (inverted) {
		argb_row_ptr += (output_height - 1) * output_pitch;
		output_pitch = NEG(output_pitch);
	}

	for (row = 0; row < output_height; row++)
	{
		// Start at the leftmost column
		column = 0;

		// Clear the output row (for debugging)
		//memset(argb_row_ptr, 0, output_row_size);

		// Process the rest of the row
		if(num_channels == 4)
		{
			for(; column < roi.width; column++)
			{
				PIXEL16U *argb_ptr = &argb_row_ptr[column*4];
				int r,g,b,a;

				// Load the tuple of RGB values
				r = r_row_ptr[column];
				g = g_row_ptr[column];
				b = b_row_ptr[column];
				a = a_row_ptr[column];

				// Scale the lowpass values to 16 bits
				r <<= shift;
				g <<= shift;
				b <<= shift;
				a <<= shift;

				// Remove the alpha encoding curve.
				//a -= 16<<8;
				//a <<= 8;
				//a += 111;
				//a /= 223;
				//12-bit SSE calibrated code
				//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
				//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
				//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));

				a >>= 4; //12-bit
				a -= alphacompandDCoffset;
				a <<= 3; //15-bit
				a *= alphacompandGain;
				a >>= 16; //12-bit
				a <<= 4; // 16-bit;


				if (saturate)
				{
					if (r < 0) r = 0; else if (r > rgb_max) r = rgb_max;
					if (g < 0) g = 0; else if (g > rgb_max) g = rgb_max;
					if (b < 0) b = 0; else if (b > rgb_max) b = rgb_max;
					if (a < 0) a = 0; else if (a > rgb_max) a = rgb_max;
				}

				*(argb_ptr++) = a;
				*(argb_ptr++) = r;
				*(argb_ptr++) = g;
				*(argb_ptr++) = b;
			}
		}
		else
		{
			for(; column < roi.width; column++)
			{
				PIXEL16U *argb_ptr = &argb_row_ptr[column*4];
				int r;
				int g;
				int b;

				// Load the tuple of RGB values
				r = r_row_ptr[column];
				g = g_row_ptr[column];
				b = b_row_ptr[column];

				//r >>= r_prescale;
				//g >>= g_prescale;
				//b >>= b_prescale;

				// Scale the lowpass values to 16 bits
				r <<= shift;
				g <<= shift;
				b <<= shift;

				if (saturate)
				{
					if (r < 0) r = 0; else if (r > rgb_max) r = rgb_max;
					if (g < 0) g = 0; else if (g > rgb_max) g = rgb_max;
					if (b < 0) b = 0; else if (b > rgb_max) b = rgb_max;
				}

				*(argb_ptr++) = alpha;
				*(argb_ptr++) = r;
				*(argb_ptr++) = g;
				*(argb_ptr++) = b;
			}
		}

		// Advance the row pointers into each lowpass band
		r_row_ptr += r_row_pitch;
		g_row_ptr += g_row_pitch;
		b_row_ptr += b_row_pitch;
		if (num_channels == 4)
			a_row_ptr += a_row_pitch;

		// Advance the row pointer into the output buffer
		argb_row_ptr += output_pitch;
	}
}


/* ---- ConvertLowpass16sToRGBNoIPPFast_sse2 ---- */
void ConvertLowpass16sToRGBNoIPPFast_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, int colorspace, bool inverted, int descale)
{
	PIXEL *plane[3];
	int pitch[3];
	ROI roi;
	int channel;

	//CG_601
	int y_offset = 16; // not VIDEO_RGB & not YUV709
	int ymult = 128*149;	//7bit 1.164
	int r_vmult = 204;		//7bit 1.596
	int g_vmult = 208;		//8bit 0.813
	int g_umult = 100;		//8bit 0.391
	int b_umult = 129;		//6bit 2.018
	int saturate = 1;

	//if(colorspace & COLOR_SPACE_422_TO_444)
	//{
	//	upconvert422to444 = 1;
	//}

	switch(colorspace & COLORSPACE_MASK)
	{
	case COLOR_SPACE_CG_601:
		y_offset = 16;		// not VIDEO_RGB & not YUV709
		ymult = 128*149;	//7bit 1.164
		r_vmult = 204;		//7bit 1.596
		g_vmult = 208;		//8bit 0.813
		g_umult = 100;		//8bit 0.391
		b_umult = 129;		//6bit 2.018
		saturate = 1;
		break;

	default:// assert(0);
	case COLOR_SPACE_CG_709:
		y_offset = 16;
		ymult = 128*149;	//7bit 1.164
		r_vmult = 230;		//7bit 1.793
		g_vmult = 137;		//8bit 0.534
		g_umult = 55;		//8bit 0.213
		b_umult = 135;		//6bit 2.115
		saturate = 1;
		break;

	case COLOR_SPACE_VS_601:
		y_offset = 0;
		ymult = 128*128;	//7bit 1.0
		r_vmult = 175;		//7bit 1.371
		g_vmult = 179;		//8bit 0.698
		g_umult = 86;		//8bit 0.336
		b_umult = 111;		//6bit 1.732
		saturate = 0;
		break;

	case COLOR_SPACE_VS_709:
		y_offset = 0;
		ymult = 128*128;	//7bit 1.0
		r_vmult = 197;		//7bit 1.540
		g_vmult = 118;		//8bit 0.459
		g_umult = 47;		//8bit 0.183
		b_umult = 116;		//6bit 1.816
		saturate = 0;
		break;
	}



#if (_USE_YCBCR == 0) || (_ENABLE_GAMMA_CORRECTION == 1)
	// Check that the correct compiler time switches are set correctly
	assert(0);
#endif

	// We use 16-bit fixed-point arithmetic to approximate the color conversion coefficients
	//
	// Floating point arithmetic is
	//
	// R = 1.164 * (Y - 16) + 1.596 * (V - 128);
	// G = 1.164 * (Y - 16) - 0.813 * (V - 128) - 0.392 * (U - 128);
	// B = 1.164 * (Y - 16) + 2.017 * (U - 128);
	//
	// Fixed point approximation (8-bit) is
	//
	// Y = (Y << 1) -  32;
	// U = (U << 1) - 256;
	// V = (V << 1) - 256;
	// R = (149 * Y + 204 * V) >> 8;
	// G = (149 * Y - 104 * V - 50 * U) >> 8;
	// B = (149 * Y + 258 * U) >> 8;
	//
	// Fixed point approximation (7-bit) is
	//
	// Y = (Y << 1) -  16;
	// U = (U << 1) - 256;
	// V = (V << 1) - 256;
	// R = (74 * Y + 102 * V) >> 7;
	// G = (74 * Y -  52 * V - 25 * U) >> 7;
	// B = (74 * Y + 129 * U) >> 7;
	//
	// We use 7-bit arithmetic

	// New 7 bit version to fix rounding errors 2/26/03
	// Y = Y - 16 ;
	// U = U - 128;
	// V = V - 128;
	// R = (149 * Y           + 204 * V) >> 7;
	// G = (149 * Y -  50 * U - 104 * V) >> 7;
	// B = (149 * Y + 258 * U) >> 7;
	//
	// New 6 bit version to fix rounding errors
	// Y = Y - 16 ;
	// U = U - 128;
	// V = V - 128;
	// R = ((149 * Y>>1)           + 102 * V) >> 6;
	// G = ((149 * Y>>1) -  25 * U - 52 * V) >> 6;
	// B = ((149 * Y>>1) + 129 * U) >> 6;



	// Bt.709
	// R = 1.164 * (Y - 16)                     + 1.793 * (V - 128);
	// G = 1.164 * (Y - 16) - 0.213 * (U - 128) - 0.534 * (V - 128);
	// B = 1.164 * (Y - 16) + 2.115 * (U - 128);
	//
	//
	// We use 7-bit arithmetic
	// Y = Y - 16;
	// U = U - 128;
	// V = V - 128;
	// R = (149 * Y           + 229 * V) >> 7;     // 229.5
	// G = (149 * Y -  27 * U - 68 * V) >> 7;		 //27.264  68.35
	// B = (149 * Y + 271 * U) >> 7;				 // 270.72
	//
	// New 6 bit version to fix rounding errors
	// Y = Y - 16 ;
	// U = U - 128;
	// V = V - 128;
	// R = ((149 * Y>>1)           + 115 * V - (V>>2)) >> 6;		//114.752
	// G = ((149 * Y>>1) -  ((109*U)>>3) - ((137*V)>>2) + (V>>2)) >> 6;			//13.632 approx 8 * 13.632 = 109,  137-0.25
	// B = ((149 * Y>>1) + 135 * U + (U>>2)) >> 6;
	//
	// New 6 bit version crude
	// Y = Y - 16 ;
	// U = U - 128;
	// V = V - 128;
	// R = ((149 * Y>>1)           + 115 * V ) >> 6;		//114.752
	// G = ((149 * Y>>1) -  14 * U -  34 * V ) >> 6;		//13.632 approx 8 * 13.632 = 109,  137-0.25
	// B = ((149 * Y>>1) + 135 * U           ) >> 6;


	// Only 24 and 32 bit true color RGB formats are supported
	assert(format == COLOR_FORMAT_RGB24 || format == COLOR_FORMAT_RGB32);

	// Convert from pixel to byte data
	for (channel = 0; channel < 3; channel++)
	{
		IMAGE *image = images[channel];

		plane[channel] = (PIXEL *)(image->band[0]);
		pitch[channel] = image->pitch/sizeof(PIXEL);

		if (channel == 0) {
			roi.width = image->width;
			roi.height = image->height;
		}
	}

	// Output to RGB24 format?
	if (format == COLOR_FORMAT_RGB24)
	{
		PIXEL *Y_row, *U_row, *V_row;
		int Y_pitch, U_pitch, V_pitch;
		int Y_prescale, U_prescale, V_prescale;
		uint8_t *RGB_row;
		int row, column;

		Y_row = plane[0]; Y_pitch = pitch[0]; Y_prescale = descale + PRESCALE_LUMA;
		U_row = plane[1]; U_pitch = pitch[1]; U_prescale = descale + PRESCALE_CHROMA;
		V_row = plane[2]; V_pitch = pitch[2]; V_prescale = descale + PRESCALE_CHROMA;

		RGB_row = &output_buffer[0];
		if (inverted) {
			RGB_row += (output_height - 1) * output_pitch;
			output_pitch = -output_pitch;
		}

		for (row = 0; row < output_height; row++)
		{
			//int column_step = 16;
			//int post_column = roi.width - (roi.width % column_step);
			//uint8_t *RGB_ptr = RGB_row;
			//int *RGB_int_ptr = (int *)RGB_ptr;

#if MMXSUPPORTED //TODO DANREMOVE
			__m64 *Y_ptr = (__m64 *)Y_row;
			__m64 *U_ptr = (__m64 *)U_row;
			__m64 *V_ptr = (__m64 *)V_row;
			__m64 *output_ptr = (__m64 *)RGB_ptr;
#endif

			column = 0;
#if MMXSUPPORTED //TODO DANREMOVE
			// Convert the YUV422 frame back into RGB in sets of 2 pixels
			for (; column < post_column; column += column_step)
			{
				__m64 R1, G1, B1;
				__m64 R2, G2, B2;
				__m64 R_pi8, G_pi8, B_pi8;
				__m64 Y, U, V;
				__m64 Y_pi8, U_pi8, V_pi8;
				__m64 temp, temp2;
				__m64 RGB;
				__m64 RG;
				__m64 BZ;
				__m64 RGBZ;

				/***** Load the first eight YCbCr values *****/

				// Convert 16-bit signed lowpass pixels into 8-bit unsigned frame pixels
				temp = *Y_ptr++; temp2 = *Y_ptr++;
				temp = _mm_srai_pi16(temp, Y_prescale);
				temp2 = _mm_srai_pi16(temp2, Y_prescale);
				Y_pi8 = _mm_packs_pu16(temp, temp2);

				temp = *U_ptr++; temp2 = *U_ptr++;
				temp = _mm_srai_pi16(temp, V_prescale);
				temp2 = _mm_srai_pi16(temp2, V_prescale);
				V_pi8 = _mm_packs_pu16(temp, temp2);

				temp = *V_ptr++; temp2 = *V_ptr++;
				temp = _mm_srai_pi16(temp, U_prescale);
				temp2 = _mm_srai_pi16(temp2, U_prescale);
				U_pi8 = _mm_packs_pu16(temp, temp2);

#if STRICT_SATURATE		// Perform strict saturation on YUV if required
				if (saturate)
				{
					Y_pi8 = _mm_subs_pu8(Y_pi8, _mm_set1_pi8(16));
					Y_pi8 = _mm_adds_pu8(Y_pi8, _mm_set1_pi8(36));	// 36 = 16 + 20 = 16 + (255-235)
					Y_pi8 = _mm_subs_pu8(Y_pi8, _mm_set1_pi8(20));

					U_pi8 = _mm_subs_pu8(U_pi8, _mm_set1_pi8(16));
					U_pi8 = _mm_adds_pu8(U_pi8, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
					U_pi8 = _mm_subs_pu8(U_pi8, _mm_set1_pi8(15));

					V_pi8 = _mm_subs_pu8(V_pi8, _mm_set1_pi8(16));
					V_pi8 = _mm_adds_pu8(V_pi8, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
					V_pi8 = _mm_subs_pu8(V_pi8, _mm_set1_pi8(15));
				}
#endif

				/***** Calculate the first four RGB values *****/
				// Unpack the first four Y value
				Y = _mm_unpacklo_pi8(Y_pi8, _mm_setzero_si64());

				// Set the first four CbCr values
				U = _mm_unpacklo_pi8(U_pi8, _mm_setzero_si64());
				V = _mm_unpacklo_pi8(V_pi8, _mm_setzero_si64());
				U = _mm_shuffle_pi16(U, _MM_SHUFFLE(1, 1, 0, 0));
				V = _mm_shuffle_pi16(V, _MM_SHUFFLE(1, 1, 0, 0));

				// Convert YCbCr to RGB
	//			Y = _mm_slli_pi16(Y, 1);
	//			U = _mm_slli_pi16(U, 1);
	//			V = _mm_slli_pi16(V, 1);

				temp = _mm_set1_pi16(y_offset);
				Y = _mm_subs_pi16(Y, temp);
				temp = _mm_set1_pi16(128);
				U = _mm_subs_pi16(U, temp);
				V = _mm_subs_pi16(V, temp);

				Y = _mm_slli_pi16(Y, 7);			// This code fix an overflow case where very bright
				temp = _mm_set1_pi16(ymult);		//pixel with some color produced interim values over 32768
				Y = _mm_mulhi_pi16(Y, temp);
				Y = _mm_slli_pi16(Y, 1);

				// Calculate R
				temp = _mm_set1_pi16(r_vmult);
				temp = _mm_mullo_pi16(V, temp);
				temp = _mm_srai_pi16(temp, 1); //7bit to 6
				R1 = _mm_adds_pi16(Y, temp);
				R1 = _mm_srai_pi16(R1, 6);

				// Calculate G
				temp = _mm_set1_pi16(g_vmult);
				temp = _mm_mullo_pi16(V, temp);
				temp = _mm_srai_pi16(temp, 2); //8bit to 6
				G1 = _mm_subs_pi16(Y, temp);
				temp = _mm_set1_pi16(g_umult);
				temp = _mm_mullo_pi16(U, temp);
				temp = _mm_srai_pi16(temp, 2); //8bit to 6
				G1 = _mm_subs_pi16(G1, temp);
				G1 = _mm_srai_pi16(G1, 6);

				// Calculate B
				temp = _mm_set1_pi16(b_umult);
				temp = _mm_mullo_pi16(U, temp);
				B1 = _mm_adds_pi16(Y, temp);
				B1 = _mm_srai_pi16(B1, 6);


				/***** Calculate the second four RGB values *****/
				// Unpack the second four Y value
				Y = _mm_unpackhi_pi8(Y_pi8, _mm_setzero_si64());

				// Set the second four CbCr values
				U = _mm_unpacklo_pi8(U_pi8, _mm_setzero_si64());
				V = _mm_unpacklo_pi8(V_pi8, _mm_setzero_si64());
				U = _mm_shuffle_pi16(U, _MM_SHUFFLE(3, 3, 2, 2));
				V = _mm_shuffle_pi16(V, _MM_SHUFFLE(3, 3, 2, 2));

				// Convert YCbCr to RGB
//				Y = _mm_slli_pi16(Y, 1);
//				U = _mm_slli_pi16(U, 1);
//				V = _mm_slli_pi16(V, 1);

				temp = _mm_set1_pi16(y_offset);
				Y = _mm_subs_pi16(Y, temp);
				temp = _mm_set1_pi16(128);
				U = _mm_subs_pi16(U, temp);
				V = _mm_subs_pi16(V, temp);

				Y = _mm_slli_pi16(Y, 7);			// This code fix an overflow case where very bright
				temp = _mm_set1_pi16(ymult);		//pixel with some color produced interim values over 32768
				Y = _mm_mulhi_pi16(Y, temp);
				Y = _mm_slli_pi16(Y, 1);

				// Calculate R
				temp = _mm_set1_pi16(r_vmult);
				temp = _mm_mullo_pi16(V, temp);
				temp = _mm_srai_pi16(temp, 1); //7bit to 6
				R2 = _mm_adds_pi16(Y, temp);
				R2 = _mm_srai_pi16(R2, 6);

				// Calculate G
				temp = _mm_set1_pi16(g_vmult);
				temp = _mm_mullo_pi16(V, temp);
				temp = _mm_srai_pi16(temp, 2); //8bit to 6
				G2 = _mm_subs_pi16(Y, temp);
				temp = _mm_set1_pi16(g_umult);
				temp = _mm_mullo_pi16(U, temp);
				temp = _mm_srai_pi16(temp, 2); //8bit to 6
				G2 = _mm_subs_pi16(G2, temp);
				G2 = _mm_srai_pi16(G2, 6);

				// Calculate B
				temp = _mm_set1_pi16(b_umult);
				temp = _mm_mullo_pi16(U, temp);
				B2 = _mm_adds_pi16(Y, temp);
				B2 = _mm_srai_pi16(B2, 6);


				// Prepare to store the eight RGB values
				B_pi8 = _mm_packs_pu16(R1, R2);
				G_pi8 = _mm_packs_pu16(G1, G2);
				R_pi8 = _mm_packs_pu16(B1, B2);




				// Interleave the first four red and green values
				RG = _mm_unpacklo_pi8(R_pi8, G_pi8);

				// Interleave the first four blue values with zero
				BZ = _mm_unpacklo_pi8(B_pi8, _mm_setzero_si64());

				// Interleave the first two RGBZ tuples
				RGBZ = _mm_unpacklo_pi16(RG, BZ);

				// Get the first RGB tuple with zeros in the rest of the word
				RGB = _mm_unpacklo_pi32(RGBZ, _mm_setzero_si64());

				// Get the second RGB tuple with zeros in the rest of the word
				RGBZ = _mm_unpackhi_pi32(RGBZ, _mm_setzero_si64());
				RGBZ = _mm_slli_si64(RGBZ, 3 * 8);

				// Insert the second RGB tuple into the output word
				RGB = _mm_or_si64(RGB, RGBZ);

				// Now have two RGB tuples with two zero bytes in the rest of the word

				// Interleave the second two RGBZ tuples
				RGBZ = _mm_unpackhi_pi16(RG, BZ);

				// Insert the first two red and green values into the output word
				RGB = _mm_or_si64(RGB, _mm_slli_si64(RGBZ, 6 * 8));

				// Store the first group of eight bytes of RGB values
				*(output_ptr++) = RGB;

				// Shift the blue value into position
				RGB = _mm_slli_si64(RGBZ, 5 * 8);
				RGB = _mm_srli_si64(RGB, 7 * 8);

				// Shift the second RGB tuple into position
				RGBZ = _mm_unpackhi_pi32(RGBZ, _mm_setzero_si64());
				RGBZ = _mm_slli_si64(RGBZ, 8);

				// Insert the second RGB tuple into the output word
				RGB = _mm_or_si64(RGB, RGBZ);

				// Now have four output bytes in the lower half of the word

				// Interleave the second four red and green values
				RG = _mm_unpackhi_pi8(R_pi8, G_pi8);

				// Interleave the second four blue values with zero
				BZ = _mm_unpackhi_pi8(B_pi8, _mm_setzero_si64());

				// Interleave the third two RGBZ tuples
				RGBZ = _mm_unpacklo_pi16(RG, BZ);

				// Insert the first RGB tuple into the output word
				RGB = _mm_unpacklo_pi32(RGB, RGBZ);

				// Shift the red value from the second RGB tuple into position
				temp = _mm_srli_si64(RGBZ, 4 * 8);
				temp = _mm_slli_si64(temp, 7 * 8);

				// Insert the red value into the upper byte of the output word
				RGB = _mm_or_si64(RGB, temp);

				// Store the second group of eight bytes of RGB values
				*(output_ptr++) = RGB;

				// Shift the green and blue values into position
				RGB = _mm_srli_si64(RGBZ, 5 * 8);

				// Interleave the fourth two RGBZ tuples
				RGBZ = _mm_unpackhi_pi16(RG, BZ);

				// Shift the next RGB tuple into position
				temp = _mm_unpacklo_pi32(RGBZ, _mm_setzero_si64());
				temp = _mm_slli_si64(temp, 2 * 8);

				// Insert the RGB tuple into the output word
				RGB = _mm_or_si64(RGB, temp);

				// Shift the last RGB tuple into position
				temp = _mm_unpackhi_pi32(RGBZ, _mm_setzero_si64());
				temp = _mm_slli_si64(temp, 5 * 8);

				// Insert the last RGB tuple into the output word
				RGB = _mm_or_si64(RGB, temp);

				// Store the third group of eight bytes of RGB values
				*(output_ptr++) = RGB;


				/***** Load the second eight Y values *****/

				// Convert 16-bit signed lowpass pixels into 8-bit unsigned frame pixels
				temp = *Y_ptr++; temp2 = *Y_ptr++;
				temp = _mm_srai_pi16(temp, Y_prescale);
				temp2 = _mm_srai_pi16(temp2, Y_prescale);
				Y_pi8 = _mm_packs_pu16(temp, temp2);

#if STRICT_SATURATE
				if (saturate)
				{
					// Perform strict saturation on YUV if required
					Y_pi8 = _mm_subs_pu8(Y_pi8, _mm_set1_pi8(16));
					Y_pi8 = _mm_adds_pu8(Y_pi8, _mm_set1_pi8(36));	// 36 = 16 + 20 = 16 + (255-235)
					Y_pi8 = _mm_subs_pu8(Y_pi8, _mm_set1_pi8(20));
				}
#endif

				/***** Calculate the third four RGB values *****/

				// Unpack the first four Y value
				Y = _mm_unpacklo_pi8(Y_pi8, _mm_setzero_si64());

				// Set the first four CbCr values
				U = _mm_unpackhi_pi8(U_pi8, _mm_setzero_si64());
				V = _mm_unpackhi_pi8(V_pi8, _mm_setzero_si64());
				U = _mm_shuffle_pi16(U, _MM_SHUFFLE(1, 1, 0, 0));
				V = _mm_shuffle_pi16(V, _MM_SHUFFLE(1, 1, 0, 0));

				// Convert YCbCr to RGB
//				Y = _mm_slli_pi16(Y, 1);
//				U = _mm_slli_pi16(U, 1);
//				V = _mm_slli_pi16(V, 1);

				temp = _mm_set1_pi16(y_offset);
				Y = _mm_subs_pi16(Y, temp);
				temp = _mm_set1_pi16(128);
				U = _mm_subs_pi16(U, temp);
				V = _mm_subs_pi16(V, temp);

				Y = _mm_slli_pi16(Y, 7);			// This code fix an overflow case where very bright
				temp = _mm_set1_pi16(ymult);		//pixel with some color produced interim values over 32768
				Y = _mm_mulhi_pi16(Y, temp);
				Y = _mm_slli_pi16(Y, 1);

				// Calculate R
				temp = _mm_set1_pi16(r_vmult);
				temp = _mm_mullo_pi16(V, temp);
				temp = _mm_srai_pi16(temp, 1); //7bit to 6
				R1 = _mm_adds_pi16(Y, temp);
				R1 = _mm_srai_pi16(R1, 6);

				// Calculate G
				temp = _mm_set1_pi16(g_vmult);
				temp = _mm_mullo_pi16(V, temp);
				temp = _mm_srai_pi16(temp, 2); //8bit to 6
				G1 = _mm_subs_pi16(Y, temp);
				temp = _mm_set1_pi16(g_umult);
				temp = _mm_mullo_pi16(U, temp);
				temp = _mm_srai_pi16(temp, 2); //8bit to 6
				G1 = _mm_subs_pi16(G1, temp);
				G1 = _mm_srai_pi16(G1, 6);

				// Calculate B
				temp = _mm_set1_pi16(b_umult);
				temp = _mm_mullo_pi16(U, temp);
				B1 = _mm_adds_pi16(Y, temp);
				B1 = _mm_srai_pi16(B1, 6);


				/***** Calculate the fourth four RGB values *****/

				// Unpack the second four Y value
				Y = _mm_unpackhi_pi8(Y_pi8, _mm_setzero_si64());

				// Set the second four CbCr values
				U = _mm_unpackhi_pi8(U_pi8, _mm_setzero_si64());
				V = _mm_unpackhi_pi8(V_pi8, _mm_setzero_si64());
				U = _mm_shuffle_pi16(U, _MM_SHUFFLE(3, 3, 2, 2));
				V = _mm_shuffle_pi16(V, _MM_SHUFFLE(3, 3, 2, 2));

				// Convert YCbCr to RGB
//				Y = _mm_slli_pi16(Y, 1);
//				U = _mm_slli_pi16(U, 1);
//				V = _mm_slli_pi16(V, 1);

				temp = _mm_set1_pi16(y_offset);
				Y = _mm_subs_pi16(Y, temp);
				temp = _mm_set1_pi16(128);
				U = _mm_subs_pi16(U, temp);
				V = _mm_subs_pi16(V, temp);

				Y = _mm_slli_pi16(Y, 7);			// This code fix an overflow case where very bright
				temp = _mm_set1_pi16(ymult);		//pixel with some color produced interim values over 32768
				Y = _mm_mulhi_pi16(Y, temp);
				Y = _mm_slli_pi16(Y, 1);

				// Calculate R
				temp = _mm_set1_pi16(r_vmult);
				temp = _mm_mullo_pi16(V, temp);
				temp = _mm_srai_pi16(temp, 1); //7bit to 6
				R2 = _mm_adds_pi16(Y, temp);
				R2 = _mm_srai_pi16(R2, 6);

				// Calculate G
				temp = _mm_set1_pi16(g_vmult);
				temp = _mm_mullo_pi16(V, temp);
				temp = _mm_srai_pi16(temp, 2); //8bit to 6
				G2 = _mm_subs_pi16(Y, temp);
				temp = _mm_set1_pi16(g_umult);
				temp = _mm_mullo_pi16(U, temp);
				temp = _mm_srai_pi16(temp, 2); //8bit to 6
				G2 = _mm_subs_pi16(G2, temp);
				G2 = _mm_srai_pi16(G2, 6);

				// Calculate B
				temp = _mm_set1_pi16(b_umult);
				temp = _mm_mullo_pi16(U, temp);
				B2 = _mm_adds_pi16(Y, temp);
				B2 = _mm_srai_pi16(B2, 6);



				// Prepare to store the eight RGB values
				B_pi8 = _mm_packs_pu16(R1, R2);
				G_pi8 = _mm_packs_pu16(G1, G2);
				R_pi8 = _mm_packs_pu16(B1, B2);

				// Interleave the first four red and green values
				RG = _mm_unpacklo_pi8(R_pi8, G_pi8);

				// Interleave the first four blue values with zero
				BZ = _mm_unpacklo_pi8(B_pi8, _mm_setzero_si64());

				// Interleave the first two RGBZ tuples
				RGBZ = _mm_unpacklo_pi16(RG, BZ);

				// Get the first RGB tuple with zeros in the rest of the word
				RGB = _mm_unpacklo_pi32(RGBZ, _mm_setzero_si64());

				// Get the second RGB tuple with zeros in the rest of the word
				RGBZ = _mm_unpackhi_pi32(RGBZ, _mm_setzero_si64());
				RGBZ = _mm_slli_si64(RGBZ, 3 * 8);

				// Insert the second RGB tuple into the output word
				RGB = _mm_or_si64(RGB, RGBZ);

				// Now have two RGB tuples with two zero bytes in the rest of the word

				// Interleave the second two RGBZ tuples
				RGBZ = _mm_unpackhi_pi16(RG, BZ);

				// Insert the first two red and green values into the output word
				RGB = _mm_or_si64(RGB, _mm_slli_si64(RGBZ, 6 * 8));

				// Store the first group of eight bytes of RGB values
				*(output_ptr++) = RGB;

				// Shift the blue value into position
				RGB = _mm_slli_si64(RGBZ, 5 * 8);
				RGB = _mm_srli_si64(RGB, 7 * 8);

				// Shift the second RGB tuple into position
				RGBZ = _mm_unpackhi_pi32(RGBZ, _mm_setzero_si64());
				RGBZ = _mm_slli_si64(RGBZ, 8);

				// Insert the second RGB tuple into the output word
				RGB = _mm_or_si64(RGB, RGBZ);

				// Now have four output bytes in the lower half of the word

				// Interleave the second four red and green values
				RG = _mm_unpackhi_pi8(R_pi8, G_pi8);

				// Interleave the second four blue values with zero
				BZ = _mm_unpackhi_pi8(B_pi8, _mm_setzero_si64());

				// Interleave the third two RGBZ tuples
				RGBZ = _mm_unpacklo_pi16(RG, BZ);

				// Insert the first RGB tuple into the output word
				RGB = _mm_unpacklo_pi32(RGB, RGBZ);

				// Shift the red value from the second RGB tuple into position
				temp = _mm_srli_si64(RGBZ, 4 * 8);
				temp = _mm_slli_si64(temp, 7 * 8);

				// Insert the red value into the upper byte of the output word
				RGB = _mm_or_si64(RGB, temp);

				// Store the second group of eight bytes of RGB values
				*(output_ptr++) = RGB;

				// Shift the green and blue values into position
				RGB = _mm_srli_si64(RGBZ, 5 * 8);

				// Interleave the fourth two RGBZ tuples
				RGBZ = _mm_unpackhi_pi16(RG, BZ);

				// Shift the next RGB tuple into position
				temp = _mm_unpacklo_pi32(RGBZ, _mm_setzero_si64());
				temp = _mm_slli_si64(temp, 2 * 8);

				// Insert the RGB tuple into the output word
				RGB = _mm_or_si64(RGB, temp);

				// Shift the last RGB tuple into position
				temp = _mm_unpackhi_pi32(RGBZ, _mm_setzero_si64());
				temp = _mm_slli_si64(temp, 5 * 8);

				// Insert the last RGB tuple into the output word
				RGB = _mm_or_si64(RGB, temp);

				// Store the third group of eight bytes of RGB values
				*(output_ptr++) = RGB;

			}

			// Clear the MMX registers
			//_mm_empty();

			// Check that the loop ends at the right position
			assert(column == post_column);
#endif
			// Process the rest of the row with 7-bit fixed point arithmetic
			for(; column < roi.width; column += 2) {
				int R, G, B;
				int Y, U, V;
				uint8_t *RGB_ptr = &RGB_row[column*3];

				// Convert the first set of YCbCr values
				if(saturate)
				{
					Y = SATURATE_Y(Y_row[column]    >> Y_prescale);
					V = SATURATE_Cr(U_row[column/2] >> V_prescale);
					U = SATURATE_Cb(V_row[column/2] >> U_prescale);
				}
				else
				{
					Y = (Y_row[column]   >> Y_prescale);
					V = (U_row[column/2] >> V_prescale);
					U = (V_row[column/2] >> U_prescale);
				}

				Y = Y - y_offset;
				U = U - 128;
				V = V - 128;

				Y = Y * ymult >> 7;

				R = (Y           + r_vmult * V) >> 7;
				G = (Y*2 -  g_umult * U - g_vmult * V) >> 8;
				B = (Y + 2 * b_umult * U) >> 7;

				RGB_ptr[0] = SATURATE_8U(B);
				RGB_ptr[1] = SATURATE_8U(G);
				RGB_ptr[2] = SATURATE_8U(R);

				// Convert the second set of YCbCr values
				if(saturate)
					Y = SATURATE_Y(Y_row[column+1] >> Y_prescale);
				else
					Y = (Y_row[column+1] >> Y_prescale);

				Y = Y - y_offset;
				Y = Y * ymult >> 7;

				R = (Y           + r_vmult * V) >> 7;
				G = (Y*2 -  g_umult * U - g_vmult * V) >> 8;
				B = (Y + 2 * b_umult * U) >> 7;

				RGB_ptr[3] = SATURATE_8U(B);
				RGB_ptr[4] = SATURATE_8U(G);
				RGB_ptr[5] = SATURATE_8U(R);
			}

			// Fill the rest of the output row with black
			for (; column < output_width; column++)
			{
				uint8_t *RGB_ptr = &RGB_row[column*3];

				RGB_ptr[0] = 0;
				RGB_ptr[1] = 0;
				RGB_ptr[2] = 0;
			}

			// Advance the YUV pointers
			Y_row += Y_pitch;
			U_row += U_pitch;
			V_row += V_pitch;

			// Advance the RGB pointers
			RGB_row += output_pitch;
		}
	}

	else	// Output format is RGB32 so set the alpha channel to the default
	{
		PIXEL *Y_row, *U_row, *V_row;
		int Y_pitch, U_pitch, V_pitch;
		int Y_prescale, U_prescale, V_prescale;
		uint8_t *RGBA_row;
		int row, column;
		//int column_step = 2;

		Y_row = plane[0]; Y_pitch = pitch[0]; Y_prescale = descale + PRESCALE_LUMA;
		U_row = plane[1]; U_pitch = pitch[1]; U_prescale = descale + PRESCALE_CHROMA;
		V_row = plane[2]; V_pitch = pitch[2]; V_prescale = descale + PRESCALE_CHROMA;

		RGBA_row = &output_buffer[0];
		if(inverted) {
			RGBA_row += (output_height - 1) * output_pitch;
			output_pitch = -output_pitch;
		}

		for (row = 0; row < output_height; row++)
		{
			column = 0;
			int column_step = 16;
			int post_column = roi.width - (roi.width % column_step);
			__m128i *Y_ptr = (__m128i *)Y_row;
			__m128i *U_ptr = (__m128i *)U_row;
			__m128i *V_ptr = (__m128i *)V_row;
			__m128i *RGBA_ptr = (__m128i *)RGBA_row;

			// Convert the YUV422 frame back into RGB in sets of 2 pixels
			for(; column < post_column; column += column_step)
			{
				__m128i R1, G1, B1;
				__m128i R2, G2, B2;
				__m128i R_pi8, G_pi8, B_pi8;
				__m128i Y, U, V;
				__m128i Y_pi8, U_pi8, V_pi8;
				__m128i temp, temp2;
				__m128i RGBA;

				/***** Load sixteen YCbCr values and eight each U, V value *****/

				// Convert 16-bit signed lowpass pixels into 8-bit unsigned pixels,
                // packing into three 128-bit SSE vectors (one per channel).
                // Otto: Yes, I see that the U comes from the V pointer, and the V
                // comes from the U pointer. I don't know why.
				temp  = *Y_ptr++;
                temp2 = *Y_ptr++;
				temp  = _mm_srai_epi16(temp,  Y_prescale);
				temp2 = _mm_srai_epi16(temp2, Y_prescale);
				Y_pi8 = _mm_packus_epi16(temp, temp2);

				temp  = *U_ptr++;
				temp  = _mm_srai_epi16(temp, V_prescale);
				V_pi8 = _mm_packus_epi16(temp, _mm_setzero_si128());

				temp  = *V_ptr++;
				temp  = _mm_srai_epi16(temp, U_prescale);
				U_pi8 = _mm_packus_epi16(temp, _mm_setzero_si128());

#if STRICT_SATURATE
				// Perform strict saturation on YUV if required
				if(saturate)
				{
					Y_pi8 = _mm_subs_epu8(Y_pi8, _mm_set1_pi8(16));
					Y_pi8 = _mm_adds_epu8(Y_pi8, _mm_set1_pi8(36));	// 36 = 16 + 20 = 16 + (255-235)
					Y_pi8 = _mm_subs_epu8(Y_pi8, _mm_set1_pi8(20));

					U_pi8 = _mm_subs_epu8(U_pi8, _mm_set1_pi8(16));
					U_pi8 = _mm_adds_epu8(U_pi8, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
					U_pi8 = _mm_subs_epu8(U_pi8, _mm_set1_pi8(15));

					V_pi8 = _mm_subs_epu8(V_pi8, _mm_set1_pi8(16));
					V_pi8 = _mm_adds_epu8(V_pi8, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
					V_pi8 = _mm_subs_epu8(V_pi8, _mm_set1_pi8(15));
				}
#endif

				/***** Calculate the first eight RGB values *****/
                
				// Unpack the first eight Y values
				Y = _mm_unpacklo_epi8(Y_pi8, _mm_setzero_si128());

				// Set the first eight U,V values (duplicating the first four)
				U = _mm_unpacklo_epi8(U_pi8, _mm_setzero_si128());
				V = _mm_unpacklo_epi8(V_pi8, _mm_setzero_si128());
                {
                    m128i lo, hi;
                    m128i mask;
                    mask.u64[0] = ~0ULL;
                    mask.u64[1] = 0;
                    lo.m128 = _mm_shufflelo_epi16(U, _MM_SHUFFLE(1, 1, 0, 0));
                    lo.m128 = _mm_and_si128(lo.m128, mask.m128);
                    hi.m128 = _mm_shufflelo_epi16(U, _MM_SHUFFLE(3, 3, 2, 2));
                    hi.m128 = _mm_slli_si128(hi.m128, 8);
                    U = _mm_or_si128(lo.m128, hi.m128);
                    
                    lo.m128 = _mm_shufflelo_epi16(V, _MM_SHUFFLE(1, 1, 0, 0));
                    lo.m128 = _mm_and_si128(lo.m128, mask.m128);
                    hi.m128 = _mm_shufflelo_epi16(V, _MM_SHUFFLE(3, 3, 2, 2));
                    hi.m128 = _mm_slli_si128(hi.m128, 8);
                    V = _mm_or_si128(lo.m128, hi.m128);
                }


				// Convert YUV to RGB
                
//				Y = _mm_slli_pi16(Y, 1);
//				U = _mm_slli_pi16(U, 1);
//				V = _mm_slli_pi16(V, 1);

				temp = _mm_set1_epi16( y_offset);
				Y = _mm_subs_epi16(Y, temp);
				temp = _mm_set1_epi16(128);
				U = _mm_subs_epi16(U, temp);
				V = _mm_subs_epi16(V, temp);

				Y = _mm_slli_epi16(Y, 7);			// This code fix an overflow case where very bright
				temp = _mm_set1_epi16(ymult);		//pixel with some color produced interim values over 32768
				Y = _mm_mulhi_epi16(Y, temp);
				Y = _mm_slli_epi16(Y, 1);

				// Calculate R
				temp = _mm_set1_epi16(r_vmult);
				temp = _mm_mullo_epi16(V, temp);
				temp = _mm_srai_epi16(temp, 1); //7bit to 6
				R1 = _mm_adds_epi16(Y, temp);
				R1 = _mm_srai_epi16(R1, 6);

				// Calculate G
				temp = _mm_set1_epi16(g_vmult);
				temp = _mm_mullo_epi16(V, temp);
				temp = _mm_srai_epi16(temp, 2); //8bit to 6
				G1 = _mm_subs_epi16(Y, temp);
				temp = _mm_set1_epi16(g_umult);
				temp = _mm_mullo_epi16(U, temp);
				temp = _mm_srai_epi16(temp, 2); //8bit to 6
				G1 = _mm_subs_epi16(G1, temp);
				G1 = _mm_srai_epi16(G1, 6);

				// Calculate B
				temp = _mm_set1_epi16(b_umult);
				temp = _mm_mullo_epi16(U, temp);
				B1 = _mm_adds_epi16(Y, temp);
				B1 = _mm_srai_epi16(B1, 6);


				/***** Calculate the second eight RGB values *****/
				
                // Unpack the second eight Y values
				Y = _mm_unpackhi_epi8(Y_pi8, _mm_setzero_si128());

				// Unpack the second eight U,V values (duplicating the
                // second four)
				U = _mm_unpacklo_epi8(U_pi8, _mm_setzero_si128());
				V = _mm_unpacklo_epi8(V_pi8, _mm_setzero_si128());
                {
                    m128i lo, hi;
                    m128i mask;
                    mask.u64[0] = 0;
                    mask.u64[1] = ~0ULL;
                    
                    lo.m128 = _mm_shufflehi_epi16(U, _MM_SHUFFLE(1, 1, 0, 0));
                    lo.m128 = _mm_srli_si128(lo.m128, 8);
                    hi.m128 = _mm_shufflehi_epi16(U, _MM_SHUFFLE(3, 3, 2, 2));
                    hi.m128 = _mm_and_si128(hi.m128, mask.m128);
                    U = _mm_or_si128(lo.m128, hi.m128);
                    
                    lo.m128 = _mm_shufflehi_epi16(V, _MM_SHUFFLE(1, 1, 0, 0));
                    lo.m128 = _mm_srli_si128(lo.m128, 8);
                    hi.m128 = _mm_shufflehi_epi16(V, _MM_SHUFFLE(3, 3, 2, 2));
                    hi.m128 = _mm_and_si128(hi.m128, mask.m128);
                    V = _mm_or_si128(lo.m128, hi.m128);
                }

				// Convert YUV to RGB
                
//				Y = _mm_slli_pi16(Y, 1);
//				U = _mm_slli_pi16(U, 1);
//				V = _mm_slli_pi16(V, 1);

				temp = _mm_set1_epi16( y_offset);
				Y = _mm_subs_epi16(Y, temp);
				temp = _mm_set1_epi16(128);
				U = _mm_subs_epi16(U, temp);
				V = _mm_subs_epi16(V, temp);

				Y = _mm_slli_epi16(Y, 7);			// This code fix an overflow case where very bright
				temp = _mm_set1_epi16(ymult);		//pixel with some color produced interim values over 32768
				Y = _mm_mulhi_epi16(Y, temp);
				Y = _mm_slli_epi16(Y, 1);

				// Calculate R
				temp = _mm_set1_epi16(r_vmult);
				temp = _mm_mullo_epi16(V, temp);
				temp = _mm_srai_epi16(temp, 1); //7bit to 6
				R2 = _mm_adds_epi16(Y, temp);
				R2 = _mm_srai_epi16(R2, 6);

				// Calculate G
				temp = _mm_set1_epi16(g_vmult);
				temp = _mm_mullo_epi16(V, temp);
				temp = _mm_srai_epi16(temp, 2); //8bit to 6
				G2 = _mm_subs_epi16(Y, temp);
				temp = _mm_set1_epi16(g_umult);
				temp = _mm_mullo_epi16(U, temp);
				temp = _mm_srai_epi16(temp, 2); //8bit to 6
				G2 = _mm_subs_epi16(G2, temp);
				G2 = _mm_srai_epi16(G2, 6);

				// Calculate B
				temp = _mm_set1_epi16(b_umult);
				temp = _mm_mullo_epi16(U, temp);
				B2 = _mm_adds_epi16(Y, temp);
				B2 = _mm_srai_epi16(B2, 6);


				// Prepare to store the sixteen RGB values
				B_pi8 = _mm_packus_epi16(R1, R2);
				G_pi8 = _mm_packus_epi16(G1, G2);
				R_pi8 = _mm_packus_epi16(B1, B2);

				temp  = _mm_unpacklo_epi8(R_pi8, G_pi8);
				temp2 = _mm_unpacklo_epi8(B_pi8, _mm_set1_epi8(RGBA_DEFAULT_ALPHA));

				// Store the first four RGB values
				RGBA = _mm_unpacklo_epi16(temp, temp2);
				*RGBA_ptr++ = RGBA;

				// Store the second four RGB values
				RGBA = _mm_unpackhi_epi16(temp, temp2);
				*RGBA_ptr++ = RGBA;

				temp = _mm_unpackhi_epi8(R_pi8, G_pi8);
				temp2 = _mm_unpackhi_epi8(B_pi8, _mm_set1_epi8(RGBA_DEFAULT_ALPHA));

				// Store the third four RGB values
				RGBA = _mm_unpacklo_epi16(temp, temp2);
				*RGBA_ptr++ = RGBA;

				// Store the fourth four RGB values
				RGBA = _mm_unpackhi_epi16(temp, temp2);
				*RGBA_ptr++ = RGBA;

			}

			// Check that the loop ends at the right position
			assert(column == post_column);

			// Process the rest of the row with 7-bit fixed point arithmetic
			for(; column < roi.width; column ++) {
				int R, G, B;
				int Y, U, V;
				uint8_t *RGBA_ptr = &RGBA_row[column*4];

				// Convert the first set of YCbCr values
				if(saturate)
				{
					Y = SATURATE_Y(Y_row[column]    >> Y_prescale);
					V = SATURATE_Cr(U_row[column/2] >> V_prescale);
					U = SATURATE_Cb(V_row[column/2] >> U_prescale);
				}
				else
				{
					Y = (Y_row[column]   >> Y_prescale);
					V = (U_row[column/2] >> V_prescale);
					U = (V_row[column/2] >> U_prescale);
				}

				Y = Y - y_offset;
				U = U - 128;
				V = V - 128;

				Y = Y * ymult >> 7;

				R = (Y     + r_vmult * V) >> 7;
				G = (Y*2  -  g_umult * U - g_vmult * V) >> 8;
				B = (Y + 2 * b_umult * U) >> 7;

				RGBA_ptr[0] = SATURATE_8U(B);
				RGBA_ptr[1] = SATURATE_8U(G);
				RGBA_ptr[2] = SATURATE_8U(R);
				RGBA_ptr[3] = RGBA_DEFAULT_ALPHA;

				// Convert the second set of YCbCr values
				if(saturate)
					Y = SATURATE_Y(Y_row[column+1] >> Y_prescale);
				else
					Y = (Y_row[column+1] >> Y_prescale);


				Y = Y - y_offset;
				Y = Y * ymult >> 7;

				R = (Y           + r_vmult * V) >> 7;
				G = (Y*2 -  g_umult * U - g_vmult * V) >> 8;
				B = (Y + 2 * b_umult * U) >> 7;

				RGBA_ptr[4] = SATURATE_8U(B);
				RGBA_ptr[5] = SATURATE_8U(G);
				RGBA_ptr[6] = SATURATE_8U(R);
				RGBA_ptr[7] = RGBA_DEFAULT_ALPHA;
			}

			// Advance the YUV pointers
			Y_row += Y_pitch;
			U_row += U_pitch;
			V_row += V_pitch;

			// Advance the RGB pointers
			RGBA_row += output_pitch;
		}
	}
}


/* ---- ConvertLowpass16sRGB48ToRGB_sse2 ---- */
void ConvertLowpass16sRGB48ToRGB_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, int colorspace, bool inverted, int descale, int num_channels)
{
	PIXEL *plane[CODEC_MAX_CHANNELS];
	int pitch[CODEC_MAX_CHANNELS];
	ROI roi;
	int channel;
	int saturate = 1;

	// Only 24 and 32 bit true color RGB formats are supported
	assert(format == COLOR_FORMAT_RGB24 || format == COLOR_FORMAT_RGB32);

	
	//alpha_Companded likely doesn't set as the is not does to go through Convert4444LinesToOutput

	// Convert from pixel to byte data
	for (channel = 0; channel < num_channels; channel++)
	{
		IMAGE *image = images[channel];

		plane[channel] = (PIXEL *)(image->band[0]);
		pitch[channel] = image->pitch/sizeof(PIXEL);

		if (channel == 0) {
			roi.width = image->width;
			roi.height = image->height;
		}
	}

	// Output to RGB24 format?
	if (format == COLOR_FORMAT_RGB24)
	{
		PIXEL *R_row, *G_row, *B_row;
		int R_pitch, G_pitch, B_pitch;
		int R_prescale, G_prescale, B_prescale;
		uint8_t *RGB_row;
		int row, column;

		G_row = plane[0]; G_pitch = pitch[0]; G_prescale = descale + PRESCALE_LUMA;
		R_row = plane[1]; R_pitch = pitch[1]; R_prescale = descale + PRESCALE_LUMA;
		B_row = plane[2]; B_pitch = pitch[2]; B_prescale = descale + PRESCALE_LUMA;

		RGB_row = &output_buffer[0];
		if (inverted && output_pitch > 0) {
			RGB_row += (output_height - 1) * output_pitch;
			output_pitch = -output_pitch;
		}

		for (row = 0; row < output_height; row++)
		{
			//int column_step = 16;
			//int post_column = roi.width - (roi.width % column_step);
			//__m64 *R_ptr = (__m64 *)R_row;
			//__m64 *G_ptr = (__m64 *)G_row;
			//__m64 *B_ptr = (__m64 *)B_row;
			//uint8_t *RGB_ptr = RGB_row;
			//int *RGB_int_ptr = (int *)RGB_ptr;
			//__m64 *output_ptr = (__m64 *)RGB_ptr;

			column = 0;
			// Process the rest of the row with 7-bit fixed point arithmetic
			for(; column < roi.width; column ++) {
				int R, G, B;
				uint8_t *RGB_ptr = &RGB_row[column*3];

				// Convert the first set of YCbCr values
				R = (R_row[column] >> R_prescale);
				G = (G_row[column] >> G_prescale);
				B = (B_row[column] >> B_prescale);
				if(saturate)
				{
					if(R < 0) R=0; if(R > 255) R=255;
					if(G < 0) G=0; if(G > 255) G=255;
					if(B < 0) B=0; if(B > 255) B=255;
				}

				RGB_ptr[0] = B;
				RGB_ptr[1] = G;
				RGB_ptr[2] = R;
			}

			// Fill the rest of the output row with black
			for (; column < output_width; column++)
			{
				uint8_t *RGB_ptr = &RGB_row[column*3];

				RGB_ptr[0] = 0;
				RGB_ptr[1] = 0;
				RGB_ptr[2] = 0;
			}

			// Advance the YUV pointers
			R_row += R_pitch;
			G_row += G_pitch;
			B_row += B_pitch;

			// Advance the RGB pointers
			RGB_row += output_pitch;
		}
	}

	else	// Output format is RGB32 so set the alpha channel to the default
	{
		PIXEL *R_row, *G_row, *B_row, *A_row;
		int R_pitch, G_pitch, B_pitch, A_pitch;
		int R_prescale, G_prescale, B_prescale, A_prescale;
		uint8_t *RGBA_row;
		int row, column;

		G_row = plane[0]; G_pitch = pitch[0]; G_prescale = descale + PRESCALE_LUMA;
		R_row = plane[1]; R_pitch = pitch[1]; R_prescale = descale + PRESCALE_LUMA;
		B_row = plane[2]; B_pitch = pitch[2]; B_prescale = descale + PRESCALE_LUMA;

		if(num_channels == 4)
		{
			A_row = plane[3]; A_pitch = pitch[3]; A_prescale = descale + PRESCALE_LUMA;
		}


		RGBA_row = &output_buffer[0];
		if(inverted) {
			RGBA_row += (output_height - 1) * output_pitch;
			output_pitch = -output_pitch;
		}

		for (row = 0; row < output_height; row++)
		{
			//int column_step = 16;
			//int post_column = roi.width - (roi.width % column_step);
			/*
			__m64 *R_ptr = (__m64 *)R_row;
			__m64 *G_ptr = (__m64 *)G_row;
			__m64 *B_ptr = (__m64 *)B_row;
			__m64 *A_ptr = (__m64 *)A_row;
			__m64 *RGBA_ptr = (__m64 *)RGBA_row;*/

			column = 0;
			// Process the rest of the row with 7-bit fixed point arithmetic
			for(; column < roi.width; column ++) {
				int R, G, B;
				uint8_t *RGBA_ptr = &RGBA_row[column*4];

				// Convert the first set of YCbCr values
				R = (R_row[column] >> R_prescale);
				G = (G_row[column] >> G_prescale);
				B = (B_row[column] >> B_prescale);
				if(saturate)
				{
					if(R < 0) R=0; if(R > 255) R=255;
					if(G < 0) G=0; if(G > 255) G=255;
					if(B < 0) B=0; if(B > 255) B=255;
				}

				RGBA_ptr[0] = B;
				RGBA_ptr[1] = G;
				RGBA_ptr[2] = R;

				if(num_channels == 4)
				{
					int A = A_row[column];

					// Remove the alpha encoding curve.
					//A -= 16<<A_prescale;
					//A <<= 8;
					//A += 111;
					//A /= 223;
					//12-bit SSE calibrated code
					//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
					//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
					//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));

					A >>= A_prescale; // 8-bit
					A <<= 4;// 12-bit
					A -= alphacompandDCoffset;
					A <<= 3; //15-bit
					A *= alphacompandGain;
					A >>= 16; //12-bit

					A >>= A_prescale;

					if(saturate)
					{
						if(A < 0) A=0; if(A > 255) A=255;
					}
					RGBA_ptr[3] = A;
				}
				else
					RGBA_ptr[3] = RGBA_DEFAULT_ALPHA;
			}

			// Advance the YUV pointers
			R_row += R_pitch;
			G_row += G_pitch;
			B_row += B_pitch;
			A_row += A_pitch;

			// Advance the RGB pointers
//			R_row += output_pitch;
//			G_row += output_pitch;
//			B_row += output_pitch;
			RGBA_row += output_pitch;
		}
	}
}


/* ---- ConvertLowpass16sRGBA64ToRGBA64_sse2 ---- */
void ConvertLowpass16sRGBA64ToRGBA64_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int descale, int num_channels, int format)
{
	PIXEL *plane[CODEC_MAX_CHANNELS];
	int pitch[CODEC_MAX_CHANNELS];
	ROI roi;
	int channel;
	//int saturate = 1;

	// Convert from pixel to byte data
	for (channel = 0; channel < num_channels; channel++)
	{
		IMAGE *image = images[channel];

		plane[channel] = (PIXEL *)(image->band[0]);
		pitch[channel] = image->pitch/sizeof(PIXEL);

		if (channel == 0) {
			roi.width = image->width;
			roi.height = image->height;
		}
	}

	// Output to RGB48 format?
	if (num_channels == 3)
	{
		PIXEL *R_row, *G_row, *B_row;
		int R_pitch, G_pitch, B_pitch;
		int R_prescale, G_prescale, B_prescale;
		unsigned short *RGB_row;
		int row, column;

		G_row = plane[0]; G_pitch = pitch[0]; G_prescale = descale + PRESCALE_LUMA;
		R_row = plane[1]; R_pitch = pitch[1]; R_prescale = descale + PRESCALE_LUMA;
		B_row = plane[2]; B_pitch = pitch[2]; B_prescale = descale + PRESCALE_LUMA;

		RGB_row = (unsigned short *)&output_buffer[0];

		for (row = 0; row < output_height; row++)
		{
			//int column_step = 16;
			//int post_column = roi.width - (roi.width % column_step);
			//__m64 *R_ptr = (__m64 *)R_row;
			//__m64 *G_ptr = (__m64 *)G_row;
			//__m64 *B_ptr = (__m64 *)B_row;
			//uint8_t *RGB_ptr = (uint8_t *)RGB_row;
			//int *RGB_int_ptr = (int *)RGB_ptr;
			//__m64 *output_ptr = (__m64 *)RGB_ptr;

			column = 0;
			// Process the rest of the row with 7-bit fixed point arithmetic
			for(; column < roi.width; column ++) {
				int R, G, B;
				unsigned short *RGB_ptr = &RGB_row[column*4];

				// Convert the first set of YCbCr values
				R = R_row[column]<<R_prescale;
				G = G_row[column]<<G_prescale;
				B = B_row[column]<<B_prescale;

				switch(format)
				{
				case DECODED_FORMAT_B64A:
					RGB_ptr[0] = 0xffff;
					RGB_ptr[1] = B;
					RGB_ptr[2] = G;
					RGB_ptr[3] = R;
					break;

				case DECODED_FORMAT_R210: //byteswap(R10G10B10A2)
					R >>= 6; // 10-bit
					G >>= 6; // 10-bit
					B >>= 6; // 10-bit
					{
						int rgb;
						unsigned int *RGB = (unsigned int *)RGB_ptr;

						R <<= 20;
						G <<= 10;
						//B <<= 0;
						rgb = R;
						rgb |= G;
						rgb |= B;

						*RGB = _bswap(rgb);
					}
					break;

				case DECODED_FORMAT_DPX0: //byteswap(R10G10B10A2)
					R >>= 6; // 10-bit
					G >>= 6; // 10-bit
					B >>= 6; // 10-bit
					{
						int rgb;
						unsigned int *RGB = (unsigned int *)RGB_ptr;

						R <<= 22;
						G <<= 12;
						B <<= 2;
						rgb = R;
						rgb |= G;
						rgb |= B;

						*RGB = _bswap(rgb);
					}
					break;
				case DECODED_FORMAT_RG30: //rg30 A2B10G10R10
				case DECODED_FORMAT_AB10:
					R >>= 6; // 10-bit
					G >>= 6; // 10-bit
					B >>= 6; // 10-bit
					{
						int rgb;
						unsigned int *RGB = (unsigned int *)RGB_ptr;

						B <<= 20;
						G <<= 10;
						rgb = R;
						rgb |= G;
						rgb |= B;

						*RGB = rgb;
					}
					break;
				case DECODED_FORMAT_AR10: //A2R10G10B10
					R >>= 6; // 10-bit
					G >>= 6; // 10-bit
					B >>= 6; // 10-bit
					{
						int rgb;
						unsigned int *RGB = (unsigned int *)RGB_ptr;

						R <<= 20;
						G <<= 10;
						rgb = R;
						rgb |= G;
						rgb |= B;

						*RGB = rgb;
					}
					break;
				case DECODED_FORMAT_RG64:
					RGB_ptr[0] = R;
					RGB_ptr[1] = G;
					RGB_ptr[2] = B;
					RGB_ptr[3] = 0xffff;
					break;
				}
			}
			// Fill the rest of the output row with black
			for (; column < output_width; column++)
			{
				uint8_t *RGB_ptr = (uint8_t *)&RGB_row[column*4];

				RGB_ptr[0] = 0;
				RGB_ptr[1] = 0;
				RGB_ptr[2] = 0;
				RGB_ptr[3] = 0;
			}

			// Advance the YUV pointers
			R_row += R_pitch;
			G_row += G_pitch;
			B_row += B_pitch;

			// Advance the RGB pointers
			RGB_row += output_pitch>>1;
		}
	}
	else	// Output format is RGB32 so set the alpha channel to the default
	{
		PIXEL *R_row, *G_row, *B_row, *A_row;
		int R_pitch, G_pitch, B_pitch, A_pitch;
		int R_prescale, G_prescale, B_prescale, A_prescale;
		unsigned short *RGBA_row;
		int row, column;

		G_row = plane[0]; G_pitch = pitch[0]; G_prescale = descale + PRESCALE_LUMA;
		R_row = plane[1]; R_pitch = pitch[1]; R_prescale = descale + PRESCALE_LUMA;
		B_row = plane[2]; B_pitch = pitch[2]; B_prescale = descale + PRESCALE_LUMA;
		A_row = plane[3]; A_pitch = pitch[3]; A_prescale = descale + PRESCALE_LUMA;

		RGBA_row = (uint16_t *)&output_buffer[0];

		for (row = 0; row < output_height; row++)
		{
			//int column_step = 16;
			//int post_column = roi.width - (roi.width % column_step);
			/*
			__m64 *R_ptr = (__m64 *)R_row;
			__m64 *G_ptr = (__m64 *)G_row;
			__m64 *B_ptr = (__m64 *)B_row;
			__m64 *A_ptr = (__m64 *)A_row;
			__m64 *RGBA_ptr = (__m64 *)RGBA_row;*/

			column = 0;
			// Process the rest of the row with 7-bit fixed point arithmetic
			for(; column < roi.width; column ++)
			{
				int R, G, B, A;
				unsigned short *RGB_ptr = &RGBA_row[column*4];

				// Convert the first set of YCbCr values
				R = R_row[column];
				G = G_row[column];
				B = B_row[column];
				A = A_row[column];

				{
					int A = A_row[column];
					A <<= 1;

					// Remove the alpha encoding curve.
					//A -= 16<<8;
					//A <<= 8;
					//A += 111;
					//A /= 223;
					//12-bit SSE calibrated code
					//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
					//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
					//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));

					A >>= 4; //12-bit
					A -= alphacompandDCoffset;
					A <<= 3; //15-bit
					A *= alphacompandGain;
					A >>= 16; //12-bit
					A <<= 4; //16-bit

					if(A < 0) A=0; if(A > 0xffff) A=0xffff;
				}

				switch(format)
				{
				case DECODED_FORMAT_B64A:
					RGB_ptr[0] = A;
					RGB_ptr[1] = B;
					RGB_ptr[2] = G;
					RGB_ptr[3] = R;
					break;
				case DECODED_FORMAT_R210: //byteswap(R10G10B10A2)
					R >>= 6; // 10-bit
					G >>= 6; // 10-bit
					B >>= 6; // 10-bit
					{
						int rgb;
						unsigned int *RGB = (unsigned int *)RGB_ptr;

						R <<= 20;
						G <<= 10;
						//B <<= 0;
						rgb = R;
						rgb |= G;
						rgb |= B;

						*RGB = _bswap(rgb);
					}
					break;
				case DECODED_FORMAT_DPX0: //byteswap(R10G10B10A2)
					R >>= 6; // 10-bit
					G >>= 6; // 10-bit
					B >>= 6; // 10-bit
					{
						int rgb;
						unsigned int *RGB = (unsigned int *)RGB_ptr;

						R <<= 22;
						G <<= 12;
						B <<= 2;
						rgb = R;
						rgb |= G;
						rgb |= B;

						*RGB = _bswap(rgb);
					}
					break;
				case DECODED_FORMAT_RG30: //rg30 A2B10G10R10
				case DECODED_FORMAT_AB10:
					R >>= 6; // 10-bit
					G >>= 6; // 10-bit
					B >>= 6; // 10-bit
					{
						int rgb;
						unsigned int *RGB = (unsigned int *)RGB_ptr;

						B <<= 20;
						G <<= 10;
						rgb = R;
						rgb |= G;
						rgb |= B;

						*RGB = rgb;
					}
					break;
				case DECODED_FORMAT_AR10: //A2R10G10B10
					R >>= 6; // 10-bit
					G >>= 6; // 10-bit
					B >>= 6; // 10-bit
					{
						int rgb;
						unsigned int *RGB = (unsigned int *)RGB_ptr;

						R <<= 20;
						G <<= 10;
						rgb = R;
						rgb |= G;
						rgb |= B;

						*RGB = rgb;
					}
					break;
				case DECODED_FORMAT_RG64: //RGBA64
					RGB_ptr[0] = R;
					RGB_ptr[1] = G;
					RGB_ptr[2] = B;
					RGB_ptr[3] = A;
					break;
				}
			}

			// Advance the YUV pointers
			R_row += R_pitch;
			G_row += G_pitch;
			B_row += B_pitch;
			A_row += A_pitch;

			// Advance the RGB pointers
//			R_row += output_pitch;
//			G_row += output_pitch;
//			B_row += output_pitch;
			RGBA_row += output_pitch>>1;
		}
	}
}


/* ---- ConvertLowpass16sToYUV_sse2 ---- */
void ConvertLowpass16sToYUV_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch,
							int format, bool inverted)
{
	IMAGE *y_image = images[0];
	IMAGE *u_image = images[1];
	IMAGE *v_image = images[2];
	int width = y_image->width;

	PIXEL *y_row_ptr = y_image->band[0];
	PIXEL *u_row_ptr = u_image->band[0];
	PIXEL *v_row_ptr = v_image->band[0];
	int y_pitch = y_image->pitch/sizeof(PIXEL);
	int u_pitch = u_image->pitch/sizeof(PIXEL);
	int v_pitch = v_image->pitch/sizeof(PIXEL);
	//int y_prescale = PRESCALE_LUMA;
	//int u_prescale = PRESCALE_CHROMA;
	//int v_prescale = PRESCALE_CHROMA;

	//size_t output_size = height * output_pitch;
	//size_t output_width = output_pitch / 2;
	uint8_t *outrow = output_buffer;
	uint8_t *outptr;
	int row, column;

	// Definitions for optimization
#if MMXSUPPORTED //TODO DANREMOVE
	const int column_step = 2 * sizeof(__m64);
	__m64 *yuvptr;

	// Column at which post processing must begin
	int post_column = width - (width % column_step);
#endif

	// The output pitch should be a positive number before inversion
	assert(output_pitch > 0);

	// Should the image be inverted?
	if (inverted) {
		outrow += (output_height - 1) * output_pitch;		// Start at the bottom row
		output_pitch = (- output_pitch);			// Negate the pitch to go up
	}

	if ((format&0xffff) == COLOR_FORMAT_YUYV)
	{
		for (row = 0; row < output_height; row++)
		{
			column = 0;
			outptr = (uint8_t *)outrow;

#if MMXSUPPORTED //TODO DANREMOVE
			yuvptr = (__m64 *)outrow;

			for (; column < post_column; column += column_step)
			{
				__m64 first_pi16;	// First four signed shorts of color components
				__m64 second_pi16;	// Second four signed shorts of color components

				__m64 yyyy;		// Eight unsigned bytes of color components
				__m64 uuuu;
				__m64 vvvv;
				__m64 uvuv;
				__m64 yuyv;		// Interleaved bytes of luma and chroma

				__m64 mask;		// Mask for zero chroma values

				// Adjust the column for YUV 4:2:2 frame format
				int chroma_column = column/2;

				// Load eight signed shorts of luma
				first_pi16  = *((__m64 *)&y_row_ptr[column]);
				second_pi16 = *((__m64 *)&y_row_ptr[column+4]);

				// Convert to eight unsigned bytes of luma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_LUMA);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_LUMA);
				yyyy = _mm_packs_pu16(first_pi16, second_pi16);

#if (0 && STRICT_SATURATE)
				// Perform strict saturation on luma if required
				yyyy = _mm_subs_pu8(yyyy, _mm_set1_pi8(16));
				yyyy = _mm_adds_pu8(yyyy, _mm_set1_pi8(36));	// 36 = 16 + 20 = 16 + (255-235)
				yyyy = _mm_subs_pu8(yyyy, _mm_set1_pi8(20));
#endif
				// Load eight signed shorts of chroma
				first_pi16  = *((__m64 *)&u_row_ptr[chroma_column]);
				second_pi16 = *((__m64 *)&u_row_ptr[chroma_column+4]);

				// Convert to eight unsigned bytes of chroma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_CHROMA);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_CHROMA);
				uuuu = _mm_packs_pu16(first_pi16, second_pi16);

#if (0 && STRICT_SATURATE)
				// Perform strict saturation on chroma if required
				uuuu = _mm_subs_pu8(uuuu, _mm_set1_pi8(16));
				uuuu = _mm_adds_pu8(uuuu, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
				uuuu = _mm_subs_pu8(uuuu, _mm_set1_pi8(15));
#endif
				// Load eight signed shorts of luma
				first_pi16  = *((__m64 *)&v_row_ptr[chroma_column]);
				second_pi16 = *((__m64 *)&v_row_ptr[chroma_column+4]);

				// Convert to eight unsigned bytes of chroma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_CHROMA);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_CHROMA);
				vvvv = _mm_packs_pu16(first_pi16, second_pi16);

#if (0 && STRICT_SATURATE)
				// Perform strict saturation on chroma if required
				vvvv = _mm_subs_pu8(vvvv, _mm_set1_pi8(16));
				vvvv = _mm_adds_pu8(vvvv, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
				vvvv = _mm_subs_pu8(vvvv, _mm_set1_pi8(15));
#endif
				// Pack eight bytes of luma with alternating bytes of chroma

				uvuv = _mm_unpacklo_pi8(vvvv, uuuu);	// Interleave first four chroma
				yuyv = _mm_unpacklo_pi8(yyyy, uvuv);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the first four yuyv pairs

				yuyv = _mm_unpackhi_pi8(yyyy, uvuv);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the second four yuyv pairs

				// Interleave eight more luma values with the remaining chroma

				// Load the next eight signed shorts of luma
				first_pi16  = *((__m64 *)&y_row_ptr[column+8]);
				second_pi16 = *((__m64 *)&y_row_ptr[column+12]);

				// Convert to eight unsigned bytes of luma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_LUMA);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_LUMA);
				yyyy = _mm_packs_pu16(first_pi16, second_pi16);

#if (0 && STRICT_SATURATE)
				// Perform strict saturation on luma if required
				yyyy = _mm_subs_pu8(yyyy, _mm_set1_pi8(16));
				yyyy = _mm_adds_pu8(yyyy, _mm_set1_pi8(36));	// 36 = 16 + 20 = 16 + (255-235)
				yyyy = _mm_subs_pu8(yyyy, _mm_set1_pi8(20));
#endif
				uvuv = _mm_unpackhi_pi8(vvvv, uuuu);	// Interleave second four chroma
				yuyv = _mm_unpacklo_pi8(yyyy, uvuv);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the third four yuyv pairs

				yuyv = _mm_unpackhi_pi8(yyyy, uvuv);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the fourth four yuyv pairs

				// Done interleaving eight bytes of each chroma channel with sixteen luma
			}

			//_mm_empty();

			// Should have exited the loop at the post processing column
			assert(column == post_column);

			// Get the byte pointer to the rest of the row
			outptr = (uint8_t *)yuvptr;
#endif

			// Process the rest of the row
			for (; column < width; column++)
			{
				PIXEL value;

				// Copy the luminance byte to the output
				value = y_row_ptr[column] >> PRESCALE_LUMA;
				*(outptr++) = SATURATE_8U(value);

				// Copy the chroma to the output
				value = v_row_ptr[column/2] >> PRESCALE_CHROMA;
				*(outptr++) = SATURATE_8U(value);

				// Copy the luminance to the output
				value = y_row_ptr[++column] >> PRESCALE_LUMA;
				*(outptr++) = SATURATE_8U(value);

				// Copy the chroma to the output
				value = u_row_ptr[column/2] >> PRESCALE_CHROMA;
				*(outptr++) = SATURATE_8U(value);
			}

			// Should have exited the loop just after the last column
			assert(column == width);

#if 1
			// Check that the output width is valid
			assert(output_width >= width);

			// Fill the rest of the output row
			for (; column < output_width; column++)
			{
				// Set the luminance byte to black
				*(outptr++) = COLOR_LUMA_BLACK;

				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO;

				// Set the luminance to the black
				*(outptr++) = COLOR_LUMA_BLACK;

				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO;
			}
#endif
			// Advance to the next rows in the input and output images
			y_row_ptr += y_pitch;
			u_row_ptr += u_pitch;
			v_row_ptr += v_pitch;
			outrow += output_pitch;
		}

#if MMXSUPPORTED //TODO DANREMOVE
		//_mm_empty();		// Clear the mmx register state
#endif
	}
	else if ((format&0xffff) == COLOR_FORMAT_UYVY)
	{
		for (row = 0; row < output_height; row++)
		{
			column = 0;
			outptr = (uint8_t *)outrow;

#if MMXSUPPORTED //TODO DANREMOVE
			yuvptr = (__m64 *)outrow;
			for (; column < post_column; column += column_step)
			{
				__m64 first_pi16;	// First four signed shorts of color components
				__m64 second_pi16;	// Second four signed shorts of color components

				__m64 yyyy;		// Eight unsigned bytes of color components
				__m64 uuuu;
				__m64 vvvv;
				__m64 uvuv;
				__m64 yuyv;		// Interleaved bytes of luma and chroma

				__m64 mask;		// Mask for zero chroma values

				// Adjust the column for YUV 4:2:2 frame format
				int chroma_column = column/2;

				// Load eight signed shorts of luma
				first_pi16  = *((__m64 *)&y_row_ptr[column]);
				second_pi16 = *((__m64 *)&y_row_ptr[column+4]);

				// Convert to eight unsigned bytes of luma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_LUMA);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_LUMA);
				yyyy = _mm_packs_pu16(first_pi16, second_pi16);

				// Load eight signed shorts of chroma
				first_pi16  = *((__m64 *)&u_row_ptr[chroma_column]);
				second_pi16 = *((__m64 *)&u_row_ptr[chroma_column+4]);

				// Convert to eight unsigned bytes of chroma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_CHROMA);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_CHROMA);
				uuuu = _mm_packs_pu16(first_pi16, second_pi16);

				// Load eight signed shorts of luma
				first_pi16  = *((__m64 *)&v_row_ptr[chroma_column]);
				second_pi16 = *((__m64 *)&v_row_ptr[chroma_column+4]);

				// Convert to eight unsigned bytes of chroma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_CHROMA);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_CHROMA);
				vvvv = _mm_packs_pu16(first_pi16, second_pi16);

				// Pack eight bytes of luma with alternating bytes of chroma

				uvuv = _mm_unpacklo_pi8(vvvv, uuuu);	// Interleave first four chroma
				yuyv = _mm_unpacklo_pi8(uvuv, yyyy);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the first four yuyv pairs

				yuyv = _mm_unpackhi_pi8(uvuv, yyyy);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the second four yuyv pairs

				// Interleave eight more luma values with the remaining chroma

				// Load the next eight signed shorts of luma
				first_pi16  = *((__m64 *)&y_row_ptr[column+8]);
				second_pi16 = *((__m64 *)&y_row_ptr[column+12]);

				// Convert to eight unsigned bytes of luma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_LUMA);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_LUMA);
				yyyy = _mm_packs_pu16(first_pi16, second_pi16);

				uvuv = _mm_unpackhi_pi8(vvvv, uuuu);	// Interleave second four chroma
				yuyv = _mm_unpacklo_pi8(uvuv, yyyy);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the third four yuyv pairs

				yuyv = _mm_unpackhi_pi8(uvuv, yyyy);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the fourth four yuyv pairs

				// Done interleaving eight bytes of each chroma channel with sixteen luma
			}

			//_mm_empty();

			// Should have exited the loop at the post processing column
			assert(column == post_column);

			// Get the byte pointer to the rest of the row
			outptr = (uint8_t *)yuvptr;
#endif

			// Process the rest of the row
			for (; column < width; column++)
			{
				PIXEL value;

				// Copy the chroma to the output
				value = v_row_ptr[column/2] >> PRESCALE_CHROMA;
				*(outptr++) = SATURATE_8U(value);

				// Copy the luminance byte to the output
				value = y_row_ptr[column] >> PRESCALE_LUMA;
				*(outptr++) = SATURATE_8U(value);

				// Copy the chroma to the output
				value = u_row_ptr[column/2] >> PRESCALE_CHROMA;
				*(outptr++) = SATURATE_8U(value);

				// Copy the luminance to the output
				value = y_row_ptr[++column] >> PRESCALE_LUMA;
				*(outptr++) = SATURATE_8U(value);
			}

			// Should have exited the loop just after the last column
			assert(column == width);

			// Check that the output width is valid
			assert(output_width >= width);

			// Fill the rest of the output row
			for (; column < output_width; column++)
			{
				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO;

				// Set the luminance byte to black
				*(outptr++) = COLOR_LUMA_BLACK;

				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO;

				// Set the luminance to the black
				*(outptr++) = COLOR_LUMA_BLACK;
			}

			// Advance to the next rows in the input and output images
			y_row_ptr += y_pitch;
			u_row_ptr += u_pitch;
			v_row_ptr += v_pitch;
			outrow += output_pitch;
		}

#if MMXSUPPORTED //TODO DANREMOVE
		//_mm_empty();	// Clear the mmx register state
#endif
	}
	else assert(0);		// Only support YUYV and UYVY formats
}


/* ---- ConvertLowpass16sToYUV64_sse2 ---- */
void ConvertLowpass16sToYUV64_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch,
							  int format, bool inverted, int precision)
{
	IMAGE *y_image = images[0];
	IMAGE *u_image = images[1];
	IMAGE *v_image = images[2];
	int width = y_image->width;
	int height = output_height;

	PIXEL *y_row_ptr = y_image->band[0];
	PIXEL *u_row_ptr = u_image->band[0];
	PIXEL *v_row_ptr = v_image->band[0];
	int y_pitch = y_image->pitch/sizeof(PIXEL);
	int u_pitch = u_image->pitch/sizeof(PIXEL);
	int v_pitch = v_image->pitch/sizeof(PIXEL);
	//int y_prescale = PRESCALE_LUMA;
	//int u_prescale = PRESCALE_CHROMA;
	//int v_prescale = PRESCALE_CHROMA;

	//size_t output_size = height * output_pitch;
	//size_t output_width = output_pitch / 2;
	PIXEL *outrow = (PIXEL *)output_buffer;
	PIXEL *outptr;
	int row, column;

	// The output pitch should be a positive number before inversion
	assert(output_pitch > 0);

	// Should the image be inverted?
	if (inverted) {
		outrow += (height - 1) * output_pitch;		// Start at the bottom row
		output_pitch = (- output_pitch);			// Negate the pitch to go up
	}

	if (format == COLOR_FORMAT_YU64)
	{
		for (row = 0; row < height; row++)
		{
			column = 0;
			outptr = outrow;


			if(precision == 13) // weird mode
			{
				//int maxval = 32767;

				// Process the rest of the row
				for (; column < width; column++)
				{
					PIXEL value;

					// Copy the luminance byte to the output
					value = y_row_ptr[column];
				//	if(value < 0) value = 0;
				//	if(value > maxval) value = maxval;
				//	value <<= 16-precision;
					*(outptr++) = value<<1; //SATURATE_Y(value);	//SATURATE_8U(value);

					// Copy the chroma to the output
					value = u_row_ptr[column/2];
				//	if(value < 0) value = 0;
				//	if(value > maxval) value = maxval;
				//	value <<= 16-precision;
					*(outptr++) = value<<1; //SATURATE_Cr(value);	//SATURATE_8U(value);

					// Copy the luminance to the output
					value = y_row_ptr[++column];
				//	if(value < 0) value = 0;
				//	if(value > maxval) value = maxval;
				//	value <<= 16-precision;
					*(outptr++) = value<<1; //SATURATE_Y(value);	//SATURATE_8U(value);

					// Copy the chroma to the output
					value = v_row_ptr[column/2];
				//	if(value < 0) value = 0;
				//	if(value > maxval) value = maxval;
				//	value <<= 16-precision;
					*(outptr++) = value<<1; //SATURATE_Cb(value);	//SATURATE_8U(value);
				}
			}
			else if(precision == CODEC_PRECISION_12BIT)
			{
				// Process the rest of the row
				for (; column < width; column++)
				{
					PIXEL value;

					// Copy the luminance byte to the output
					value = y_row_ptr[column];
					if(value < 0) value = 0;
					if(value > 16383) value = 16383;
					value <<= 2;
					*(outptr++) = value; //SATURATE_Y(value);	//SATURATE_8U(value);

					// Copy the chroma to the output
					value = u_row_ptr[column/2];
					if(value < 0) value = 0;
					if(value > 16383) value = 16383;
					value <<= 2;
					*(outptr++) = value; //SATURATE_Cr(value);	//SATURATE_8U(value);

					// Copy the luminance to the output
					value = y_row_ptr[++column];
					if(value < 0) value = 0;
					if(value > 16383) value = 16383;
					value <<= 2;
					*(outptr++) = value; //SATURATE_Y(value);	//SATURATE_8U(value);

					// Copy the chroma to the output
					value = v_row_ptr[column/2];
					if(value < 0) value = 0;
					if(value > 16383) value = 16383;
					value <<= 2;
					*(outptr++) = value; //SATURATE_Cb(value);	//SATURATE_8U(value);
				}
			}
			else if(precision == CODEC_PRECISION_10BIT)
			{
				// Process the rest of the row
				for (; column < width; column++)
				{
					PIXEL value;

					// Copy the luminance byte to the output
					value = y_row_ptr[column];
					if(value < 0) value = 0;
					if(value > 4095) value = 4095;
					value <<= 4;
					*(outptr++) = value; //SATURATE_Y(value);	//SATURATE_8U(value);

					// Copy the chroma to the output
					value = u_row_ptr[column/2];
					if(value < 0) value = 0;
					if(value > 4095) value = 4095;
					value <<= 4;
					*(outptr++) = value; //SATURATE_Cr(value);	//SATURATE_8U(value);

					// Copy the luminance to the output
					value = y_row_ptr[++column];
					if(value < 0) value = 0;
					if(value > 4095) value = 4095;
					value <<= 4;
					*(outptr++) = value; //SATURATE_Y(value);	//SATURATE_8U(value);

					// Copy the chroma to the output
					value = v_row_ptr[column/2];
					if(value < 0) value = 0;
					if(value > 4095) value = 4095;
					value <<= 4;
					*(outptr++) = value; //SATURATE_Cb(value);	//SATURATE_8U(value);
				}
			}
			else
			{
				// Process the rest of the row
				for (; column < width; column++)
				{
					PIXEL value;

					// Copy the luminance byte to the output
					value = y_row_ptr[column];
					if(value < 0) value = 0;
					if(value > 1023) value = 1023;
					value <<= 6;
					*(outptr++) = value; //SATURATE_Y(value);	//SATURATE_8U(value);

					// Copy the chroma to the output
					value = u_row_ptr[column/2];
					if(value < 0) value = 0;
					if(value > 1023) value = 1023;
					value <<= 6;
					*(outptr++) = value; //SATURATE_Cr(value);	//SATURATE_8U(value);

					// Copy the luminance to the output
					value = y_row_ptr[++column];
					if(value < 0) value = 0;
					if(value > 1023) value = 1023;
					value <<= 6;
					*(outptr++) = value; //SATURATE_Y(value);	//SATURATE_8U(value);

					// Copy the chroma to the output
					value = v_row_ptr[column/2];
					if(value < 0) value = 0;
					if(value > 1023) value = 1023;
					value <<= 6;
					*(outptr++) = value; //SATURATE_Cb(value);	//SATURATE_8U(value);
				}
			}


			// Should have exited the loop just after the last column
			assert(column == width);
#if 1
			// Check that the output width is valid
			assert(output_width >= width);

			// Fill the rest of the output row
			for (; column < output_width; column++)
			{
				// Set the luminance byte to black
				*(outptr++) = COLOR_LUMA_BLACK;

				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO<<8;

				// Set the luminance to the black
				*(outptr++) = COLOR_LUMA_BLACK;

				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO<<8;
			}
#endif
			// Advance to the next rows in the input and output images
			y_row_ptr += y_pitch;
			u_row_ptr += u_pitch;
			v_row_ptr += v_pitch;
			outrow += output_pitch/2;
		}

#if MMXSUPPORTED //TODO DANREMOVE
		//_mm_empty();		// Clear the mmx register state
#endif
	}
	else assert(0);		// Only support YUYV and UYVY formats
}


/* ---- ConvertLowpass16sToYR16_sse2 ---- */
void ConvertLowpass16sToYR16_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch,
							 int format, bool inverted, int precision)
{
	IMAGE *y_image = images[0];
	IMAGE *u_image = images[1];
	IMAGE *v_image = images[2];

	int width = y_image->width;
	int height = output_height;

	PIXEL *y_input_ptr = y_image->band[0];
	PIXEL *u_input_ptr = u_image->band[0];
	PIXEL *v_input_ptr = v_image->band[0];
	int y_pitch = y_image->pitch/sizeof(PIXEL);
	int u_pitch = u_image->pitch/sizeof(PIXEL);
	int v_pitch = v_image->pitch/sizeof(PIXEL);
	//int y_prescale = PRESCALE_LUMA;
	//int u_prescale = PRESCALE_CHROMA;
	//int v_prescale = PRESCALE_CHROMA;

	//size_t output_size = height * output_pitch;
	//size_t output_width = output_pitch / 2;
	//PIXEL *outrow = (PIXEL *)output_buffer;
	//PIXEL *outptr;

	// Each output row starts with a row of luma
	uint8_t *output_row_ptr = output_buffer;

	int row;

	// Process eight columns of luma per iteration of the fast loop
	//const int column_step = 8;

	// Column at which post processing must begin
	//int post_column = width - (width % column_step);

	// The output pitch should be a positive number before inversion
	assert(output_pitch > 0);

	// Should the image be inverted?
	if (inverted) {
		output_row_ptr += (height - 1) * output_pitch;	// Start at the bottom row
		output_pitch = NEG(output_pitch);				// Negate the pitch to go up
	}

	if (format == COLOR_FORMAT_YR16)
	{
		for (row = 0; row < height; row++)
		{
			PIXEL *y_output_ptr = (PIXEL *)output_row_ptr;
			PIXEL *u_output_ptr = y_output_ptr + output_width;
			PIXEL *v_output_ptr = u_output_ptr + output_width/2;

			int column = 0;
#if MMXSUPPORTED //TODO DANREMOVE

			for (; column < post_column; column += column_step)
			{
				__m64 y1_pi16;	// Two groups of four luma
				__m64 y2_pi16;
				__m64 u1_pi16;	// Two groups of four chroma
				__m64 v1_pi16;

				// Adjust the column for 4:2:2 chroma sampling
				int chroma_column = column/2;

				const int scale_shift = ((precision == CODEC_PRECISION_10BIT) ? 4 : 6);

				// Load eight luma values
				y1_pi16 = *((__m64 *)&y_input_ptr[column]);
				y2_pi16 = *((__m64 *)&y_input_ptr[column+4]);

				// Scale the luma values
				y1_pi16 = _mm_slli_pi16(y1_pi16, scale_shift);
				y2_pi16 = _mm_slli_pi16(y2_pi16, scale_shift);

#if (0 && STRICT_SATURATE)
				// Perform strict saturation on luma if required
				y1_pi16 = _mm_subs_pu16(y1_pi16, _mm_set1_pi16(16));
				y1_pi16 = _mm_adds_pu16(y1_pi16, _mm_set1_pi16(36));	// 36 = 16 + 20 = 16 + (255-235)
				y1_pi16 = _mm_subs_pu16(y1_pi16, _mm_set1_pi8(20));

				y2_pi16 = _mm_subs_pu16(y2_pi16, _mm_set1_pi16(16));
				y2_pi16 = _mm_adds_pu16(y2_pi16, _mm_set1_pi16(36));	// 36 = 16 + 20 = 16 + (255-235)
				y2_pi16 = _mm_subs_pu16(y2_pi16, _mm_set1_pi8(20));
#endif
				// Load four u chroma values
				u1_pi16  = *((__m64 *)&u_input_ptr[chroma_column]);

				// Scale the u chroma values
				u1_pi16  = _mm_slli_pi16(u1_pi16,  scale_shift);

#if (0 && STRICT_SATURATE)
				// Perform strict saturation on chroma if required
				u1_pi16 = _mm_subs_pu8(u1_pi16, _mm_set1_pi8(16));
				u1_pi16 = _mm_adds_pu8(u1_pi16, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
				u1_pi16 = _mm_subs_pu8(u1_pi16, _mm_set1_pi8(15));
#endif
				// Load four v chroma values
				v1_pi16  = *((__m64 *)&v_input_ptr[chroma_column]);

				// Scale the v chroma values
				v1_pi16  = _mm_slli_pi16(v1_pi16,  scale_shift);
#if (0 && STRICT_SATURATE)
				// Perform strict saturation on chroma if required
				v1_pi16 = _mm_subs_pu8(v1_pi16, _mm_set1_pi8(16));
				v1_pi16 = _mm_adds_pu8(v1_pi16, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
				v1_pi16 = _mm_subs_pu8(v1_pi16, _mm_set1_pi8(15));
#endif
				// Store the scaled luma and chroma values
				*((__m64 *)&y_output_ptr[column  ]) = y1_pi16;
				*((__m64 *)&y_output_ptr[column+4]) = y2_pi16;
				*((__m64 *)&u_output_ptr[column/2]) = u1_pi16;
				*((__m64 *)&v_output_ptr[column/2]) = v1_pi16;
			}

			//_mm_empty();

			// Should have exited the loop at the post processing column
			assert(column == post_column);
#endif

			if (precision == CODEC_PRECISION_10BIT)
			{
				// Process the rest of the row
				for (; column < width; column += 2)
				{
					PIXEL value;

					// Copy the scaled luma to the output
					value = y_input_ptr[column];
					value = SATURATE_12U(value);
					value <<= 4;
					*(y_output_ptr++) = value;

					// Copy the scaled u chroma to the output
					value = u_input_ptr[column/2];
					value = SATURATE_12U(value);
					value <<= 4;
					*(u_output_ptr++) = value;

					// Copy the scaled luma to the output
					value = y_input_ptr[column+1];
					value = SATURATE_12U(value);
					value <<= 4;
					*(y_output_ptr++) = value;

					// Copy the scaled v chroma to the output
					value = v_input_ptr[column/2];
					value = SATURATE_12U(value);
					value <<= 4;
					*(v_output_ptr++) = value;
				}
			}
			else
			{
				assert(precision == CODEC_PRECISION_8BIT);

				// Process the rest of the row
				for (; column < width; column += 2)
				{
					PIXEL value;

					// Copy the scaled luma to the output
					value = y_input_ptr[column];
					value = SATURATE_10U(value);
					value <<= 6;
					*(y_output_ptr++) = value;

					// Copy the scaled u chroma to the output
					value = u_input_ptr[column/2];
					value = SATURATE_10U(value);
					value <<= 6;
					*(u_output_ptr++) = value;

					// Copy the scaled luma to the output
					value = y_input_ptr[column+1];
					value = SATURATE_10U(value);
					value <<= 6;
					*(y_output_ptr++) = value;

					// Copy the scaled v chroma to the output
					value = v_input_ptr[column/2];
					value = SATURATE_10U(value);
					value <<= 6;
					*(v_output_ptr++) = value;
				}
			}


			// Should have exited the loop just after the last column
			assert(column == width);

			// Check that the output width is valid
			assert(output_width >= width);

			// Fill the rest of the output row
			for (; column < output_width; column++)
			{
				const int luma_value = COLOR_LUMA_BLACK;
				const int chroma_value = (COLOR_CHROMA_ZERO << 8);

				// Set the luminance byte to black
				*(y_output_ptr++) = luma_value;

				// Zero the chroma byte
				*(u_output_ptr++) = chroma_value;

				// Set the luminance to the black
				*(y_output_ptr++) = luma_value;

				// Zero the chroma byte
				*(v_output_ptr++) = chroma_value;
			}

			// Advance to the next rows in the input and output images
			y_input_ptr += y_pitch;
			u_input_ptr += u_pitch;
			v_input_ptr += v_pitch;

			output_row_ptr += output_pitch;
		}

#if MMXSUPPORTED //TODO DANREMOVE
		//_mm_empty();	// Clear the mmx register state
#endif
	}
	else
	{
		assert(0);		// Only support YR16 format
	}
}


/* ---- ConvertLowpass16s10bitToYUV_sse2 ---- */
void ConvertLowpass16s10bitToYUV_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height,
								 int32_t output_pitch, int format, bool inverted, int lineskip)
{
	IMAGE *y_image = images[0];
	IMAGE *u_image = images[1];
	IMAGE *v_image = images[2];
	int width = y_image->width;
	int height = output_height;

	PIXEL *y_row_ptr = y_image->band[0];
	PIXEL *u_row_ptr = u_image->band[0];
	PIXEL *v_row_ptr = v_image->band[0];
	int y_pitch = y_image->pitch/sizeof(PIXEL);
	int u_pitch = u_image->pitch/sizeof(PIXEL);
	int v_pitch = v_image->pitch/sizeof(PIXEL);
	//int y_prescale = PRESCALE_LUMA;
	//int u_prescale = PRESCALE_CHROMA;
	//int v_prescale = PRESCALE_CHROMA;

	//size_t output_size = height * output_pitch;
	//size_t output_width = output_pitch / 2;
	uint8_t *outrow = output_buffer;
	uint8_t *outptr;
	int row, column;

	// Definitions for optimization
	//const int column_step = 2 * 8;
#if MMXSUPPORTED //TODO DANREMOVE
	__m64 *yuvptr;
#endif

	// Column at which post processing must begin
	//int post_column = width - (width % column_step);

	// The output pitch should be a positive number before inversion
	assert(output_pitch > 0);

	// Should the image be inverted?
	if (inverted) {
		outrow += (height - 1) * output_pitch;		// Start at the bottom row
		output_pitch = NEG(output_pitch);			// Negate the pitch to go up
	}

	if ((format&0xffff) == COLOR_FORMAT_YUYV)
	{
		for (row = 0; row < height; row+=lineskip)
		{
			column = 0;
			outptr = outrow;

#if MMXSUPPORTED //TODO DANREMOVE
			{
				__m64 ditherY_pi16;
				__m64 ditherC_pi16;
				yuvptr = (__m64 *)outrow;
				if (row & 1)
				{
					// Set the dithering values for an odd row
					ditherY_pi16 = _mm_set_pi16(14, 2, 14, 2);
				}
				else
				{
					// Set the dithering values for an even row
					ditherY_pi16 = _mm_set_pi16(6, 10, 6, 10);
				}

				ditherC_pi16 = _mm_slli_pi16(ditherY_pi16, 1);

				for (; column < post_column; column += column_step)
				{
					__m64 first_pi16;	// First four signed shorts of color components
					__m64 second_pi16;	// Second four signed shorts of color components

					__m64 yyyy;		// Eight unsigned bytes of color components
					__m64 uuuu;
					__m64 vvvv;
					__m64 uvuv;
					__m64 yuyv;		// Interleaved bytes of luma and chroma

					__m64 mask;		// Mask for zero chroma values

					// Adjust the column for YUV 4:2:2 frame format
					int chroma_column = column / 2;

					// Load eight signed shorts of luma
					first_pi16 = *((__m64 *)&y_row_ptr[column]);
					second_pi16 = *((__m64 *)&y_row_ptr[column + 4]);

					// Convert to eight unsigned bytes of luma
					first_pi16 = _mm_adds_pi16(first_pi16, ditherY_pi16);
					first_pi16 = _mm_srai_pi16(first_pi16, PRESCALE_LUMA10);
					second_pi16 = _mm_adds_pi16(second_pi16, ditherY_pi16);
					second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_LUMA10);
					yyyy = _mm_packs_pu16(first_pi16, second_pi16);

#if (0 && STRICT_SATURATE)
					// Perform strict saturation on luma if required
					yyyy = _mm_subs_pu8(yyyy, _mm_set1_pi8(16));
					yyyy = _mm_adds_pu8(yyyy, _mm_set1_pi8(36));	// 36 = 16 + 20 = 16 + (255-235)
					yyyy = _mm_subs_pu8(yyyy, _mm_set1_pi8(20));
#endif
					// Load eight signed shorts of chroma
					first_pi16 = *((__m64 *)&u_row_ptr[chroma_column]);
					second_pi16 = *((__m64 *)&u_row_ptr[chroma_column + 4]);

					// Convert to eight unsigned bytes of chroma
					first_pi16 = _mm_adds_pi16(first_pi16, ditherC_pi16);
					first_pi16 = _mm_srai_pi16(first_pi16, PRESCALE_CHROMA10);
					second_pi16 = _mm_adds_pi16(second_pi16, ditherC_pi16);
					second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_CHROMA10);
					uuuu = _mm_packs_pu16(first_pi16, second_pi16);

#if (0 && STRICT_SATURATE)
					// Perform strict saturation on chroma if required
					uuuu = _mm_subs_pu8(uuuu, _mm_set1_pi8(16));
					uuuu = _mm_adds_pu8(uuuu, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
					uuuu = _mm_subs_pu8(uuuu, _mm_set1_pi8(15));
#endif
					// Load eight signed shorts of chroma
					first_pi16 = *((__m64 *)&v_row_ptr[chroma_column]);
					second_pi16 = *((__m64 *)&v_row_ptr[chroma_column + 4]);

					// Convert to eight unsigned bytes of chroma
					first_pi16 = _mm_adds_pi16(first_pi16, ditherC_pi16);
					first_pi16 = _mm_srai_pi16(first_pi16, PRESCALE_CHROMA10);
					second_pi16 = _mm_adds_pi16(second_pi16, ditherC_pi16);
					second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_CHROMA10);
					vvvv = _mm_packs_pu16(first_pi16, second_pi16);

#if (0 && STRICT_SATURATE)
					// Perform strict saturation on chroma if required
					vvvv = _mm_subs_pu8(vvvv, _mm_set1_pi8(16));
					vvvv = _mm_adds_pu8(vvvv, _mm_set1_pi8(31));	// 31 = 16 + 15 = 16 + (255-240)
					vvvv = _mm_subs_pu8(vvvv, _mm_set1_pi8(15));
#endif
					// Pack eight bytes of luma with alternating bytes of chroma

					uvuv = _mm_unpacklo_pi8(vvvv, uuuu);	// Interleave first four chroma
					//uvuv = _mm_set1_pi8(128);

					yuyv = _mm_unpacklo_pi8(yyyy, uvuv);	// Interleave the luma and chroma
					_mm_stream_pi(yuvptr++, yuyv);			// Store the first four yuyv pairs

					yuyv = _mm_unpackhi_pi8(yyyy, uvuv);	// Interleave the luma and chroma
					_mm_stream_pi(yuvptr++, yuyv);			// Store the second four yuyv pairs

					// Interleave eight more luma values with the remaining chroma

					// Load the next eight signed shorts of luma
					first_pi16 = *((__m64 *)&y_row_ptr[column + 8]);
					second_pi16 = *((__m64 *)&y_row_ptr[column + 12]);

					// Convert to eight unsigned bytes of luma
					first_pi16 = _mm_adds_pi16(first_pi16, ditherY_pi16);
					first_pi16 = _mm_srai_pi16(first_pi16, PRESCALE_LUMA10);
					second_pi16 = _mm_adds_pi16(second_pi16, ditherY_pi16);
					second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_LUMA10);
					yyyy = _mm_packs_pu16(first_pi16, second_pi16);

#if (0 && STRICT_SATURATE)
					// Perform strict saturation on luma if required
					yyyy = _mm_subs_pu8(yyyy, _mm_set1_pi8(16));
					yyyy = _mm_adds_pu8(yyyy, _mm_set1_pi8(36));	// 36 = 16 + 20 = 16 + (255-235)
					yyyy = _mm_subs_pu8(yyyy, _mm_set1_pi8(20));
#endif
					uvuv = _mm_unpackhi_pi8(vvvv, uuuu);	// Interleave second four chroma
					//uvuv = _mm_set1_pi8(128);

					yuyv = _mm_unpacklo_pi8(yyyy, uvuv);	// Interleave the luma and chroma
					_mm_stream_pi(yuvptr++, yuyv);			// Store the third four yuyv pairs

					yuyv = _mm_unpackhi_pi8(yyyy, uvuv);	// Interleave the luma and chroma
					_mm_stream_pi(yuvptr++, yuyv);			// Store the fourth four yuyv pairs

					// Done interleaving eight bytes of each chroma channel with sixteen luma
				}

				//_mm_empty();

				// Should have exited the loop at the post processing column
				assert(column == post_column);
			}
			// Get the byte pointer to the rest of the row
			outptr = (uint8_t *)yuvptr;
#endif

			// Process the rest of the row
			for (; column < width; column++)
			{
				PIXEL value;

				// Copy the luminance byte to the output
				value = y_row_ptr[column] >> PRESCALE_LUMA10;
				*(outptr++) = SATURATE_8U(value);

				// Copy the chroma to the output
				value = v_row_ptr[column/2] >> PRESCALE_CHROMA10;
				*(outptr++) = SATURATE_8U(value);

				// Copy the luminance to the output
				value = y_row_ptr[++column] >> PRESCALE_LUMA10;
				*(outptr++) = SATURATE_8U(value);

				// Copy the chroma to the output
				value = u_row_ptr[column/2] >> PRESCALE_CHROMA10;
				*(outptr++) = SATURATE_8U(value);
			}

			// Should have exited the loop just after the last column
			assert(column == width);

			// Check that the output width is valid
			assert(output_width >= width);

			// Fill the rest of the output row
			for (; column < output_width; column++)
			{
				// Set the luminance byte to black
				*(outptr++) = COLOR_LUMA_BLACK;

				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO;

				// Set the luminance to the black
				*(outptr++) = COLOR_LUMA_BLACK;

				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO;
			}

			// Advance to the next rows in the input and output images
			y_row_ptr += y_pitch*lineskip;// 3D Work
			u_row_ptr += u_pitch*lineskip;
			v_row_ptr += v_pitch*lineskip;

			outrow += output_pitch;
		}

#if MMXSUPPORTED //TODO DANREMOVE
		//_mm_empty();		// Clear the mmx register state
#endif
	}
	else if ((format&0xffff) == COLOR_FORMAT_UYVY)
	{
		for (row = 0; row < height; row+=lineskip)
		{
			column = 0;
			outptr = outrow;

#if MMXSUPPORTED //TODO DANREMOVE
			yuvptr = (__m64 *)outrow;
			for (; column < post_column; column += column_step)
			{
				__m64 first_pi16;	// First four signed shorts of color components
				__m64 second_pi16;	// Second four signed shorts of color components

				__m64 yyyy;		// Eight unsigned bytes of color components
				__m64 uuuu;
				__m64 vvvv;
				__m64 uvuv;
				__m64 yuyv;		// Interleaved bytes of luma and chroma

				__m64 mask;		// Mask for zero chroma values

				// Adjust the column for YUV 4:2:2 frame format
				int chroma_column = column/2;

				// Load eight signed shorts of luma
				first_pi16  = *((__m64 *)&y_row_ptr[column]);
				second_pi16 = *((__m64 *)&y_row_ptr[column+4]);

				// Convert to eight unsigned bytes of luma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_LUMA10);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_LUMA10);
				yyyy = _mm_packs_pu16(first_pi16, second_pi16);

				// Load eight signed shorts of chroma
				first_pi16  = *((__m64 *)&u_row_ptr[chroma_column]);
				second_pi16 = *((__m64 *)&u_row_ptr[chroma_column+4]);

				// Convert to eight unsigned bytes of chroma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_CHROMA10);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_CHROMA10);
				uuuu = _mm_packs_pu16(first_pi16, second_pi16);

				// Load eight signed shorts of luma
				first_pi16  = *((__m64 *)&v_row_ptr[chroma_column]);
				second_pi16 = *((__m64 *)&v_row_ptr[chroma_column+4]);

				// Convert to eight unsigned bytes of chroma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_CHROMA10);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_CHROMA10);
				vvvv = _mm_packs_pu16(first_pi16, second_pi16);

				// Pack eight bytes of luma with alternating bytes of chroma

				uvuv = _mm_unpacklo_pi8(vvvv, uuuu);	// Interleave first four chroma
				yuyv = _mm_unpacklo_pi8(uvuv, yyyy);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the first four yuyv pairs

				yuyv = _mm_unpackhi_pi8(uvuv, yyyy);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the second four yuyv pairs

				// Interleave eight more luma values with the remaining chroma

				// Load the next eight signed shorts of luma
				first_pi16  = *((__m64 *)&y_row_ptr[column+8]);
				second_pi16 = *((__m64 *)&y_row_ptr[column+12]);

				// Convert to eight unsigned bytes of luma
				first_pi16  = _mm_srai_pi16(first_pi16,  PRESCALE_LUMA10);
				second_pi16 = _mm_srai_pi16(second_pi16, PRESCALE_LUMA10);
				yyyy = _mm_packs_pu16(first_pi16, second_pi16);

				uvuv = _mm_unpackhi_pi8(vvvv, uuuu);	// Interleave second four chroma
				yuyv = _mm_unpacklo_pi8(uvuv, yyyy);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the third four yuyv pairs

				yuyv = _mm_unpackhi_pi8(uvuv, yyyy);	// Interleave the luma and chroma
				_mm_stream_pi(yuvptr++, yuyv);			// Store the fourth four yuyv pairs

				// Done interleaving eight bytes of each chroma channel with sixteen luma
			}

			//_mm_empty();

			// Should have exited the loop at the post processing column
			assert(column == post_column);

			// Get the byte pointer to the rest of the row
			outptr = (uint8_t *)yuvptr;
#endif

			// Process the rest of the row
			for (; column < width; column++)
			{
				PIXEL value;

				// Copy the chroma to the output
				value = v_row_ptr[column/2] >> PRESCALE_CHROMA10;
				*(outptr++) = SATURATE_8U(value);

				// Copy the luminance byte to the output
				value = y_row_ptr[column] >> PRESCALE_LUMA10;
				*(outptr++) = SATURATE_8U(value);

				// Copy the chroma to the output
				value = u_row_ptr[column/2] >> PRESCALE_CHROMA10;
				*(outptr++) = SATURATE_8U(value);

				// Copy the luminance to the output
				value = y_row_ptr[++column] >> PRESCALE_LUMA10;
				*(outptr++) = SATURATE_8U(value);
			}

			// Should have exited the loop just after the last column
			assert(column == width);

			// Check that the output width is valid
			assert(output_width >= width);

			// Fill the rest of the output row
			for (; column < output_width; column++)
			{
				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO;

				// Set the luminance byte to black
				*(outptr++) = COLOR_LUMA_BLACK;

				// Zero the chroma byte
				*(outptr++) = COLOR_CHROMA_ZERO;

				// Set the luminance to the black
				*(outptr++) = COLOR_LUMA_BLACK;
			}

			// Advance to the next rows in the input and output images
			y_row_ptr += y_pitch*lineskip;// 3D Work
			u_row_ptr += u_pitch*lineskip;
			v_row_ptr += v_pitch*lineskip;
			outrow += output_pitch;
		}

#if MMXSUPPORTED //TODO DANREMOVE
		//_mm_empty();	// Clear the mmx register state
#endif
	}
	else assert(0);		// Only support YUYV and UYVY formats
}


/* ---- ConvertLowpass16s10bitToV210_sse2 ---- */
void ConvertLowpass16s10bitToV210_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height,
								  int32_t output_pitch, int format, bool inverted)
{
	// Note: This routine swaps the chroma values
	IMAGE *y_image = images[0];
	IMAGE *u_image = images[2];
	IMAGE *v_image = images[1];

	int width = y_image->width;
	int height = output_height;

	PIXEL *y_row_ptr = y_image->band[0];
	PIXEL *u_row_ptr = u_image->band[0];
	PIXEL *v_row_ptr = v_image->band[0];
	int y_pitch = y_image->pitch/sizeof(PIXEL);
	int u_pitch = u_image->pitch/sizeof(PIXEL);
	int v_pitch = v_image->pitch/sizeof(PIXEL);

	uint32_t *outrow = (uint32_t *)output_buffer;

	const int v210_column_step = 6;


	int row;

	// The output pitch should be a positive number before inversion
	assert(output_pitch > 0);
	output_pitch /= sizeof(uint32_t);

#if 1
	// This routine does not handle inversion
	assert(!inverted);
#else
	// Should the image be inverted?
	if (inverted) {
		outrow += (height - 1) * output_pitch;		// Start at the bottom row
		output_pitch = (- output_pitch);			// Negate the pitch to go up
	}
#endif

	// Adjust the width to a multiple of the number of pixels packed into four words
	width -= (width % v210_column_step);

	if (format == COLOR_FORMAT_V210)
	{
		for (row = 0; row < height; row++)
		{
			int column = 0;
			int output_column = 0;

			// Process the rest of the row
			for (; column < width; column += v210_column_step)
			{
				int y1, y2;
				int u;
				int v;
				uint32_t yuv;

				// Get the first u chroma value
				u = (u_row_ptr[column/2] >> PRESCALE_CHROMA);
				if(u<0) u=0;
				if(u>1023) u=1023;

				// Get the first luma value
				y1 = (y_row_ptr[column] >> PRESCALE_LUMA);
				if(y1<0) y1=0;
				if(y1>1023) y1=1023;

				// Get the first v chroma value
				v = (v_row_ptr[column/2] >> PRESCALE_CHROMA);
				if(v<0) v=0;
				if(v>1023) v=1023;

				// Assemble and store the first packed word
				yuv = (v << V210_VALUE3_SHIFT) | (y1 << V210_VALUE2_SHIFT) | (u << V210_VALUE1_SHIFT);
				outrow[output_column++] = yuv;


				// Get the second luma value
				y1 = (y_row_ptr[column + 1] >> PRESCALE_LUMA);
				if(y1<0) y1=0;
				if(y1>1023) y1=1023;

				// Get the second u chroma value
				u = (u_row_ptr[column/2 + 1] >> PRESCALE_CHROMA);
				if(u<0) u=0;
				if(u>1023) u=1023;

				// Get the third luma value
				y2 = (y_row_ptr[column + 2] >> PRESCALE_LUMA);
				if(y2<0) y2=0;
				if(y2>1023) y2=1023;

				// Assemble and store the second packed word
				yuv = (y2 << V210_VALUE3_SHIFT) | (u << V210_VALUE2_SHIFT) | (y1 << V210_VALUE1_SHIFT);
				outrow[output_column++] = yuv;


				// Get the second v chroma value
				v = (v_row_ptr[column/2 + 1] >> PRESCALE_CHROMA);
				if(v<0) v=0;
				if(v>1023) v=1023;

				// Get the fourth luma value
				y1 = (y_row_ptr[column + 3] >> PRESCALE_LUMA);
				if(y1<0) y1=0;
				if(y1>1023) y1=1023;

				// Get the third u chroma value
				u = (u_row_ptr[column/2 + 2] >> PRESCALE_CHROMA);
				if(u<0) u=0;
				if(u>1023) u=1023;

				// Assemble and store the third packed word
				yuv = (u << V210_VALUE3_SHIFT) | (y1 << V210_VALUE2_SHIFT) | (v << V210_VALUE1_SHIFT);
				outrow[output_column++] = yuv;


				// Get the fifth luma value
				y1 = (y_row_ptr[column + 4] >> PRESCALE_LUMA);
				if(y1<0) y1=0;
				if(y1>1023) y1=1023;
				// Get the third v chroma value
				v = (v_row_ptr[column/2 + 2] >> PRESCALE_CHROMA);
				if(v<0) v=0;
				if(v>1023) v=1023;

				// Get the sixth luma value
				y2 = (y_row_ptr[column + 5] >> PRESCALE_LUMA);
				if(y2<0) y2=0;
				if(y2>1023) y2=1023;

				// Assemble and store the fourth packed word
				yuv = (y2 << V210_VALUE3_SHIFT) | (v << V210_VALUE2_SHIFT) | (y1 << V210_VALUE1_SHIFT);
				outrow[output_column++] = yuv;
			}

			// Should have exited the loop just after the last column
			assert(column == width);

			// Advance to the next rows in the input and output images
			y_row_ptr += y_pitch;
			u_row_ptr += u_pitch;
			v_row_ptr += v_pitch;
			outrow += output_pitch;
		}

		////_mm_empty();		// Clear the mmx register state
	}
	else assert(0);		// Only support V210 format
}


#endif /* CFHD_HAS_X86_SSE2 */
