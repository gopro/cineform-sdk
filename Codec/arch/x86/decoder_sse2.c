/*! @file decoder_sse2.c
*
*  @brief x86 SSE2 kernels separated from Codec/decoder.c.
*/

#include "cfhd_simd.h"

#if CFHD_HAS_X86_SSE2

#include <emmintrin.h>
#include "stddef.h"
#include "math.h"
#include "memory.h"
#include "assert.h"
#include "config.h"
#include "decoder.h"
#include "bayer.h"
#include "convert.h"
#include "RGB2YUV.h"
#include "spatial.h"
#include "temporal.h"
#include "frame.h"
#include "wavelet.h"
#include "quantize.h"
#include "filter.h"
#include "draw.h"
#include "swap.h"
#include "thread.h"
#include "metadata.h"
#include "DemoasicFrames.h"

#ifndef min
#define min(x,y) (((x)<(y))?(x):(y))
#endif
#ifndef max
#define max(x,y) (((x)>(y))?(x):(y))
#endif

static bool AllTransformBandsValid(TRANSFORM *transform_array[], int num_channels, int frame_index)
{
	int channel;

	if (!(1 <= num_channels && num_channels <= TRANSFORM_MAX_CHANNELS)) {
		return false;
	}

	if (!(0 <= frame_index && frame_index < TRANSFORM_MAX_FRAMES)) {
		return false;
	}

	for (channel = 0; channel < num_channels; channel++)
	{
		IMAGE *wavelet = transform_array[channel]->wavelet[frame_index];
		if (wavelet == NULL)
		{
			return false;
		}
	}

	return true;
}

/* ---- RGB48VerticalShiftZoom_sse2 ---- */
#define SUBPIXEL	64


static short gains[SUBPIXEL+1][4] = {
    {0*128,0*128,0x7fff,0*128},
    {0*128,2*128,0x7fff,-2*128},
    {0*128,5*128,255*128,-4*128},
    {0*128,8*128,254*128,-6*128},
    {0*128,11*128,253*128,-8*128},
    {0*128,14*128,252*128,-10*128},
    {0*128,18*128,250*128,-12*128},
    {0*128,21*128,248*128,-13*128},
    {-1*128,25*128,247*128,-15*128},
    {-1*128,29*128,244*128,-16*128},
    {-1*128,33*128,241*128,-17*128},
    {-2*128,37*128,239*128,-18*128},
    {-2*128,41*128,236*128,-19*128},
    {-3*128,46*128,233*128,-20*128},
    {-3*128,50*128,229*128,-20*128},
    {-4*128,55*128,226*128,-21*128},
    {-4*128,60*128,221*128,-21*128},
    {-5*128,65*128,217*128,-21*128},
    {-5*128,70*128,213*128,-22*128},
    {-6*128,75*128,209*128,-22*128},
    {-7*128,80*128,205*128,-22*128},
    {-7*128,85*128,199*128,-21*128},
    {-8*128,91*128,194*128,-21*128},
    {-9*128,96*128,190*128,-21*128},
    {-10*128,102*128,185*128,-21*128},
    {-10*128,107*128,179*128,-20*128},
    {-11*128,113*128,174*128,-20*128},
    {-12*128,118*128,169*128,-19*128},
    {-13*128,124*128,164*128,-19*128},
    {-14*128,129*128,159*128,-18*128},
    {-14*128,135*128,152*128,-17*128},
    {-15*128,141*128,147*128,-17*128},
    {-16*128,144*128,144*128,-16*128},
    {-17*128,147*128,141*128,-15*128},
    {-17*128,152*128,135*128,-14*128},
    {-18*128,159*128,129*128,-14*128},
    {-19*128,164*128,124*128,-13*128},
    {-19*128,169*128,118*128,-12*128},
    {-20*128,174*128,113*128,-11*128},
    {-20*128,179*128,107*128,-10*128},
    {-21*128,185*128,102*128,-10*128},
    {-21*128,190*128,96*128,-9*128},
    {-21*128,194*128,91*128,-8*128},
    {-21*128,199*128,85*128,-7*128},
    {-22*128,205*128,80*128,-7*128},
    {-22*128,209*128,75*128,-6*128},
    {-22*128,213*128,70*128,-5*128},
    {-21*128,217*128,65*128,-5*128},
    {-21*128,221*128,60*128,-4*128},
    {-21*128,226*128,55*128,-4*128},
    {-20*128,229*128,50*128,-3*128},
    {-20*128,233*128,46*128,-3*128},
    {-19*128,236*128,41*128,-2*128},
    {-18*128,239*128,37*128,-2*128},
    {-17*128,241*128,33*128,-1*128},
    {-16*128,244*128,29*128,-1*128},
    {-15*128,247*128,25*128,-1*128},
    {-13*128,248*128,21*128,0*128},
    {-12*128,250*128,18*128,0*128},
    {-10*128,252*128,14*128,0*128},
    {-8*128,253*128,11*128,0*128},
    {-6*128,254*128,8*128,0*128},
    {-4*128,255*128,5*128,0*128},
    {-2*128,0x7fff,2*128,0*128},
    {0*128,0*128,0x7fff,0*128}
};


static int lanczos[256] =
{
	0,
   -2,
   -8,
  -18,
  -33,
  -53,
  -77,
 -106,
 -141,
 -179,
 -223,
 -272,
 -325,
 -384,
 -447,
 -514,
 -586,
 -662,
 -742,
 -826,
 -913,
 -1004,
 -1097,
 -1193,
 -1290,
 -1389,
 -1490,
 -1591,
 -1692,
 -1792,
 -1892,
 -1990,
 -2086,
 -2179,
 -2269,
 -2355,
 -2436,
 -2511,
 -2580,
 -2643,
 -2697,
 -2744,
 -2781,
 -2809,
 -2826,
 -2832,
 -2826,
 -2808,
 -2776,
 -2730,
 -2670,
 -2594,
 -2503,
 -2395,
 -2271,
 -2129,
 -1969,
 -1790,
 -1593,
 -1377,
 -1141,
 -886,
 -611,
 -315,
    0,
  336,
  692,
 1069,
 1466,
 1884,
 2321,
 2778,
 3255,
 3750,
 4265,
 4797,
 5347,
 5914,
 6498,
 7097,
 7711,
 8340,
 8982,
 9636,
 10301,
 10977,
 11663,
 12357,
 13058,
 13765,
 14477,
 15192,
 15910,
 16630,
 17349,
 18066,
 18781,
 18871,
 19580,
 20285,
 20986,
 21678,
 22361,
 23035,
 23697,
 24348,
 24983,
 25604,
 26206,
 26790,
 27354,
 27898,
 28419,
 28915,
 29387,
 29832,
 30249,
 30638,
 30997,
 31326,
 31623,
 31886,
 32117,
 32314,
 32476,
 32603,
 32695,
 32749,
 32767,	//was 32768, issue for SSE2
 32749,
 32695,
 32603,
 32476,
 32314,
 32117,
 31886,
 31623,
 31326,
 30997,
 30638,
 30249,
 29832,
 29387,
 28915,
 28419,
 27898,
 27354,
 26790,
 26206,
 25604,
 24983,
 24348,
 23697,
 23035,
 22361,
 21678,
 20986,
 20285,
 19580,
 18871,
 18159,
 18066,
 17349,
 16630,
 15910,
 15192,
 14477,
 13765,
 13058,
 12357,
 11663,
 10977,
 10301,
 9636,
 8982,
 8340,
 7711,
 7097,
 6498,
 5914,
 5347,
 4797,
 4265,
 3750,
 3255,
 2778,
 2321,
 1884,
 1466,
 1069,
  692,
  336,
    0,
 -315,
 -611,
 -886,
 -1141,
 -1377,
 -1593,
 -1790,
 -1969,
 -2129,
 -2271,
 -2395,
 -2503,
 -2594,
 -2670,
 -2730,
 -2776,
 -2808,
 -2826,
 -2832,
 -2826,
 -2809,
 -2781,
 -2744,
 -2697,
 -2643,
 -2580,
 -2511,
 -2436,
 -2355,
 -2269,
 -2179,
 -2086,
 -1990,
 -1892,
 -1792,
 -1692,
 -1591,
 -1490,
 -1389,
 -1290,
 -1193,
 -1097,
 -1004,
 -913,
 -826,
 -742,
 -662,
 -586,
 -514,
 -447,
 -384,
 -325,
 -272,
 -223,
 -179,
 -141,
 -106,
  -77,
  -53,
  -33,
  -18,
   -8,
   -2,
};

void RGB48VerticalShiftZoom_sse2(DECODER *decoder, unsigned short *RGB48, unsigned short *buffer,
						int widthbytes, int height, int pitch, float offset,
						float zoom)
{
	float yposf,ystepf;
	int x;
	//int endofSSEline = 0;
	unsigned short *scanline[4];
	//int spitch = pitch/2;
	int neg = 0,step;

	__m128i lA,lB,lC,lD,gA,gB,gC,gD,o128,t1;
	__m128i *lineA, *lineB, *lineC, *lineD, *outline128;

	offset = -offset;

	yposf = height * offset;
	yposf = (float)height*(0.5f - 1.0f/(2.0f*zoom) - offset);
	ystepf = 1.0f/zoom;

	if(yposf < 0.0)
		neg = 1;

	if(pitch < 0)
		yposf -= ystepf;

/*	yposi = floor(yposf);

	remainf = yposf - (float)yposi;
	tablepos = (remainf*(float)SUBPIXEL);

	yposi = abs(yposi);

	if(yposi==0 && tablepos == 0)
		return; // no move required
*/
	// -3 , 0 best small notch at zero?
	//

	switch(decoder->StereoBufferFormat)
	{
	case DECODED_FORMAT_RGB32:
	case DECODED_FORMAT_RGB24:
	case DECODED_FORMAT_YUYV:
		step = 16;
		break;
	case DECODED_FORMAT_W13A:
	case DECODED_FORMAT_RG64:
	case DECODED_FORMAT_WP13:
	case DECODED_FORMAT_RG48:
	default:
		step = 32;
		break;
	}

	{
		static char zeroline[1024] = {0};
		int y,yoffset = ((int)(yposf-2.0)),yend = ((int)(yposf+2.0+ystepf*height));
		unsigned char *src = (unsigned char *)RGB48;
		unsigned char *dst = (unsigned char *)RGB48;
		unsigned char *ptr = (unsigned char *)buffer;

		if(yoffset < 0) yoffset = 0;
		if(yend > height) yend = height;

		src += pitch * yoffset;

		for(y=yoffset; y<yend; y++)
		{
			memcpy(ptr, src, widthbytes);

			ptr += widthbytes;
			src += pitch;
		}

		ptr = (unsigned char *)buffer;
		for(y=0;y<height; y++)
		{
			int i,t,yp = ((int)yposf);
			int rmdr = 63-((int)(yposf*64.0) & 63);
			int gains[4];

			yp -= 1; // use -2 cause a image down shift //DAN20100225
			t = 0;
			for(i=0; i<4; i++)
			{
				if(yp<0 || yp>= height) // skip 0 line as the top line was zagged
				{
					t += gains[i] = lanczos[rmdr];
					scanline[i] = (unsigned short *)zeroline;
				}
				else
				{
					t += gains[i] = lanczos[rmdr];
					scanline[i] = (unsigned short *)&ptr[widthbytes*(yp-yoffset)];
				}

				yp++;
				rmdr+=64;
			}

			if(t)
			{
				__m128i half;

				gA = _mm_set1_epi16(gains[0]);
				gB = _mm_set1_epi16(gains[1]);
				gC = _mm_set1_epi16(gains[2]);
				gD = _mm_set1_epi16(gains[3]);

				outline128 = (__m128i *)dst;

				lineA = (__m128i *)scanline[0];
				lineB = (__m128i *)scanline[1];
				lineC = (__m128i *)scanline[2];
				lineD = (__m128i *)scanline[3];

				switch(decoder->StereoBufferFormat)
				{
				case DECODED_FORMAT_W13A:
				case DECODED_FORMAT_WP13:
					for(x=0;x<widthbytes; x+=step)
					{
						lA =  _mm_loadu_si128(lineA++);
						lB =  _mm_loadu_si128(lineB++);
						lC =  _mm_loadu_si128(lineC++);
						lD =  _mm_loadu_si128(lineD++);

						o128 = _mm_mulhi_epi16(lA, gA);

						t1 = _mm_mulhi_epi16(lB, gB);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lC, gC);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lD, gD);
						o128 = _mm_adds_epi16(o128,t1);


						// upper limit to 32767
						o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
						o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
						o128 = _mm_slli_epi16(o128,1);
						_mm_storeu_si128(outline128++, o128);

						lA =  _mm_loadu_si128(lineA++);
						lB =  _mm_loadu_si128(lineB++);
						lC =  _mm_loadu_si128(lineC++);
						lD =  _mm_loadu_si128(lineD++);


						o128 = _mm_mulhi_epi16(lA, gA);

						t1 = _mm_mulhi_epi16(lB, gB);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lC, gC);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lD, gD);
						o128 = _mm_adds_epi16(o128,t1);

						
						// upper limit to 32767
						o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
						o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
						o128 = _mm_slli_epi16(o128,1);

						_mm_storeu_si128(outline128++, o128);
					}
					break;


				case DECODED_FORMAT_RG64:
				case DECODED_FORMAT_RG48:
					for(x=0;x<widthbytes; x+=step)
					{
						lA =  _mm_loadu_si128(lineA++);
						lA = _mm_srli_epi16(lA,3); //13-bit unsigned
						lB =  _mm_loadu_si128(lineB++);
						lB = _mm_srli_epi16(lB,3); //13-bit unsigned
						lC =  _mm_loadu_si128(lineC++);
						lC = _mm_srli_epi16(lC,3); //13-bit unsigned
						lD =  _mm_loadu_si128(lineD++);
						lD = _mm_srli_epi16(lD,3); //13-bit unsigned

						o128 = _mm_mulhi_epi16(lA, gA);

						t1 = _mm_mulhi_epi16(lB, gB);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lC, gC);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lD, gD);
						o128 = _mm_adds_epi16(o128,t1);


						o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
						o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
						o128 = _mm_slli_epi16(o128,4);
						_mm_storeu_si128(outline128++, o128);

						lA =  _mm_loadu_si128(lineA++);
						lA = _mm_srli_epi16(lA,3); //13-bit unsigned
						lB =  _mm_loadu_si128(lineB++);
						lB = _mm_srli_epi16(lB,3); //13-bit unsigned
						lC =  _mm_loadu_si128(lineC++);
						lC = _mm_srli_epi16(lC,3); //13-bit unsigned
						lD =  _mm_loadu_si128(lineD++);
						lD = _mm_srli_epi16(lD,3); //13-bit unsigned


						o128 = _mm_mulhi_epi16(lA, gA);

						t1 = _mm_mulhi_epi16(lB, gB);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lC, gC);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lD, gD);
						o128 = _mm_adds_epi16(o128,t1);

						o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
						o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
						o128 = _mm_slli_epi16(o128,4);
						_mm_storeu_si128(outline128++, o128);
					}
					break;
				case DECODED_FORMAT_RGB32:
				case DECODED_FORMAT_RGB24:
				case DECODED_FORMAT_YUYV:
					for(x=0;x<widthbytes; x+=step)
					{

						lA =  _mm_loadu_si128(lineA);
						lA = _mm_unpackhi_epi8 (_mm_setzero_si128(), lA);
						lB =  _mm_loadu_si128(lineB);
						lB = _mm_unpackhi_epi8 (_mm_setzero_si128(), lB);
						lC =  _mm_loadu_si128(lineC);
						lC = _mm_unpackhi_epi8 (_mm_setzero_si128(), lC);
						lD =  _mm_loadu_si128(lineD);
						lD = _mm_unpackhi_epi8 (_mm_setzero_si128(), lD);

						lA = _mm_srli_epi16(lA,3); //13-bit unsigned
						lB = _mm_srli_epi16(lB,3); //13-bit unsigned
						lC = _mm_srli_epi16(lC,3); //13-bit unsigned
						lD = _mm_srli_epi16(lD,3); //13-bit unsigned

						o128 = _mm_mulhi_epi16(lA, gA);

						t1 = _mm_mulhi_epi16(lB, gB);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lC, gC);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lD, gD);
						o128 = _mm_adds_epi16(o128,t1);


						o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
						o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
						o128 = _mm_slli_epi16(o128,4);
						half = o128;

						lA =  _mm_loadu_si128(lineA++);
						lA = _mm_unpacklo_epi8 (_mm_setzero_si128(), lA);
						lB =  _mm_loadu_si128(lineB++);
						lB = _mm_unpacklo_epi8 (_mm_setzero_si128(), lB);
						lC =  _mm_loadu_si128(lineC++);
						lC = _mm_unpacklo_epi8 (_mm_setzero_si128(), lC);
						lD =  _mm_loadu_si128(lineD++);
						lD = _mm_unpacklo_epi8 (_mm_setzero_si128(), lD);

						lA = _mm_srli_epi16(lA,3); //13-bit unsigned
						lB = _mm_srli_epi16(lB,3); //13-bit unsigned
						lC = _mm_srli_epi16(lC,3); //13-bit unsigned
						lD = _mm_srli_epi16(lD,3); //13-bit unsigned


						o128 = _mm_mulhi_epi16(lA, gA);

						t1 = _mm_mulhi_epi16(lB, gB);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lC, gC);
						o128 = _mm_adds_epi16(o128,t1);

						t1 = _mm_mulhi_epi16(lD, gD);
						o128 = _mm_adds_epi16(o128,t1);

						o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
						o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
						o128 = _mm_slli_epi16(o128,4);

						half = _mm_srli_epi16(half,8);
						o128 = _mm_srli_epi16(o128,8);
						o128 = _mm_packus_epi16(o128, half);
						_mm_storeu_si128(outline128++, o128);
					}
					break;
				}
			}
			else
			{
				if(decoder->StereoBufferFormat == DECODED_FORMAT_YUYV)
				{
					memset(dst, 0x10801080, widthbytes);
				}
				else
				{
					memset(dst, 0, widthbytes);
				}
			}

			yposf += ystepf;
			dst += pitch;
		}
		/*ptr = (unsigned char *)buffer;
		for(y=0;y<height; y++)
		{
			int r,g,b,yp = ((int)yposf);

			yposf += ystepf;

			if(yp<0 || yp>= height)
			{
				memset(dst, 0, widthbytes);
			}
			else
			{
				memcpy(dst, &ptr[widthbytes*yp], widthbytes);
			}
			dst += pitch;
		}*/
	}
}


/* ---- RGB48VerticalShiftZoomFine_sse2 ---- */
void RGB48VerticalShiftZoomFine_sse2(DECODER *decoder, unsigned short *RGB48, unsigned short *buffer,
						int widthbytes, int height, int pitch, float offset,
						float zoom, int xx)
{
	float yposf,ystepf;
	//int endofSSEline = 0;
	unsigned short *scanline[4];
	//int spitch = pitch/2;
	int neg = 0,step;

	__m128i lA,lB,lC,lD,gA,gB,gC,gD,o128,t1;
	uint8_t *lineAPos, *lineBPos, *lineCPos, *lineDPos;
	uint8_t *outlinePos8;
	uint16_t *outlinePos16;

	offset = -offset;

	//yposf = height * offset;
	yposf = (float)height*(0.5f - 1.0f/(2.0f*zoom) - offset);
	ystepf = 1.0f/zoom;

	if(yposf < 0.0)
		neg = 1;

	if(pitch < 0)
		yposf -= ystepf;

/*	yposi = floor(yposf);

	remainf = yposf - (float)yposi;
	tablepos = (remainf*(float)SUBPIXEL);

	yposi = abs(yposi);

	if(yposi==0 && tablepos == 0)
		return; // no move required
*/
	// -3 , 0 best small notch at zero?
	//

	switch(decoder->StereoBufferFormat)
	{
	case DECODED_FORMAT_RGB32:
		step = 4;
		break;
	case DECODED_FORMAT_RGB24:
		step = 3;
		break;
	case DECODED_FORMAT_YUYV:
		step = 4;
		break;
	case DECODED_FORMAT_W13A:
	case DECODED_FORMAT_RG64:
		step = 8;
		break;
	case DECODED_FORMAT_WP13:
	case DECODED_FORMAT_RG48:
		step = 6;
		break;
	default:
		assert(0);
		break;
	}

	{
		static char zeroline[1024] = {0};
		int y,yoffset = ((int)(yposf-2.0)),yend = ((int)(yposf+2.0+ystepf*height));
		unsigned char *src = (unsigned char *)RGB48;
		unsigned char *dst = (unsigned char *)RGB48;
		unsigned char *ptr = (unsigned char *)buffer;

		if(yoffset < 0) yoffset = 0;
		if(yend > height) yend = height;

		src += pitch * yoffset;

		for(y=yoffset; y<yend; y++)
		{
			memcpy(ptr, src, widthbytes);

			ptr += widthbytes;
			src += pitch;
		}

		ptr = (unsigned char *)buffer;
		for(y=0;y<height; y++)
		{
			int i,t,yp = ((int)yposf);
			int rmdr = 63-((int)(yposf*64.0) & 63);
			int gains[4];

			yp -= 1; // use -2 cause a image down shift //DAN20100225
			t = 0;
			for(i=0; i<4; i++)
			{
				if(yp<0 || yp>= height) // skip 0 line as the top line was zagged
				{
					t += gains[i] = lanczos[rmdr];
					scanline[i] = (unsigned short *)zeroline;
				}
				else
				{
					t += gains[i] = lanczos[rmdr];
					scanline[i] = (unsigned short *)&ptr[widthbytes*(yp-yoffset)];
				}

				yp++;
				rmdr+=64;
			}

			if(t)
			{
				gA = _mm_set1_epi16(gains[0]);
				gB = _mm_set1_epi16(gains[1]);
				gC = _mm_set1_epi16(gains[2]);
				gD = _mm_set1_epi16(gains[3]);
				outlinePos8 = (uint8_t *)dst;
				outlinePos16 = (uint16_t *)dst;

				lineAPos = (uint8_t *)scanline[0];
				lineBPos = (uint8_t *)scanline[1];
				lineCPos = (uint8_t *)scanline[2];
				lineDPos = (uint8_t *)scanline[3];

				switch(decoder->StereoBufferFormat)
				{
				case DECODED_FORMAT_W13A:
					lA =  _mm_loadu_si128((__m128i *)lineAPos);	lineAPos+=8;
					lB =  _mm_loadu_si128((__m128i *)lineBPos);	lineBPos+=8;
					lC =  _mm_loadu_si128((__m128i *)lineCPos);	lineCPos+=8;
					lD =  _mm_loadu_si128((__m128i *)lineDPos);	lineDPos+=8;

					o128 = _mm_mulhi_epi16(lA, gA);

					t1 = _mm_mulhi_epi16(lB, gB);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lC, gC);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lD, gD);
					o128 = _mm_adds_epi16(o128,t1);

					// upper limit to 32767
					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
					o128 = _mm_slli_epi16(o128,1);

					//_mm_storeu_si128((__m128i *)outlinePos, o128); 
					outlinePos16[0] = _mm_extract_epi16(o128, 0);
					outlinePos16[1] = _mm_extract_epi16(o128, 1);
					outlinePos16[2] = _mm_extract_epi16(o128, 2);
					outlinePos16[3] = _mm_extract_epi16(o128, 3);
					outlinePos16+=4;
					break;

				case DECODED_FORMAT_WP13:
					lA =  _mm_loadu_si128((__m128i *)lineAPos);	lineAPos+=6;
					lB =  _mm_loadu_si128((__m128i *)lineBPos);	lineBPos+=6;
					lC =  _mm_loadu_si128((__m128i *)lineCPos);	lineCPos+=6;
					lD =  _mm_loadu_si128((__m128i *)lineDPos);	lineDPos+=6;

					o128 = _mm_mulhi_epi16(lA, gA);

					t1 = _mm_mulhi_epi16(lB, gB);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lC, gC);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lD, gD);
					o128 = _mm_adds_epi16(o128,t1);

					// upper limit to 32767
					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
					o128 = _mm_slli_epi16(o128,1);

					//_mm_storeu_si128((__m128i *)outlinePos, o128); 
					outlinePos16[0] = _mm_extract_epi16(o128, 0);
					outlinePos16[1] = _mm_extract_epi16(o128, 1);
					outlinePos16[2] = _mm_extract_epi16(o128, 2);
					outlinePos16+=3;
					break;

				case DECODED_FORMAT_RG64:
					lA =  _mm_loadu_si128((__m128i *)lineAPos);	lineAPos+=8;
					lB =  _mm_loadu_si128((__m128i *)lineBPos);	lineBPos+=8;
					lC =  _mm_loadu_si128((__m128i *)lineCPos);	lineCPos+=8;
					lD =  _mm_loadu_si128((__m128i *)lineDPos);	lineDPos+=8;

					lA = _mm_srli_epi16(lA,3); //13-bit unsigned
					lB = _mm_srli_epi16(lB,3); //13-bit unsigned
					lC = _mm_srli_epi16(lC,3); //13-bit unsigned
					lD = _mm_srli_epi16(lD,3); //13-bit unsigned

					o128 = _mm_mulhi_epi16(lA, gA);

					t1 = _mm_mulhi_epi16(lB, gB);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lC, gC);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lD, gD);
					o128 = _mm_adds_epi16(o128,t1);


					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_slli_epi16(o128,4);


					//_mm_storeu_si128((__m128i *)outlinePos, o128); 
					outlinePos16[0] = _mm_extract_epi16(o128, 0);
					outlinePos16[1] = _mm_extract_epi16(o128, 1);
					outlinePos16[2] = _mm_extract_epi16(o128, 2);
					outlinePos16[3] = _mm_extract_epi16(o128, 3);
					outlinePos16+=4;
					break;

				case DECODED_FORMAT_RG48:
					lA =  _mm_loadu_si128((__m128i *)lineAPos);	lineAPos+=6;
					lB =  _mm_loadu_si128((__m128i *)lineBPos);	lineBPos+=6;
					lC =  _mm_loadu_si128((__m128i *)lineCPos);	lineCPos+=6;
					lD =  _mm_loadu_si128((__m128i *)lineDPos);	lineDPos+=6;

					lA = _mm_srli_epi16(lA,3); //13-bit unsigned
					lB = _mm_srli_epi16(lB,3); //13-bit unsigned
					lC = _mm_srli_epi16(lC,3); //13-bit unsigned
					lD = _mm_srli_epi16(lD,3); //13-bit unsigned

					o128 = _mm_mulhi_epi16(lA, gA);

					t1 = _mm_mulhi_epi16(lB, gB);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lC, gC);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lD, gD);
					o128 = _mm_adds_epi16(o128,t1);


					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_slli_epi16(o128,4);


					//_mm_storeu_si128((__m128i *)outlinePos, o128); 
					outlinePos16[0] = _mm_extract_epi16(o128, 0);
					outlinePos16[1] = _mm_extract_epi16(o128, 1);
					outlinePos16[2] = _mm_extract_epi16(o128, 2);
					outlinePos16+=3;
					break;

				case DECODED_FORMAT_RGB32:
				case DECODED_FORMAT_YUYV:
					lA =  _mm_loadu_si128((__m128i *)lineAPos);	lineAPos+=4;
					lA = _mm_unpackhi_epi8 (_mm_setzero_si128(), lA);
					lB =  _mm_loadu_si128((__m128i *)lineBPos);	lineBPos+=4;
					lB = _mm_unpackhi_epi8 (_mm_setzero_si128(), lB);
					lC =  _mm_loadu_si128((__m128i *)lineCPos);	lineCPos+=4;
					lC = _mm_unpackhi_epi8 (_mm_setzero_si128(), lC);
					lD =  _mm_loadu_si128((__m128i *)lineDPos);	lineDPos+=4;
					lD = _mm_unpackhi_epi8 (_mm_setzero_si128(), lD);

					lA = _mm_srli_epi16(lA,3); //13-bit unsigned
					lB = _mm_srli_epi16(lB,3); //13-bit unsigned
					lC = _mm_srli_epi16(lC,3); //13-bit unsigned
					lD = _mm_srli_epi16(lD,3); //13-bit unsigned

					o128 = _mm_mulhi_epi16(lA, gA);

					t1 = _mm_mulhi_epi16(lB, gB);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lC, gC);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lD, gD);
					o128 = _mm_adds_epi16(o128,t1);


					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_srli_epi16(o128,4);
					outlinePos8[0] = _mm_extract_epi16(o128, 0);
					outlinePos8[1] = _mm_extract_epi16(o128, 1);
					outlinePos8[2] = _mm_extract_epi16(o128, 2);
					outlinePos8[3] = _mm_extract_epi16(o128, 3);
					outlinePos8+=4;
					break;

				case DECODED_FORMAT_RGB24:
					{
					int r,g,b;

					b = ((lineAPos[0] * gains[0])>>7) + 
						((lineBPos[0] * gains[1])>>7) + 
						((lineCPos[0] * gains[2])>>7) + 
						((lineDPos[0] * gains[3])>>7); //16-bit

					g = ((lineAPos[1] * gains[0])>>7) + 
						((lineBPos[1] * gains[1])>>7) + 
						((lineCPos[1] * gains[2])>>7) + 
						((lineDPos[1] * gains[3])>>7); //16-bit

					r = ((lineAPos[2] * gains[0])>>7) + 
						((lineBPos[2] * gains[1])>>7) + 
						((lineCPos[2] * gains[2])>>7) + 
						((lineDPos[2] * gains[3])>>7); //16-bit

					if(r<0) r = 0; if(r>65535) r = 65535;
					if(g<0) g = 0; if(g>65535) g = 65535;
					if(b<0) b = 0; if(b>65535) b = 65535;

					lineAPos+=3;
					lineBPos+=3;
					lineCPos+=3;
					lineDPos+=3;

					outlinePos8[0] = b >> 8; //b
					outlinePos8[1] = g >> 8; //g
					outlinePos8[2] = r >> 8; //r
					outlinePos8+=3;

					/* SSE2 can't load byte alligned 
					lA =  _mm_loadu_si128((__m128i *)lineAPos);	lineAPos+=3;
					lA = _mm_unpackhi_epi8 (_mm_setzero_si128(), lA);
					lB =  _mm_loadu_si128((__m128i *)lineBPos);	lineBPos+=3;
					lB = _mm_unpackhi_epi8 (_mm_setzero_si128(), lB);
					lC =  _mm_loadu_si128((__m128i *)lineCPos);	lineCPos+=3;
					lC = _mm_unpackhi_epi8 (_mm_setzero_si128(), lC);
					lD =  _mm_loadu_si128((__m128i *)lineDPos);	lineDPos+=3;
					lD = _mm_unpackhi_epi8 (_mm_setzero_si128(), lD);

					lA = _mm_srli_epi16(lA,3); //13-bit unsigned
					lB = _mm_srli_epi16(lB,3); //13-bit unsigned
					lC = _mm_srli_epi16(lC,3); //13-bit unsigned
					lD = _mm_srli_epi16(lD,3); //13-bit unsigned

					o128 = _mm_mulhi_epi16(lA, gA);

					t1 = _mm_mulhi_epi16(lB, gB);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lC, gC);
					o128 = _mm_adds_epi16(o128,t1);

					t1 = _mm_mulhi_epi16(lD, gD);
					o128 = _mm_adds_epi16(o128,t1);


					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_srli_epi16(o128,4);
					outlinePos8[0] = _mm_extract_epi16(o128, 0); //b
					outlinePos8[1] = _mm_extract_epi16(o128, 1); //g
					outlinePos8[2] = _mm_extract_epi16(o128, 2); //r
					outlinePos8+=3;
					*/
					}
					break;
				}
			}
			else
			{
				if(decoder->StereoBufferFormat == DECODED_FORMAT_YUYV)
				{
					memset(dst, 0x10801080, widthbytes);
				}
				else
				{
					memset(dst, 0, widthbytes);
				}
			}

			yposf += ystepf;
			dst += pitch;
		}
	}
}


/* ---- RGB48VerticalShift_sse2 ---- */
void RGB48VerticalShift_sse2(DECODER *decoder, unsigned short *RGB48, unsigned short *buffer,
						int widthbytes, int height, int pitch, float offset)
{
	float yposf,remainf;
	int yposi,tablepos,x,y;
	int gainA,gainB,gainC,gainD;
	//int endofSSEline = 0;
	unsigned short *scanline[4], *tline;
	int spitch = pitch/2;
	int neg = 0,shift = 0,skip,step;
	int origwidthbytes = widthbytes;
	int origwidthextra;

	__m128i lA, lB, lC, lD, gA, gB, gC, gD, o128, t1;
	__m128i *lineA, *lineB, *lineC, *lineD, *outline128;

//	offset = -offset;

	if(offset < 0.0)
		neg = 1;

	yposf = height * offset;
	yposi = (int)floor(yposf);

	remainf = yposf - (float)yposi;
	tablepos = (int)(remainf*(float)SUBPIXEL);

	yposi = abs(yposi);

	if(yposi==0 && tablepos == 0)
		return; // no move required

	// -3 , 0 best small notch at zero?
	//

	if(neg)
	{
		yposi -= 2;
		gainA = gains[tablepos][0];
		gainB = gains[tablepos][1];
		gainC = gains[tablepos][2];
		gainD = gains[tablepos][3];
	}
	else
	{
		yposi -= 1; //offset inherent in the table
		gainD = gains[tablepos][0];
		gainC = gains[tablepos][1];
		gainB = gains[tablepos][2];
		gainA = gains[tablepos][3];
	}

	gA = _mm_set1_epi16(gainA);
	gB = _mm_set1_epi16(gainB);
	gC = _mm_set1_epi16(gainC);
	gD = _mm_set1_epi16(gainD);


	switch(decoder->StereoBufferFormat)
	{
	case DECODED_FORMAT_RGB32:
		skip = 4;
		step = 16;
		break;
	case DECODED_FORMAT_RGB24:
		skip = 3;
		step = 16;
		break;
	case DECODED_FORMAT_YUYV:
		skip = 2;
		step = 16;
		break;
	case DECODED_FORMAT_WP13:
	case DECODED_FORMAT_RG48:
	case DECODED_FORMAT_W13A:
	case DECODED_FORMAT_RG64:
	default:
		skip = 6;
		step = 32;
		break;
	}


//	scanline[0] = buffer;
//	scanline[1] = buffer + width*skip/2;
//	scanline[2] = buffer + width*skip/2*2;
//	scanline[3] = buffer + width*skip/2*3;

	widthbytes += (step - 1);
	widthbytes -= (widthbytes % step);
	origwidthextra = (origwidthbytes % step);

	scanline[0] = buffer;
	scanline[1] = buffer + widthbytes/2;
	scanline[2] = buffer + widthbytes/2*2;
	scanline[3] = buffer + widthbytes/2*3;


	for(y=0; y<4; y++)
	{
		if(yposi+y >=0 && yposi+y<height)
		{
			unsigned short *ptr = RGB48;
			if(neg)
				ptr += (height-1-yposi-y)*spitch;
			else
				ptr += (yposi+y)*spitch;
			memcpy(scanline[y], ptr, origwidthbytes);
		}
		else
		{
			memset(scanline[y], 0, origwidthbytes);
		}
	}

	{


		for(y=0;y<height; y++)
		{
			unsigned short *ptr = RGB48;

			if(neg)
				ptr += (height-y-1)*spitch;
			else
				ptr += y*spitch;
			outline128 = (__m128i *)ptr;

			lineA = (__m128i *)scanline[0];
			lineB = (__m128i *)scanline[1];
			lineC = (__m128i *)scanline[2];
			lineD = (__m128i *)scanline[3];

			//for(x=0;x<width*skip/2; x+=step)
			for(x=0;x<widthbytes; x+=step)
			{
				__m128i half;

				switch(decoder->StereoBufferFormat)
				{
				case DECODED_FORMAT_W13A:
				case DECODED_FORMAT_WP13:
					{
						lA =  _mm_loadu_si128(lineA++);
						lB =  _mm_loadu_si128(lineB++);
						lC =  _mm_loadu_si128(lineC++);
						lD =  _mm_loadu_si128(lineD++);

						shift = 0;
					}
					break;
				case DECODED_FORMAT_RG64:
				case DECODED_FORMAT_RG48:
					{
						lA =  _mm_loadu_si128(lineA++);
						lA = _mm_srli_epi16(lA,3); //13-bit unsigned
						lB =  _mm_loadu_si128(lineB++);
						lB = _mm_srli_epi16(lB,3); //13-bit unsigned
						lC =  _mm_loadu_si128(lineC++);
						lC = _mm_srli_epi16(lC,3); //13-bit unsigned
						lD =  _mm_loadu_si128(lineD++);
						lD = _mm_srli_epi16(lD,3); //13-bit unsigned

						shift = 3;
					}
					break;
				case DECODED_FORMAT_RGB32:
				case DECODED_FORMAT_RGB24:
				case DECODED_FORMAT_YUYV:

					lA =  _mm_loadu_si128(lineA);
					lA = _mm_unpackhi_epi8 (_mm_setzero_si128(), lA);
					lB =  _mm_loadu_si128(lineB);
					lB = _mm_unpackhi_epi8 (_mm_setzero_si128(), lB);
					lC =  _mm_loadu_si128(lineC);
					lC = _mm_unpackhi_epi8 (_mm_setzero_si128(), lC);
					lD =  _mm_loadu_si128(lineD);
					lD = _mm_unpackhi_epi8 (_mm_setzero_si128(), lD);

					lA = _mm_srli_epi16(lA,3); //13-bit unsigned
					lB = _mm_srli_epi16(lB,3); //13-bit unsigned
					lC = _mm_srli_epi16(lC,3); //13-bit unsigned
					lD = _mm_srli_epi16(lD,3); //13-bit unsigned

					shift = 3;

					break;
				}

				o128 = _mm_mulhi_epi16(lA, gA);

				t1 = _mm_mulhi_epi16(lB, gB);
				o128 = _mm_adds_epi16(o128,t1);

				t1 = _mm_mulhi_epi16(lC, gC);
				o128 = _mm_adds_epi16(o128,t1);

				t1 = _mm_mulhi_epi16(lD, gD);
				o128 = _mm_adds_epi16(o128,t1);

				if(shift)
				{
					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_slli_epi16(o128,4);
				}
				else
				{			
					// upper limit to 32767
					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
					o128 = _mm_slli_epi16(o128,1);
				}

				if(skip == 6) //RGB48 || WP13
				{						
					if(widthbytes == origwidthbytes || x+16 < origwidthbytes)
						_mm_storeu_si128(outline128++, o128);
					else
					{
						//if(x < origwidthbytes+16/*bytes in an SSE2 reg*/)
						_mm_storeu_si128((__m128i *)scanline[0], o128);
						memcpy((char *)outline128, (char *)scanline[0], origwidthextra);
						outline128++;
					}
				}
				else
				{
					half = o128;
				}





				switch(decoder->StereoBufferFormat)
				{
				case DECODED_FORMAT_W13A:
				case DECODED_FORMAT_WP13:
					{
						lA =  _mm_loadu_si128(lineA++);
						lB =  _mm_loadu_si128(lineB++);
						lC =  _mm_loadu_si128(lineC++);
						lD =  _mm_loadu_si128(lineD++);

						shift = 0;
					}
					break;
				case DECODED_FORMAT_RG64:
				case DECODED_FORMAT_RG48:
					{
						lA =  _mm_loadu_si128(lineA++);
						lA = _mm_srli_epi16(lA,3); //13-bit unsigned
						lB =  _mm_loadu_si128(lineB++);
						lB = _mm_srli_epi16(lB,3); //13-bit unsigned
						lC =  _mm_loadu_si128(lineC++);
						lC = _mm_srli_epi16(lC,3); //13-bit unsigned
						lD =  _mm_loadu_si128(lineD++);
						lD = _mm_srli_epi16(lD,3); //13-bit unsigned

						shift = 3;
					}
					break;
				case DECODED_FORMAT_RGB32:
				case DECODED_FORMAT_RGB24:
				case DECODED_FORMAT_YUYV:

					lA =  _mm_loadu_si128(lineA++);
					lA = _mm_unpacklo_epi8 (_mm_setzero_si128(), lA);
					lB =  _mm_loadu_si128(lineB++);
					lB = _mm_unpacklo_epi8 (_mm_setzero_si128(), lB);
					lC =  _mm_loadu_si128(lineC++);
					lC = _mm_unpacklo_epi8 (_mm_setzero_si128(), lC);
					lD =  _mm_loadu_si128(lineD++);
					lD = _mm_unpacklo_epi8 (_mm_setzero_si128(), lD);

					lA = _mm_srli_epi16(lA,3); //13-bit unsigned
					lB = _mm_srli_epi16(lB,3); //13-bit unsigned
					lC = _mm_srli_epi16(lC,3); //13-bit unsigned
					lD = _mm_srli_epi16(lD,3); //13-bit unsigned

					shift = 3;

					break;
				}

				o128 = _mm_mulhi_epi16(lA, gA);

				t1 = _mm_mulhi_epi16(lB, gB);
				o128 = _mm_adds_epi16(o128,t1);

				t1 = _mm_mulhi_epi16(lC, gC);
				o128 = _mm_adds_epi16(o128,t1);

				t1 = _mm_mulhi_epi16(lD, gD);
				o128 = _mm_adds_epi16(o128,t1);

				if(shift)
				{
					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
					o128 = _mm_slli_epi16(o128,4);
				}
				else
				{
					// upper limit to 32767
					o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
					o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
					o128 = _mm_slli_epi16(o128,1);
				}

				if(skip != 6) //!RGB48 || !WP13
				{
					half = _mm_srli_epi16(half,8);
					o128 = _mm_srli_epi16(o128,8);
					o128 = _mm_packus_epi16(o128, half);
				}

				if(widthbytes == origwidthbytes || x+32 < origwidthbytes)
				{	
					_mm_storeu_si128(outline128++, o128);
				}
				else
				{
					//if(x+16 < origwidthbytes+16)
				
					if(origwidthextra > 16)
					{
						_mm_storeu_si128((__m128i *)scanline[0], o128);
						memcpy((char *)outline128, (char *)scanline[0], origwidthextra - 16);
					}
					outline128++;
				}
			}

			tline = scanline[0];
			scanline[0] = scanline[1];
			scanline[1] = scanline[2];
			scanline[2] = scanline[3];
			scanline[3] = tline;

			if(yposi+y+4 >=0 && yposi+y+4<height)
			{
				unsigned short *ptr = RGB48;
				if(neg)
					ptr += (height-1-(yposi+y+4))*spitch;
				else
					ptr += (yposi+y+4)*spitch;
				memcpy(scanline[3], ptr, origwidthbytes);
			}
			else
			{
				memset(scanline[3], 0, origwidthbytes);
			}
		}
	}
}


/* ---- RGB48HoriShiftZoom_sse2 ---- */
void RGB48HoriShiftZoom_sse2(DECODER *decoder, unsigned short *RGB48, unsigned short *buffer, int width, int height, int line, float hoffset, float roffset, float zoom, int flip, float frameTilt, int eye)
{
	float xposf,xstepf;
	int x;
	//int endofSSEline = 0;
	unsigned short *scanline = (unsigned short *)buffer;
	short *sscanline = (short *)buffer;
	int neg = 0;
	float offset = hoffset;

	if(flip)
	{
		unsigned short *ptrL = RGB48;
		unsigned short *ptrR = RGB48;
		ptrR += (width*3) - 3;
		for(x=0;x<width/2;x++)
		{
			int t;

			t = *ptrL;
			*ptrL++ = *ptrR;
			*ptrR++ = t;
			t = *ptrL;
			*ptrL++ = *ptrR;
			*ptrR++ = t;
			t = *ptrL;
			*ptrL++ = *ptrR;
			*ptrR++ = t;
			ptrR -= 6;
		}
	}


	if(eye > 0)
	{
		zoom *= 1.0f + frameTilt;
	}
	else
	{
		zoom /= 1.0f + frameTilt;
	}


	xposf = (float)width*(0.5f - 1.0f/(2.0f*zoom) - offset);
	xposf -= width * roffset * 0.5f / zoom;
	xposf += (float)line * ((float)width* roffset / ((float)height*zoom));

	if(xposf < 0.0)
		neg = 1;

	xstepf = 1.0f/zoom;


	memcpy(scanline, RGB48, width*3*2);
	{
		//unsigned short zeroline[3] = {0};
		int xx = 0;
		int ixpos = (int)(xposf * 65536.0f);
		int ixstep = (int)(xstepf * 65536.0f);
		float xbase = xposf / (float)width;
		float xstep = xstepf / (float)width;
		float z = (decoder->cfhddata.FrameHDynamic - 1.0f)*2.0f;
	//	int holdstart = width*5/10; // Use to specify a area of uniform stretch
	//	int holdend = width*5/10;
		int holdstart = (int)((decoder->cfhddata.FrameHDynCenter - decoder->cfhddata.FrameHDynWidth*0.125)*(float)width);
		int holdend = (int)((decoder->cfhddata.FrameHDynCenter + decoder->cfhddata.FrameHDynWidth*0.125)*(float)width);
		float flatxstep;
		float modified_xstep_avg;
	    float bottomxstep;
	    float basexstepstart;
	    float basexstepend;
		float range;
#if MMXSUPPORTED //TODO DANREMOVE
		__m64 overflowprotect = _mm_set1_pi16(0x7fff-0x3fff);
#endif

		if(holdstart < 0) holdstart = 0, holdend = (int)((decoder->cfhddata.FrameHDynWidth*0.5)*(float)width);
		if(holdend > width) holdend = width, holdstart = (int)((1.0 - decoder->cfhddata.FrameHDynWidth*0.5)*(float)width);

		range = (float)(holdend - holdstart);

		flatxstep = xstep-z*0.5f*xstep;
		modified_xstep_avg = (xstep * (float)width - range * flatxstep) / ((float)width - range);
	    bottomxstep = modified_xstep_avg - (flatxstep - modified_xstep_avg);

		if(holdstart == (width-holdend))
		{
			basexstepstart = bottomxstep;
			basexstepend = bottomxstep;
		}
		else if(holdstart < (width-holdend))
		{
			float a = (float)holdstart / (float)(width-holdend);
			float startavg = a * modified_xstep_avg + (1.0f - a) * flatxstep;
			float endavg = (modified_xstep_avg * ((float)width-range) - startavg * (float)holdstart) / (float)(width-holdend);

			basexstepstart = startavg - (flatxstep - startavg);
			basexstepend = endavg - (flatxstep - endavg);

		}
		else
		{
			float a = (float)(width-holdend) / (float)holdstart;
			float endavg = a * modified_xstep_avg + (1.0f - a) * flatxstep;
			float startavg = (modified_xstep_avg * ((float)width-range) - endavg * (float)(width-holdend)) / (float)holdstart;

			basexstepstart = startavg - (flatxstep - startavg);
			basexstepend = endavg - (flatxstep - endavg);

		}


		if(decoder->StereoBufferFormat == DECODED_FORMAT_WP13)
		{
			float fxpos = xbase;

			for(x=0;x<width; x++) //RGB
			{
				int gains = 0;
				int xp, rmdr;

				if(z != 0.0)
				{
					if(x<holdstart)
					{
						fxpos += basexstepstart*((float)(holdstart-x)/(float)holdstart) + flatxstep*((float)x/(float)holdstart);
					}
					else if(x>holdend)
 					{
						int diff = width - x;
						int range = width - holdend;
						fxpos += basexstepend*((float)(range-diff)/(float)range) + flatxstep*((float)(diff)/(float)range);
					}
					else
					{
						fxpos += flatxstep;
					}

					xp = (int)(fxpos * 65536.0f*(float)width);
					rmdr = 63-((xp>>10) & 63);
					xp >>= 16;
				}
				else
				{
					xp = ixpos>>16;
					rmdr = 63-((ixpos>>10) & 63);
					ixpos += ixstep;
				}

				xp -= 1;// was -2 causing a right shift //DAN20100225
#if MMXSUPPORTED //TODO DANREMOVE
				if(xp>4 && xp<width-4 && xx < (width-1)*3) //We need 3 values for RGB< yet we write 4, so the last pixel can't be done with MMX
				{
					__m64 *src64;
					__m64 *dst64;
					__m64 sumx16;
					__m64 rgbx16;
					__m64 gain16;
					int linepos = (xp-1)*3;

					src64 = (__m64 *)&sscanline[linepos];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr]); //15-bit
					sumx16 = _mm_mulhi_pi16(rgbx16, gain16); //13*15-bit

					src64 = (__m64 *)&sscanline[linepos+3];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+64]); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //13*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					src64 = (__m64 *)&sscanline[linepos+6];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+128]); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //13*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					src64 = (__m64 *)&sscanline[linepos+9];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+192]); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //13*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					sumx16 = _mm_adds_pi16(sumx16, overflowprotect);
					sumx16 = _mm_subs_pu16(sumx16, overflowprotect);

					sumx16 = _mm_slli_pi16(sumx16, 1);

					dst64 = (__m64 *)&RGB48[xx];
					*dst64 = sumx16;
				}
				else
#endif
				{
					int i,r=0,g=0,b=0;

					for(i=0; i<4; i++)
					{
						if(xp<=0 || xp>= width)
						{
							gains += lanczos[rmdr]>>1;
						}
						else
						{
							gains += lanczos[rmdr]>>1;
							r += (gains * sscanline[xp*3]);
							g += (gains * sscanline[xp*3+1]);
							b += (gains * sscanline[xp*3+2]);
							gains = 0;
						}

						xp++;
						rmdr+=64;
					}
					r >>= 14;
					g >>= 14;
					b >>= 14;
					if(r<0) r=0; else if(r>65535) r=65535;
					if(g<0) g=0; else if(g>65535) g=65535;
					if(b<0) b=0; else if(b>65535) b=65535;
					RGB48[xx] = r;
					RGB48[xx+1] = g;
					RGB48[xx+2] = b;
				}
				xx+=3;
			}
		}
		else
		{	
			float fxpos = xbase;

			for(x=0;x<width; x++) //RGB
			{
				int gains = 0;
				int xp, rmdr;

				if(z != 0.0)
				{
					if(x<holdstart)
					{
						fxpos += basexstepstart*((float)(holdstart-x)/(float)holdstart) + flatxstep*((float)x/(float)holdstart);
					}
					else if(x>holdend)
 					{
						int diff = width - x;
						int range = width - holdend;
						fxpos += basexstepend*((float)(range-diff)/(float)range) + flatxstep*((float)(diff)/(float)range);
					}
					else
					{
						fxpos += flatxstep;
					}

					xp = (int)(fxpos * 65536.0f*(float)width);
					rmdr = 63-((xp>>10) & 63);
					xp >>= 16;
				}
				else
				{
					xp = ixpos>>16;
					rmdr = 63-((ixpos>>10) & 63);
					ixpos += ixstep;
				}

				xp -= 1; // was -2 causing a right shift //DAN20100225
#if MMXSUPPORTED //TODO DANREMOVE
				if(xp>4 && xp<width-4)
				{
					__m64 *src64;
					__m64 *dst64;
					__m64 sumx16;
					__m64 rgbx16;
					__m64 gain16;
					int linepos = (xp-0)*3; //DAN20102602 -- fix left edge error.

					src64 = (__m64 *)&scanline[linepos];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr]); //15-bit
					rgbx16 = _mm_srli_pi16(rgbx16, 1); //15-bit
					sumx16 = _mm_mulhi_pi16(rgbx16, gain16); //15*15-bit

					src64 = (__m64 *)&scanline[linepos+3];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+64]); //15-bit
					rgbx16 = _mm_srli_pi16(rgbx16, 1); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //15*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					src64 = (__m64 *)&scanline[linepos+6];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+128]); //15-bit
					rgbx16 = _mm_srli_pi16(rgbx16, 1); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //15*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					src64 = (__m64 *)&scanline[linepos+9];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+192]); //15-bit
					rgbx16 = _mm_srli_pi16(rgbx16, 1); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //15*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					sumx16 = _mm_adds_pi16(sumx16, overflowprotect);
					sumx16 = _mm_subs_pu16(sumx16, overflowprotect);

					sumx16 = _mm_slli_pi16(sumx16, 2);

					dst64 = (__m64 *)&RGB48[xx];
					*dst64 = sumx16;
				}
				else
#endif
				{
					int i,r=0,g=0,b=0;

					for(i=0; i<4; i++)
					{
						if(xp<=0 || xp>= width)
						{
							gains += lanczos[rmdr]>>1;
						}
						else
						{
							gains += lanczos[rmdr]>>1;
							r += (gains * scanline[xp*3]);
							g += (gains * scanline[xp*3+1]);
							b += (gains * scanline[xp*3+2]);
							gains = 0;
						}

						xp++;
						rmdr+=64;
					}
					r >>= 14;
					g >>= 14;
					b >>= 14;
					if(r<0) r=0; else if(r>65535) r=65535;
					if(g<0) g=0; else if(g>65535) g=65535;
					if(b<0) b=0; else if(b>65535) b=65535;
					RGB48[xx] = r;
					RGB48[xx+1] = g;
					RGB48[xx+2] = b;
				}
				xx+=3;
			}
		}
	}

#if MMXSUPPORTED //TODO DANREMOVE
	//_mm_empty();
#endif
}


/* ---- RGB48HoriShiftZoomFine_sse2 ---- */
void RGBA64HoriShiftZoom_sse2(DECODER *decoder, unsigned short *RGB48, unsigned short *buffer, int width, int height, int line, float hoffset, float roffset, float zoom, int flip, float frameTilt, int eye)
{
	float xposf,xstepf;
	int x;
	//int endofSSEline = 0;
	unsigned short *scanline = (unsigned short *)buffer;
	short *sscanline = (short *)buffer;
	int neg = 0;
	float offset = hoffset;

	if(flip)
	{
		unsigned short *ptrL = RGB48;
		unsigned short *ptrR = RGB48;
		ptrR += (width*4) - 4;
		for(x=0;x<width/2;x++)
		{
			int t;

			t = *ptrL;
			*ptrL++ = *ptrR;
			*ptrR++ = t;
			t = *ptrL;
			*ptrL++ = *ptrR;
			*ptrR++ = t;
			t = *ptrL;
			*ptrL++ = *ptrR;
			*ptrR++ = t;
			t = *ptrL;
			*ptrL++ = *ptrR;
			*ptrR++ = t;
			ptrR -= 4;
		}
	}


	if(eye > 0)
	{
		zoom *= 1.0f + frameTilt;
	}
	else
	{
		zoom /= 1.0f + frameTilt;
	}


	xposf = (float)width*(0.5f - 1.0f/(2.0f*zoom) - offset);
	xposf -= width * roffset * 0.5f;
	xposf += line * (width* roffset / ((float)height*zoom));

	if(xposf < 0.0)
		neg = 1;

	xstepf = 1.0f/zoom;


	memcpy(scanline, RGB48, width*4*2);
	{
		//unsigned short zeroline[3] = {0};
		int xx = 0;
		int ixpos = (int)(xposf * 65536.0f);
		int ixstep = (int)(xstepf * 65536.0f);
		float xbase = xposf / (float)width;
		float xstep = xstepf / (float)width;
		float z = (decoder->cfhddata.FrameHDynamic - 1.0f)*2.0f;
		int holdstart = width*5/10; // Use to specify a area of uniform stretch
		int holdend = width*5/10;
		float flatxstep = xstep-z*0.5f*xstep;
		float modified_xstep_avg = (xstep * (float)width - (float)(holdend - holdstart) * flatxstep) / (float)(width - (holdend - holdstart));
	    float bottomxstep = modified_xstep_avg - (flatxstep- modified_xstep_avg);
#if MMXSUPPORTED //TODO DANREMOVE
		__m64 overflowprotect = _mm_set1_pi16(0x7fff-0x3fff);
#endif

		if(bottomxstep < 0.0)
		{
			bottomxstep = 0.0;
			flatxstep = modified_xstep_avg + modified_xstep_avg;
		}
		if(flatxstep < 0.0)
		{
			flatxstep = 0.0;
			bottomxstep = modified_xstep_avg - (flatxstep- modified_xstep_avg);
		}

		if(decoder->StereoBufferFormat == DECODED_FORMAT_W13A)
		{
			float fxpos = xbase;

			for(x=0;x<width; x++) //RGB
			{
				int gains = 0;
				int xp, rmdr;

				if(z != 0.0)
				{
					if(x<holdstart)
					{
						fxpos += bottomxstep*((float)(holdstart-x)/(float)holdstart) + flatxstep*((float)x/(float)holdstart);
					}
					else if(x>holdend)
 					{
						int diff = width - x;
						int range = width - holdend;
						fxpos += bottomxstep*((float)(range-diff)/(float)range) + flatxstep*((float)(diff)/(float)range);
					}
					else
					{
						fxpos += flatxstep;
					}

					xp = (int)(fxpos * 65536.0f*(float)width);
					rmdr = 63-((xp>>10) & 63);
					xp >>= 16;
				}
				else
				{
					xp = ixpos>>16;
					rmdr = 63-((ixpos>>10) & 63);
					ixpos += ixstep;
				}

				xp -= 1;// was -2 causing a right shift //DAN20100225
#if MMXSUPPORTED //TODO DANREMOVE
				if(xp>4 && xp<width-4)
				{
					__m64 *src64;
					__m64 *dst64;
					__m64 sumx16;
					__m64 rgbx16;
					__m64 gain16;
					int linepos = (xp-1)*4;

					src64 = (__m64 *)&sscanline[linepos];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr]); //15-bit
					sumx16 = _mm_mulhi_pi16(rgbx16, gain16); //13*15-bit

					src64 = (__m64 *)&sscanline[linepos+4];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+64]); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //13*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					src64 = (__m64 *)&sscanline[linepos+8];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+128]); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //13*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					src64 = (__m64 *)&sscanline[linepos+12];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+192]); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //13*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					sumx16 = _mm_adds_pi16(sumx16, overflowprotect);
					sumx16 = _mm_subs_pu16(sumx16, overflowprotect);

					sumx16 = _mm_slli_pi16(sumx16, 1);

					dst64 = (__m64 *)&RGB48[xx];
					*dst64 = sumx16;
				}
				else
#endif
				{
					int i,r=0,g=0,b=0,a=0;

					for(i=0; i<4; i++)
					{
						if(xp<=0 || xp>= width)
						{
							gains += lanczos[rmdr]>>1;
						}
						else
						{
							gains += lanczos[rmdr]>>1;
							r += (gains * sscanline[xp*4]);
							g += (gains * sscanline[xp*4+1]);
							b += (gains * sscanline[xp*4+2]);
							a += (gains * sscanline[xp*4+3]);
							gains = 0;
						}

						xp++;
						rmdr+=64;
					}
					r >>= 14;
					g >>= 14;
					b >>= 14;
					a >>= 14;
					if(r<0) r=0; else if(r>65535) r=65535;
					if(g<0) g=0; else if(g>65535) g=65535;
					if(b<0) b=0; else if(b>65535) b=65535;
					if(a<0) a=0; else if(a>65535) a=65535;
					RGB48[xx] = r;
					RGB48[xx+1] = g;
					RGB48[xx+2] = b;
					RGB48[xx+3] = a;
				}
				xx+=4;
			}
		}
		else
		{	
			float fxpos = xbase;

			for(x=0;x<width; x++) //RGB
			{
				int gains = 0;
				int xp, rmdr;

				if(z != 0.0)
				{
					if(x<holdstart)
					{
						fxpos += bottomxstep*((float)(holdstart-x)/(float)holdstart) + flatxstep*((float)x/(float)holdstart);
					}
					else if(x>holdend)
 					{
						int diff = width - x;
						int range = width - holdend;
						fxpos += bottomxstep*((float)(range-diff)/(float)range) + flatxstep*((float)(diff)/(float)range);
					}
					else
					{
						fxpos += flatxstep;
					}

					xp = (int)(fxpos * 65536.0f*(float)width);
					rmdr = 63-((xp>>10) & 63);
					xp >>= 16;
				}
				else
				{
					xp = ixpos>>16;
					rmdr = 63-((ixpos>>10) & 63);
					ixpos += ixstep;
				}

				xp -= 1; // was -2 causing a right shift //DAN20100225
#if MMXSUPPORTED //TODO DANREMOVE
				if(xp>4 && xp<width-4)
				{
					__m64 *src64;
					__m64 *dst64;
					__m64 sumx16;
					__m64 rgbx16;
					__m64 gain16;
					int linepos = (xp-0)*4; //DAN20102602 -- fix left edge error.

					src64 = (__m64 *)&scanline[linepos];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr]); //15-bit
					rgbx16 = _mm_srli_pi16(rgbx16, 1); //15-bit
					sumx16 = _mm_mulhi_pi16(rgbx16, gain16); //15*15-bit

					src64 = (__m64 *)&scanline[linepos+4];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+64]); //15-bit
					rgbx16 = _mm_srli_pi16(rgbx16, 1); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //15*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					src64 = (__m64 *)&scanline[linepos+8];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+128]); //15-bit
					rgbx16 = _mm_srli_pi16(rgbx16, 1); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //15*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					src64 = (__m64 *)&scanline[linepos+12];
					rgbx16 = *src64;
					gain16 = _mm_set1_pi16(lanczos[rmdr+192]); //15-bit
					rgbx16 = _mm_srli_pi16(rgbx16, 1); //15-bit
					rgbx16 = _mm_mulhi_pi16(rgbx16, gain16); //15*15-bit
					sumx16 = _mm_adds_pi16(sumx16, rgbx16);

					sumx16 = _mm_adds_pi16(sumx16, overflowprotect);
					sumx16 = _mm_subs_pu16(sumx16, overflowprotect);

					sumx16 = _mm_slli_pi16(sumx16, 2);

					dst64 = (__m64 *)&RGB48[xx];
					*dst64 = sumx16;
				}
				else
#endif
				{
					int i,r=0,g=0,b=0,a=0;

					for(i=0; i<4; i++)
					{
						if(xp<=0 || xp>= width)
						{
							gains += lanczos[rmdr]>>1;
						}
						else
						{
							gains += lanczos[rmdr]>>1;
							r += (gains * scanline[xp*4]);
							g += (gains * scanline[xp*4+1]);
							b += (gains * scanline[xp*4+2]);
							a += (gains * scanline[xp*4+3]);
							gains = 0;
						}

						xp++;
						rmdr+=64;
					}
					r >>= 14;
					g >>= 14;
					b >>= 14;
					a >>= 14;
					if(r<0) r=0; else if(r>65535) r=65535;
					if(g<0) g=0; else if(g>65535) g=65535;
					if(b<0) b=0; else if(b>65535) b=65535;
					if(a<0) a=0; else if(a>65535) a=65535;
					RGB48[xx] = r;
					RGB48[xx+1] = g;
					RGB48[xx+2] = b;
					RGB48[xx+3] = a;
				}
				xx+=4;
			}
		}
	}

#if MMXSUPPORTED //TODO DANREMOVE
	//_mm_empty();
#endif
}


/* ---- RGB48HoriShift_sse2 ---- */
void RGB48HoriShift_sse2(DECODER *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offset, int flip)
{
	float xposf,remainf;
	int xposi,tablepos,x;
	int gainA,gainB,gainC,gainD;
	//int endofSSEline = 0;
	unsigned short *scanline = (unsigned short *)buffer;
	int neg = 0,shift = 0;

	__m128i l1,l2,l3,gA,gB,gC,gD,o128,t1,t2;
	__m128i *line128, *outline128;

	if(flip)
	{
		unsigned short *ptrL = RGB48;
		unsigned short *ptrR = RGB48;
		ptrR += (width*3) - 3;
		for(x=0;x<width/2;x++)
		{
			int t1,t2,t3;

			t1 = ptrL[0];
			ptrL[0] = ptrR[0];
			ptrR[0] = t1;
			t2 = ptrL[1];
			ptrL[1] = ptrR[1];
			ptrR[1] = t2;
			t3 = ptrL[2];
			ptrL[2] = ptrR[2];
			ptrR[2] = t3;
			ptrL += 3;
			ptrR -= 3;
		}
	}

	if(offset < 0.0)
		neg = 1;

	xposf = width * offset;
	xposi = (int)floorf(xposf);

	remainf = xposf - (float)xposi;
	tablepos = (int)(remainf*(float)SUBPIXEL);

	xposi = abs(xposi);

	if(xposi==0 && tablepos == 0)
		return; // no move required

	gainA = gains[tablepos][0];
	gainB = gains[tablepos][1];
	gainC = gains[tablepos][2];
	gainD = gains[tablepos][3];


	if(neg == 0)
	{
		unsigned short *ptr = scanline;
		int nwidth = width-xposi+16;
		if(nwidth > width)
			nwidth = width;

		for(x=0;x<xposi+2;x++)
		{
			*ptr++ = 0;//r
			*ptr++ = 0;//g
			*ptr++ = 0;//b
		}

		memcpy(ptr, RGB48, (nwidth)*3*2);
		ptr += (nwidth)*3;
		for(x=0;x<16;x++)
		{
			*ptr++ = 0;//r
			*ptr++ = 0;//g
			*ptr++ = 0;//b
		}
	}
	else
	{
		unsigned short *ptr = scanline;

		for(x=0;x<2;x++)
		{
			if(x+xposi-2>=0)
			{
				*ptr++ = RGB48[(x+xposi-2)*3];//r
				*ptr++ = RGB48[(x+xposi-2)*3+1];//g
				*ptr++ = RGB48[(x+xposi-2)*3+2];//b
			}
			else
			{
				*ptr++ = 0;//r
				*ptr++ = 0;//g
				*ptr++ = 0;//b
			}
		}

		memcpy(ptr, &RGB48[xposi*3], (width-xposi)*3*2);
		ptr += (width-xposi)*3;
		for(x=0;x<xposi+16;x++)
		{
			*ptr++ = 0;//r
			*ptr++ = 0;//g
			*ptr++ = 0;//b
		}
	}

	gA = _mm_set1_epi16(gainA);
	gB = _mm_set1_epi16(gainB);
	gC = _mm_set1_epi16(gainC);
	gD = _mm_set1_epi16(gainD);

	line128 = (__m128i *)&scanline[0];
	//outline128 = line128;
	outline128 = (__m128i *)&RGB48[0];

	//l1 = load128;//r1,g1,b1,r2,g2,b2,r3,g3,
	//l2 = load128;//b3,r4,g4,b4,r5,g5,b5,r6
	//l3 = load128;//g6,b6,r7,g7,b7,r8,g8,b8


	if(decoder->StereoBufferFormat == DECODED_FORMAT_WP13)
	{
		l1 =  _mm_loadu_si128(line128++);
		l2 =  _mm_loadu_si128(line128++);
		l3 =  _mm_loadu_si128(line128++);

		shift = 0;
	}
	else
	{
		l1 =  _mm_loadu_si128(line128++);
		l1 = _mm_srli_epi16(l1,3); //13-bit unsigned
		l2 =  _mm_loadu_si128(line128++);
		l2 = _mm_srli_epi16(l2,3); //13-bit unsigned
		l3 =  _mm_loadu_si128(line128++);
		l3 = _mm_srli_epi16(l3,3); //13-bit unsigned

		shift = 3;
	}



	for(x=0;x<width*3; x+=8)
	{
		//o=l1* gainA
		o128 = _mm_mulhi_epi16(l1, gA);

		//t1 = l1<<3*16	//t1 = r2,g2,b2,r3,g3, 0 0 0
		//t2 = l2>>16*5	//t2 = 0  0  0  0  0  b3,r4,g4
		//t1 += t2;		//t1 = r2,g2,b2,r3,g3,b3,r4,g4
		//l1 = t1			//l1 = r2,g2,b2,r3,g3,b3,r4,g4
		//t1 *= gainB
		//o  += t1
		t1 = _mm_srli_si128(l1,3*2);
		t2 = _mm_slli_si128(l2,5*2);
		t1 = _mm_adds_epi16(t1,t2);
		l1 = t1;
		t1 = _mm_mulhi_epi16(t1, gB);
		o128 = _mm_adds_epi16(o128,t1);


		//t1 = l1<<3*16	//t1 = r3,g3,b3,r4,g4 0  0  0
		//t2 = l2<<3*16;	//t2 = b4,r5,g5,b5,r6 0  0  0
		//t2 >>= 5*16;	//t2 = 0  0  0  0  0  b4,r5,g5
		//t1 += t2		//t1 = r3,g3,b3,r4,g4,b4,r5,g5
		//l1 = t1			//l1 = r3,g3,b3,r4,g4,b4,r5,g5
		//t1 *= gainC
		//o  += t1
		t1 = _mm_srli_si128(l1,3*2);
		t2 = _mm_srli_si128(l2,3*2);
		t2 = _mm_slli_si128(t2,5*2);
		t1 = _mm_adds_epi16(t1,t2);
		l1 = t1;
		t1 = _mm_mulhi_epi16(t1, gC);
		o128 = _mm_adds_epi16(o128,t1);


		//t1 = l1<<3*16	//t1 = r4,g4,b4,r5,g5 0  0  0
		//t2 = l2<<6*16	//t2 = b5,r6 0  0  0  0  0  0
		//t2 >>= 5 * 16;	//t2 = 0  0  0  0  0  b5,r6 0
		//t1 += t2		//t1 = r4,g4,b4,r5,g5,b5,r6, 0
		//t2 = l3>>7*16	//t2 = 0  0  0  0  0  0  0  g6
		//t1 += t2		//t1 = r4,g4,b4,r5,g5,b5,r6,g6
		//t1 *= gainD
		//o  += t1
		t1 = _mm_srli_si128(l1,3*2);
		t2 = _mm_srli_si128(l2,6*2);
		t2 = _mm_slli_si128(t2,5*2);
		t1 = _mm_adds_epi16(t1,t2);
		t2 = _mm_slli_si128(l3,7*2);
		t1 = _mm_adds_epi16(t1,t2);
		t1 = _mm_mulhi_epi16(t1, gD);
		o128 = _mm_adds_epi16(o128,t1);

		l1 = l2;
		l2 = l3;
		l3 = _mm_loadu_si128(line128++);

		if(shift)
		{
			l3 = _mm_srli_epi16(l3,3); //13-bit unsigned

			o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
			o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
			o128 = _mm_slli_epi16(o128,4);
		}
		else
		{
			// upper limit to 32767
			o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
			o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
			o128 = _mm_slli_epi16(o128,1);
		}
		_mm_storeu_si128(outline128++, o128);

	}
}


/* ---- RGBA64HoriShift_sse2 ---- */
void RGBA64HoriShift_sse2(DECODER *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offset, int flip)
{
	float xposf,remainf;
	int xposi,tablepos,x;
	int gainA,gainB,gainC,gainD;
	//int endofSSEline = 0;
	unsigned short *scanline = (unsigned short *)buffer;
	int neg = 0,shift = 0;

	__m128i l1,l2,l3,gA,gB,gC,gD,o128,t1,t2;
	__m128i *line128, *outline128;

	if(flip)
	{
		unsigned short *ptrL = RGB48;
		unsigned short *ptrR = RGB48;
		ptrR += (width*4) - 4;
		for(x=0;x<width/2;x++)
		{
			int t1,t2,t3,t4;

			t1 = ptrL[0];
			ptrL[0] = ptrR[0];
			ptrR[0] = t1;
			t2 = ptrL[1];
			ptrL[1] = ptrR[1];
			ptrR[1] = t2;
			t3 = ptrL[2];
			ptrL[2] = ptrR[2];
			ptrR[2] = t3;
			t4 = ptrL[2];
			ptrL[3] = ptrR[3];
			ptrR[3] = t4;
			ptrL += 4;
			ptrR -= 4;
		}
	}

	if(offset < 0.0)
		neg = 1;

	xposf = width * offset;
	xposi = (int)floorf(xposf);

	remainf = xposf - (float)xposi;
	tablepos = (int)(remainf*(float)SUBPIXEL);

	xposi = abs(xposi);

	if(xposi==0 && tablepos == 0)
		return; // no move required

	gainA = gains[tablepos][0];
	gainB = gains[tablepos][1];
	gainC = gains[tablepos][2];
	gainD = gains[tablepos][3];


	if(neg == 0)
	{
		unsigned short *ptr = scanline;
		int nwidth = width-xposi+16;
		if(nwidth > width)
			nwidth = width;

		for(x=0;x<xposi+2;x++)
		{
			*ptr++ = 0;//r
			*ptr++ = 0;//g
			*ptr++ = 0;//b
			*ptr++ = 0;//a
		}

		memcpy(ptr, RGB48, (nwidth)*4*2);
		ptr += (nwidth)*4;
		for(x=0;x<16;x++)
		{
			*ptr++ = 0;//r
			*ptr++ = 0;//g
			*ptr++ = 0;//b
			*ptr++ = 0;//a
		}
	}
	else
	{
		unsigned short *ptr = scanline;

		for(x=0;x<2;x++)
		{
			if(x+xposi-2>=0)
			{
				*ptr++ = RGB48[(x+xposi-2)*4];//r
				*ptr++ = RGB48[(x+xposi-2)*4+1];//g
				*ptr++ = RGB48[(x+xposi-2)*4+2];//b
				*ptr++ = RGB48[(x+xposi-2)*4+3];//a
			}
			else
			{
				*ptr++ = 0;//r
				*ptr++ = 0;//g
				*ptr++ = 0;//b
				*ptr++ = 0;//a
			}
		}

		memcpy(ptr, &RGB48[xposi*4], (width-xposi)*4*2);
		ptr += (width-xposi)*4;
		for(x=0;x<xposi+16;x++)
		{
			*ptr++ = 0;//r
			*ptr++ = 0;//g
			*ptr++ = 0;//b
			*ptr++ = 0;//a
		}
	}

	gA = _mm_set1_epi16(gainA);
	gB = _mm_set1_epi16(gainB);
	gC = _mm_set1_epi16(gainC);
	gD = _mm_set1_epi16(gainD);

	line128 = (__m128i *)&scanline[0];
	//outline128 = line128;
	outline128 = (__m128i *)&RGB48[0];

	//l1 = load128;//r1,g1,b1,a1,r2,g2,b2,a2,
	//l2 = load128;//r3,g3,b3,a3,r4,g4,b4,a4,
	//l3 = load128;//r5,g5,b5,a5,r6,g6,b6,a6,
	//l4 = load128;//r7,g7,b7,a7,r8,g8,b8,a8,


	if(decoder->StereoBufferFormat == DECODED_FORMAT_WP13 || decoder->StereoBufferFormat == DECODED_FORMAT_W13A)
	{
		l1 =  _mm_loadu_si128(line128++);
		l2 =  _mm_loadu_si128(line128++);
		l3 =  _mm_loadu_si128(line128++);

		shift = 0;
	}
	else
	{
		l1 =  _mm_loadu_si128(line128++);
		l1 = _mm_srli_epi16(l1,3); //13-bit unsigned
		l2 =  _mm_loadu_si128(line128++);
		l2 = _mm_srli_epi16(l2,3); //13-bit unsigned
		l3 =  _mm_loadu_si128(line128++);
		l3 = _mm_srli_epi16(l3,3); //13-bit unsigned

		shift = 3;
	}



	for(x=0;x<width*4; x+=8)
	{
		//o=l1* gainA
		o128 = _mm_mulhi_epi16(l1, gA);

		//t1 = l1<<4*16	//t1 = r2,g2,b2,a2,0, 0 0 0
		//t2 = l2>>4*16	//t2 = 0  0  0  0  r3,g3,b3,a4
		//t1 += t2;		//t1 = r2,g2,b2,a2,r3,g3,b3,a4
		//l1 = t1		//l1 = r2,g2,b2,a2,r3,g3,b3,a4
		//t1 *= gainB
		//o  += t1
		t1 = _mm_srli_si128(l1,4*2);
		t2 = _mm_slli_si128(l2,4*2);
		t1 = _mm_adds_epi16(t1,t2);
		l1 = t1;
		t1 = _mm_mulhi_epi16(t1, gB);
		o128 = _mm_adds_epi16(o128,t1);


		//t1 = l1<<4*16	//t1 = r3,g3,b3,a3, 0  0  0  0
		//t2 = l2<<4*16;//t2 = r4,g4,b4,a4, 0  0  0  0
		//t2 >>= 4*16;	//t2 = 0  0  0  0  r4,g4,b4,a4
		//t1 += t2		//t1 = r3,g3,b3,a4,r4,g4,b4,a4
		//l1 = t1		//l1 = r3,g3,b3,a4,r4,g4,b4,a4
		//t1 *= gainC
		//o  += t1
		t1 = _mm_srli_si128(l1,4*2);
		t2 = _mm_srli_si128(l2,4*2);
		t2 = _mm_slli_si128(t2,4*2);
		t1 = _mm_adds_epi16(t1,t2);
		l1 = t1;
		t1 = _mm_mulhi_epi16(t1, gC);
		o128 = _mm_adds_epi16(o128,t1);


		//t1 = l1<<4*16	//t1 = r4,g4,b4,a4,0  0  0  0
		//t2 = l3>>4*16	//t2 = 0 0  0  0   r5,g5,b5,a5
		//t1 += t2		//t1 = r4,g4,b4,a4,r5,g5,b5,a5
		//t1 *= gainD
		//o  += t1
		t1 = _mm_srli_si128(l1,4*2);
		t2 = _mm_slli_si128(l3,4*2);
		t1 = _mm_adds_epi16(t1,t2);
		t1 = _mm_mulhi_epi16(t1, gD);
		o128 = _mm_adds_epi16(o128,t1);

		l1 = l2;
		l2 = l3;
		l3 = _mm_loadu_si128(line128++);

		if(shift)
		{
			l3 = _mm_srli_epi16(l3,3); //13-bit unsigned

			o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
			o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
			o128 = _mm_slli_epi16(o128,4);
		}
		else
		{
			// upper limit to 32767
			o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
			o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
			o128 = _mm_slli_epi16(o128,1);
		}
		_mm_storeu_si128(outline128++, o128);

	}
}


/* ---- RGB48HoriShiftAnaglyph_sse2 ---- */
void RGB48HoriShiftAnaglyph_sse2(DECODER *decoder, unsigned short *RGB48, unsigned short *buffer, int width,
							float offsetR, float offsetG, float offsetB ,
							int flipR, int flipG, int flipB)
{
	float Rxposf,Rremainf;
	int Rxposi,Rtablepos;
	float Gxposf,Gremainf;
	int Gxposi,Gtablepos;
	float Bxposf,Bremainf;
	int Bxposi,Btablepos;
	int x;
	int RgainA,RgainB,RgainC,RgainD;
	int GgainA,GgainB,GgainC,GgainD;
	int BgainA,BgainB,BgainC,BgainD;
	//int endofSSEline = 0;
	unsigned short *scanline = (unsigned short *)buffer;
	int negR = 0;
	int negG = 0;
	int negB = 0;
	int shift = 0;

	__m128i l1,l2,l3,o128,t1,t2;
	__m128i *line128, *outline128;
	__m128i gA1,gB1,gC1,gD1,gA2,gB2,gC2,gD2,gA3,gB3,gC3,gD3;

	if(flipR)
	{
		unsigned short *ptrL = RGB48;
		unsigned short *ptrR = RGB48;
		ptrR += (width*3) - 3;
		for(x=0;x<width/2;x++)
		{
			int t;

			t = *ptrL;
			*ptrL = *ptrR;
			*ptrR = t;
			ptrL += 3;
			ptrR -= 3;
		}
	}

	if(flipG)
	{
		unsigned short *ptrL = &RGB48[1];
		unsigned short *ptrR = &RGB48[1];
		ptrR += (width*3) - 3;
		for(x=0;x<width/2;x++)
		{
			int t;

			t = *ptrL;
			*ptrL = *ptrR;
			*ptrR = t;
			ptrL += 3;
			ptrR -= 3;
		}
	}

	if(flipB)
	{
		unsigned short *ptrL = &RGB48[2];
		unsigned short *ptrR = &RGB48[2];
		ptrR += (width*3) - 3;
		for(x=0;x<width/2;x++)
		{
			int t;

			t = *ptrL;
			*ptrL = *ptrR;
			*ptrR = t;
			ptrL += 3;
			ptrR -= 3;
		}
	}

	if(offsetR < 0.0)
		negR = 1;
	if(offsetG < 0.0)
		negG = 1;
	if(offsetB < 0.0)
		negB = 1;

	Rxposf = width * offsetR;
	Rxposi = (int)floorf(Rxposf);
	Rremainf = Rxposf - (float)Rxposi;
	Rtablepos = (int)(Rremainf*(float)SUBPIXEL);

	Gxposf = width * offsetG;
	Gxposi = (int)floorf(Gxposf);
	Gremainf = Gxposf - (float)Gxposi;
	Gtablepos = (int)(Gremainf*(float)SUBPIXEL);

	Bxposf = width * offsetB;
	Bxposi = (int)floorf(Bxposf);
	Bremainf = Bxposf - (float)Bxposi;
	Btablepos = (int)(Bremainf*(float)SUBPIXEL);

	Rxposi = abs(Rxposi);
	Gxposi = abs(Gxposi);
	Bxposi = abs(Bxposi);

	if(Rxposi==0 && Rtablepos == 0)
		return; // no move required

	RgainA = gains[Rtablepos][0];
	RgainB = gains[Rtablepos][1];
	RgainC = gains[Rtablepos][2];
	RgainD = gains[Rtablepos][3];

	GgainA = gains[Gtablepos][0];
	GgainB = gains[Gtablepos][1];
	GgainC = gains[Gtablepos][2];
	GgainD = gains[Gtablepos][3];

	BgainA = gains[Btablepos][0];
	BgainB = gains[Btablepos][1];
	BgainC = gains[Btablepos][2];
	BgainD = gains[Btablepos][3];

	if(negR == 0)
	{
		unsigned short *ptr = scanline;
		int nwidth = width-Rxposi+16;
		if(nwidth > width)
			nwidth = width;

		for(x=0;x<Rxposi+2;x++)
		{
			*ptr++ = 0;//r
			ptr++;//g
			ptr++;//b
		}
		for(x=0;x<nwidth;x++)
		{
			*ptr++ = RGB48[x*3];//r
			ptr++;//g
			ptr++;//b
		}
		for(x=0;x<16;x++)
		{
			*ptr++ = 0;//r
			ptr++;//g
			ptr++;//b
		}
	}
	else
	{
		unsigned short *ptr = scanline;

		for(x=0;x<2;x++)
		{
			if(x+Rxposi-2>=0)
			{
				*ptr++ = RGB48[(x+Rxposi-2)*3];//r
				ptr++;//g
				ptr++;//b
			}
			else
			{
				*ptr++ = 0;//r
				ptr++;//g
				ptr++;//b
			}
		}

		//memcpy(ptr, &RGB48[xposi*3], (width-xposi)*3*2);
		//ptr += (width-xposi)*3;

		for(x=Rxposi;x<width;x++)
		{
			*ptr++ = RGB48[x*3];//r
			ptr++;//g
			ptr++;//b
		}
		for(x=0;x<Rxposi+16;x++)
		{
			*ptr++ = 0;//r
			ptr++;//g
			ptr++;//b
		}
	}


	if(negG == 0)
	{
		unsigned short *ptr = scanline;
		int nwidth = width-Gxposi+16;
		if(nwidth > width)
			nwidth = width;

		for(x=0;x<Gxposi+2;x++)
		{
			ptr++;//r
			*ptr++ = 0;//g
			ptr++;//b
		}
		for(x=0;x<nwidth;x++)
		{
			ptr++;//r
			*ptr++ = RGB48[x*3+1];//g
			ptr++;//b
		}
		for(x=0;x<16;x++)
		{
			ptr++;//r
			*ptr++ = 0;//g
			ptr++;//b
		}
	}
	else
	{
		unsigned short *ptr = scanline;

		for(x=0;x<2;x++)
		{
			if(x+Gxposi-2>=0)
			{
				ptr++;//r
				*ptr++ = RGB48[(x+Gxposi-2)*3+1];//g
				ptr++;//b
			}
			else
			{
				ptr++;//r
				*ptr++ = 0;//g
				ptr++;//b
			}
		}

		//memcpy(ptr, &RGB48[xposi*3], (width-xposi)*3*2);
		//ptr += (width-xposi)*3;

		for(x=Gxposi;x<width;x++)
		{
			ptr++;//r
			*ptr++ = RGB48[x*3+1];//g
			ptr++;//b
		}
		for(x=0;x<Gxposi+16;x++)
		{
			ptr++;//r
			*ptr++ = 0;//g
			ptr++;//b
		}
	}


	if(negB == 0)
	{
		unsigned short *ptr = scanline;
		int nwidth = width-Bxposi+16;
		if(nwidth > width)
			nwidth = width;

		for(x=0;x<Bxposi+2;x++)
		{
			ptr++;//r
			ptr++;//g
			*ptr++ = 0;//b
		}
		for(x=0;x<nwidth;x++)
		{
			ptr++;//r
			ptr++;//g
			*ptr++ = RGB48[x*3+2];//b
		}
		for(x=0;x<16;x++)
		{
			ptr++;//r
			ptr++;//g
			*ptr++ = 0;//b
		}
	}
	else
	{
		unsigned short *ptr = scanline;

		for(x=0;x<2;x++)
		{
			if(x+Bxposi-2>=0)
			{
				ptr++;//r
				ptr++;//g
				*ptr++ = RGB48[(x+Bxposi-2)*3+2];//b
			}
			else
			{
				ptr++;//r
				ptr++;//g
				*ptr++ = 0;//b
			}
		}

		//memcpy(ptr, &RGB48[xposi*3], (width-xposi)*3*2);
		//ptr += (width-xposi)*3;

		for(x=Bxposi;x<width;x++)
		{
			ptr++;//r
			ptr++;//g
			*ptr++ = RGB48[x*3+2];//b
		}
		for(x=0;x<Bxposi+16;x++)
		{
			ptr++;//r
			ptr++;//g
			*ptr++ = 0;//b
		}
	}


	gA1 = _mm_set_epi16(RgainA,GgainA,BgainA,RgainA,GgainA,BgainA,RgainA,GgainA);
	gA2 = _mm_set_epi16(BgainA,RgainA,GgainA,BgainA,RgainA,GgainA,BgainA,RgainA);
	gA3 = _mm_set_epi16(GgainA,BgainA,RgainA,GgainA,BgainA,RgainA,GgainA,BgainA);

	gB1 = _mm_set_epi16(RgainB,GgainB,BgainB,RgainB,GgainB,BgainB,RgainB,GgainB);
	gB2 = _mm_set_epi16(BgainB,RgainB,GgainB,BgainB,RgainB,GgainB,BgainB,RgainB);
	gB3 = _mm_set_epi16(GgainB,BgainB,RgainB,GgainB,BgainB,RgainB,GgainB,BgainB);

	gC1 = _mm_set_epi16(RgainC,GgainC,BgainC,RgainC,GgainC,BgainC,RgainC,GgainC);
	gC2 = _mm_set_epi16(BgainC,RgainC,GgainC,BgainC,RgainC,GgainC,BgainC,RgainC);
	gC3 = _mm_set_epi16(GgainC,BgainC,RgainC,GgainC,BgainC,RgainC,GgainC,BgainC);

	gD1 = _mm_set_epi16(RgainD,GgainD,BgainD,RgainD,GgainD,BgainD,RgainD,GgainD);
	gD2 = _mm_set_epi16(BgainD,RgainD,GgainD,BgainD,RgainD,GgainD,BgainD,RgainD);
	gD3 = _mm_set_epi16(GgainD,BgainD,RgainD,GgainD,BgainD,RgainD,GgainD,BgainD);

	line128 = (__m128i *)&scanline[0];
	//outline128 = line128;
	outline128 = (__m128i *)&RGB48[0];

	//l1 = load128;//r1,g1,b1,r2,g2,b2,r3,g3,
	//l2 = load128;//b3,r4,g4,b4,r5,g5,b5,r6
	//l3 = load128;//g6,b6,r7,g7,b7,r8,g8,b8
	if(decoder->StereoBufferFormat == DECODED_FORMAT_WP13)
	{
		l1 =  _mm_loadu_si128(line128++);
		l2 =  _mm_loadu_si128(line128++);
		l3 =  _mm_loadu_si128(line128++);

		shift = 0;
	}
	else
	{
		l1 =  _mm_loadu_si128(line128++);
		l1 = _mm_srli_epi16(l1,3); //13-bit unsigned
		l2 =  _mm_loadu_si128(line128++);
		l2 = _mm_srli_epi16(l2,3); //13-bit unsigned
		l3 =  _mm_loadu_si128(line128++);
		l3 = _mm_srli_epi16(l3,3); //13-bit unsigned

		shift = 3;
	}

	for(x=0;x<width*3; x+=8)
	{
		//o=l1* gainA
		o128 = _mm_mulhi_epi16(l1, gA1);

		//t1 = l1<<3*16	//t1 = r2,g2,b2,r3,g3, 0 0 0
		//t2 = l2>>16*5	//t2 = 0  0  0  0  0  b3,r4,g4
		//t1 += t2;		//t1 = r2,g2,b2,r3,g3,b3,r4,g4
		//l1 = t1			//l1 = r2,g2,b2,r3,g3,b3,r4,g4
		//t1 *= gainB
		//o  += t1
		t1 = _mm_srli_si128(l1,3*2);
		t2 = _mm_slli_si128(l2,5*2);
		t1 = _mm_adds_epi16(t1,t2);
		l1 = t1;
		t1 = _mm_mulhi_epi16(t1, gB1);
		o128 = _mm_adds_epi16(o128,t1);


		//t1 = l1<<3*16	//t1 = r3,g3,b3,r4,g4 0  0  0
		//t2 = l2<<3*16;	//t2 = b4,r5,g5,b5,r6 0  0  0
		//t2 >>= 5*16;	//t2 = 0  0  0  0  0  b4,r5,g5
		//t1 += t2		//t1 = r3,g3,b3,r4,g4,b4,r5,g5
		//l1 = t1			//l1 = r3,g3,b3,r4,g4,b4,r5,g5
		//t1 *= gainC
		//o  += t1
		t1 = _mm_srli_si128(l1,3*2);
		t2 = _mm_srli_si128(l2,3*2);
		t2 = _mm_slli_si128(t2,5*2);
		t1 = _mm_adds_epi16(t1,t2);
		l1 = t1;
		t1 = _mm_mulhi_epi16(t1, gC1);
		o128 = _mm_adds_epi16(o128,t1);


		//t1 = l1<<3*16	//t1 = r4,g4,b4,r5,g5 0  0  0
		//t2 = l2<<6*16	//t2 = b5,r6 0  0  0  0  0  0
		//t2 >>= 5 * 16;	//t2 = 0  0  0  0  0  b5,r6 0
		//t1 += t2		//t1 = r4,g4,b4,r5,g5,b5,r6, 0
		//t2 = l3>>7*16	//t2 = 0  0  0  0  0  0  0  g6
		//t1 += t2		//t1 = r4,g4,b4,r5,g5,b5,r6,g6
		//t1 *= gainD
		//o  += t1
		t1 = _mm_srli_si128(l1,3*2);
		t2 = _mm_srli_si128(l2,6*2);
		t2 = _mm_slli_si128(t2,5*2);
		t1 = _mm_adds_epi16(t1,t2);
		t2 = _mm_slli_si128(l3,7*2);
		t1 = _mm_adds_epi16(t1,t2);
		t1 = _mm_mulhi_epi16(t1, gD1);
		o128 = _mm_adds_epi16(o128,t1);


		t1 = gA1;
		gA1 = gA2;
		gA2 = gA3;
		gA3 = t1;

		t1 = gB1;
		gB1 = gB2;
		gB2 = gB3;
		gB3 = t1;

		t1 = gC1;
		gC1 = gC2;
		gC2 = gC3;
		gC3 = t1;

		t1 = gD1;
		gD1 = gD2;
		gD2 = gD3;
		gD3 = t1;


		l1 = l2;
		l2 = l3;
		l3 = _mm_loadu_si128(line128++);

		if(shift)
		{
			l3 = _mm_srli_epi16(l3,3); //13-bit unsigned

			o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
			o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x0fff));
			o128 = _mm_slli_epi16(o128,4);
		}
		else
		{
			// upper limit to 32767
			o128 = _mm_adds_epi16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
			o128 = _mm_subs_epu16(o128, _mm_set1_epi16(0x7fff - 0x3fff));
			o128 = _mm_slli_epi16(o128,1);
		}
		_mm_storeu_si128(outline128++, o128);

	}
}


/* ---- GhostBust_sse2 ---- */
void GhostBust_sse2(DECODER *decoder, unsigned short *sbaseL, unsigned short *sbaseR, int width, int ileakL, int ileakR)
{
	#if 1
	int x,RL,GL,BL,RR,GR,BR;
	int nRL,nGL,nBL;
	int nRR,nGR,nBR;
	int max = 1024*1024-1;
	unsigned short *sqrttable = decoder->sqrttable;
	ileakL>>=6;
	ileakR>>=6;

	if(sqrttable == NULL)
		return;

	for(x=0;x<width;x++)
	{
		RL = sbaseL[0]>>6;
		GL = sbaseL[1]>>6; //10-bit
		BL = sbaseL[2]>>6;
		RL*=RL;
		GL*=GL;	//20-bit
		BL*=BL;

		RR = sbaseR[0]>>6;
		GR = sbaseR[1]>>6; //10-bit
		BR = sbaseR[2]>>6;
		RR*=RR;
		GR*=GR;	//20-bit
		BR*=BR;

		nRL = RL*(1023-ileakL) + ileakL*max - RR*ileakL; //30-bit
		nGL = GL*(1023-ileakL) + ileakL*max - GR*ileakL;
		nBL = BL*(1023-ileakL) + ileakL*max - BR*ileakL;

		nRL >>= 10; //20-bit
		nGL >>= 10;
		nBL >>= 10;

		if(nRL>max) nRL=max; if(nRL<0) nRL=0;
		if(nGL>max) nGL=max; if(nGL<0) nGL=0;
		if(nBL>max) nBL=max; if(nBL<0) nBL=0;
		
		if(sqrttable[nRL] == 65535)
			sqrttable[nRL] = (int)sqrt(nRL);
		if(sqrttable[nGL] == 65535)
			sqrttable[nGL] = (int)sqrt(nGL);
		if(sqrttable[nBL] == 65535)
			sqrttable[nBL] = (int)sqrt(nBL);
		sbaseL[0] = sqrttable[nRL]<<6;
		sbaseL[1] = sqrttable[nGL]<<6;
		sbaseL[2] = sqrttable[nBL]<<6;
		sbaseL += 3;


		nRR = RR*(1023-ileakR) + ileakR*max - RL*ileakR; //30-bit
		nGR = GR*(1023-ileakR) + ileakR*max - GL*ileakR;
		nBR = BR*(1023-ileakR) + ileakR*max - BL*ileakR;

		nRR >>= 10; //20-bit
		nGR >>= 10;
		nBR >>= 10;

		if(nRR>max) nRR=max; if(nRR<0) nRR=0;
		if(nGR>max) nGR=max; if(nGR<0) nGR=0;
		if(nBR>max) nBR=max; if(nBR<0) nBR=0;

		if(sqrttable[nRR] == 65535)
			sqrttable[nRR] = (int)sqrt(nRR);
		if(sqrttable[nGR] == 65535)
			sqrttable[nGR] = (int)sqrt(nGR);
		if(sqrttable[nBR] == 65535)
			sqrttable[nBR] = (int)sqrt(nBR);
		sbaseR[0] = sqrttable[nRR]<<6;
		sbaseR[1] = sqrttable[nGR]<<6;
		sbaseR[2] = sqrttable[nBR]<<6;
		sbaseR += 3;

	}
#else // works and fast but has not image linearization, not as good
	__m128i *ptrL = (__m128i *)sbaseL;
	__m128i *ptrR = (__m128i *)sbaseR;

	__m128i t,L,R,nL,nR;

	int x,width8 = (width*3) & ~7;
	__m128i white_epi16 = _mm_set1_epi16(32767);
	__m128i leak_epi16 = _mm_set1_epi16(ileak>>1);
	__m128i oneNegLeak_epi16 = _mm_set1_epi16(32767-(ileak>>1));

	for(x=0;x<width8;x+=8)
	{
		L = _mm_load_si128(ptrL); 
		R = _mm_load_si128(ptrR); 

		L = _mm_srli_epi16(L,1); //15-bit
		R = _mm_srli_epi16(R,1); //15-bit

		nL = _mm_mulhi_epi16(L, oneNegLeak_epi16);
		t  = _mm_mulhi_epi16(white_epi16, leak_epi16);
		nL = _mm_adds_epi16(nL, t);
		t  = _mm_mulhi_epi16(R, leak_epi16);
		nL = _mm_subs_epu16(nL, t);

		nR = _mm_mulhi_epi16(R, oneNegLeak_epi16);
		t  = _mm_mulhi_epi16(white_epi16, leak_epi16);
		nR = _mm_adds_epi16(nR, t);
		t  = _mm_mulhi_epi16(L, leak_epi16);
		nR = _mm_subs_epu16(nR, t);

		L = _mm_slli_epi16(nL,2);
		R = _mm_slli_epi16(nR,2);
		
		_mm_store_si128(ptrL++, L);
		_mm_store_si128(ptrR++, R);
	}
#endif
}


/* ---- GhostBustRC_sse2 ---- */
void GhostBustRC_sse2(DECODER *decoder, unsigned short *sbase, int width, int ileakL, int ileakR)
{
#if 1
	int x,R,G,B;
	int nR,nG,nB;
	int max = 1024*1024-1;
	unsigned short *sqrttable = decoder->sqrttable;
	ileakL>>=6;
	ileakR>>=6;

	if(sqrttable == NULL)
		return;

	for(x=0;x<width;x++)
	{
		R = sbase[0]>>6;
		G = sbase[1]>>6; //10-bit
		B = sbase[2]>>6;
		R*=R;
		G*=G;	//20-bit
		B*=B;

		nR = R*(1023-ileakL) + ileakL*max - ((G+B)>>1)*ileakL; //30-bit
		nG = G*(1023-ileakR) + ileakR*max - R*ileakR;
		nB = B*(1023-ileakR) + ileakR*max - R*ileakR;

		nR >>= 10; //20-bit
		nG >>= 10;
		nB >>= 10;

		if(nR>max) nR=max; if(nR<0) nR=0;
		if(nG>max) nG=max; if(nG<0) nG=0;
		if(nB>max) nB=max; if(nB<0) nB=0;

		if(sqrttable[nR] == 65535)
			sqrttable[nR] = (int)sqrt(nR);
		if(sqrttable[nG] == 65535)
			sqrttable[nG] = (int)sqrt(nG);
		if(sqrttable[nB] == 65535)
			sqrttable[nB] = (int)sqrt(nB);
		sbase[0] = sqrttable[nR]<<6;
		sbase[1] = sqrttable[nG]<<6;
		sbase[2] = sqrttable[nB]<<6;
		sbase += 3;
	}

#elif 0
	int x;
	float R,G,B;
	float nR,nG,nB;
	float fleakL = (float)ileakL / 65535.0; 
	float fleakR = (float)ileakR / 65535.0; 
	
	for(x=0;x<width;x++)
	{
		R = sbase[0];
		G = sbase[1];
		B = sbase[2];
		R /= 65535.0;
		G /= 65535.0;
		B /= 65535.0;
		R *= R;
		G *= G;
		B *= B;

		nR = R*(1.0-fleakL) + fleakL - (G+B)*0.5*fleakL;
		nG = G*(1.0-fleakR) + fleakR - R*fleakR;
		nB = B*(1.0-fleakR) + fleakR - R*fleakR;

		if(nR<0) nR=0;
		if(nG<0) nG=0;
		if(nB<0) nB=0;

		nR = sqrt(nR);
		nG = sqrt(nG);
		nB = sqrt(nB);

		sbase[0] = nR * 65535.0;
		sbase[1] = nG * 65535.0;
		sbase[2] = nB * 65535.0;
		sbase += 3;
	}
#elif 0
	__m128i RGBRGB,rgb_epi32,RGB1,RGB2;
	__m128i zero_epi128 = _mm_setzero_si128();

	int x,width6 = (width*3) / 6 * 6;
	__m128 white_ps = _mm_set1_ps(1.0);
	__m128 mul_neg_leak_ps = _mm_set_ps(1.0 - ((float)ileakL/65536.0), 1.0 - ((float)ileakR/65536.0), 1.0 - ((float)ileakR/65536.0), 1.0 - ((float)ileakL/65536.0));
	__m128 leak_ps = _mm_set_ps((float)ileakL/65536.0, (float)ileakR/65536.0, (float)ileakR/65536.0, (float)ileakL/65536.0);
	__m128 scale_ps = _mm_set1_ps(65535.0);
	__m128 scalehalf_ps = _mm_set1_ps(32767.0);
	__m128 zero_ps = _mm_set1_ps(0.0);
	__m128 rgb_ps, alt_rgb_ps;
	__m128i sub_epi32;
	__m128 sub_ps;

	for(x=0;x<width6;x+=6) // two RGB pairs
	{
		int R,G,B;
		RGBRGB = _mm_loadu_si128((__m128i *)sbase); 

		R = _mm_extract_epi16(RGBRGB, 0);
		G = _mm_extract_epi16(RGBRGB, 1);
		B = _mm_extract_epi16(RGBRGB, 2);
		G+=B;
		G>>=1;

		sub_epi32 = _mm_set_epi32(G,R,R,G);
		sub_ps = _mm_cvtepi32_ps(sub_epi32); // range 0 to 65535.0
		sub_ps = _mm_div_ps(sub_ps, scale_ps); // range 0 to 1.0
		sub_ps = _mm_mul_ps(sub_ps, sub_ps); // square

		rgb_epi32 = _mm_unpacklo_epi16(RGBRGB, zero_epi128);
		rgb_ps = _mm_cvtepi32_ps(rgb_epi32); // range 0 to 65535.0
		rgb_ps = _mm_div_ps(rgb_ps, scale_ps); // range 0 to 1.0
		rgb_ps = _mm_mul_ps(rgb_ps, rgb_ps); // square
		rgb_ps = _mm_mul_ps(rgb_ps, mul_neg_leak_ps); // [R*(1.0-fleakL)] + fleakL - (G+B)*0.5*fleakL;
		rgb_ps = _mm_add_ps(rgb_ps, leak_ps); // R*(1.0-fleakL) [+ fleakL] - (G+B)*0.5*fleakL;
		sub_ps = _mm_mul_ps(sub_ps, leak_ps); // R*(1.0-fleakL) + fleakL - [(G+B)*0.5*fleakL;]
		rgb_ps = _mm_sub_ps(rgb_ps, sub_ps); // R*(1.0-fleakL) + fleakL] [- (G+B)*0.5*fleakL;]

		rgb_ps = _mm_max_ps(rgb_ps, zero_ps);	// if(x < 0) x= 0;
		rgb_ps = _mm_sqrt_ps(rgb_ps);			// sqrt()
		rgb_ps = _mm_mul_ps(rgb_ps, scalehalf_ps); // range 0 to 32767
		RGB1 = _mm_cvtps_epi32(rgb_ps);
		RGB1 = _mm_packs_epi32 (RGB1, zero_epi128);
		RGB1 = _mm_slli_si128(RGB1, 10);
		RGB1 = _mm_srli_si128(RGB1, 10);

		
		RGBRGB = _mm_srli_si128(RGBRGB, 6);

		R = _mm_extract_epi16(RGBRGB, 0);
		G = _mm_extract_epi16(RGBRGB, 1);
		B = _mm_extract_epi16(RGBRGB, 2);
		G+=B;
		G>>=1;

		sub_epi32 = _mm_set_epi32(G,R,R,G);
		sub_ps = _mm_cvtepi32_ps(sub_epi32); // range 0 to 65535.0
		sub_ps = _mm_div_ps(sub_ps, scale_ps); // range 0 to 1.0
		sub_ps = _mm_mul_ps(sub_ps, sub_ps); // square

		rgb_epi32 = _mm_unpacklo_epi16(RGBRGB, zero_epi128);
		rgb_ps = _mm_cvtepi32_ps(rgb_epi32); // range 0 to 65535.0
		rgb_ps = _mm_div_ps(rgb_ps, scale_ps); // range 0 to 1.0
		rgb_ps = _mm_mul_ps(rgb_ps, rgb_ps); // square
		rgb_ps = _mm_mul_ps(rgb_ps, mul_neg_leak_ps); // [R*(1.0-fleakL)] + fleakL - (G+B)*0.5*fleakL;
		rgb_ps = _mm_add_ps(rgb_ps, leak_ps); // R*(1.0-fleakL) [+ fleakL] - (G+B)*0.5*fleakL;
		sub_ps = _mm_mul_ps(sub_ps, leak_ps); // R*(1.0-fleakL) + fleakL - [(G+B)*0.5*fleakL;]
		rgb_ps = _mm_sub_ps(rgb_ps, sub_ps); // R*(1.0-fleakL) + fleakL] [- (G+B)*0.5*fleakL;]

		rgb_ps = _mm_max_ps(rgb_ps, zero_ps);	// if(x < 0) x= 0;
		rgb_ps = _mm_sqrt_ps(rgb_ps);			// sqrt()
		rgb_ps = _mm_mul_ps(rgb_ps, scalehalf_ps); // range 0 to 32767
		RGB2 = _mm_cvtps_epi32(rgb_ps);
		RGB2 = _mm_packs_epi32 (RGB2, zero_epi128);
		RGB2 = _mm_slli_si128(RGB2, 6);

		RGB1 = _mm_adds_epi16(RGB1, RGB2);
		RGB1 = _mm_slli_epi16(RGB1, 1);
		RGB1 = _mm_slli_si128(RGB1, 4);
		RGB1 = _mm_srli_si128(RGB1, 4);
		
		RGBRGB = _mm_srli_si128(RGBRGB, 6);
		RGBRGB = _mm_slli_si128(RGBRGB, 12);
		RGBRGB = _mm_adds_epi16(RGB1, RGBRGB);

		_mm_storeu_si128((__m128i *)sbase, RGBRGB);
		sbase += 6;
	}
#endif
}


/* ---- ProcessLine3D_sse2 ---- */
void ProcessLine3D_sse2(DECODER *decoder, uint8_t *buffer, int bufferremain, uint8_t *output, int pitch, uint8_t *source_buffer, int source_pitch, int channel_offset, int y, int blank)
{
	uint16_t *scratchline,*scratchline2,*scratchline3;
	uint16_t *sptr;
	uint16_t *srclineA,*srclineB;
	uint16_t *dstlineA,*dstlineB;
	int x,y2;
	int width = decoder->frame.width;
	int height = decoder->frame.height;
	int skip = 3;
	int sskip = 3;
	uint8_t *bptr1;
	uint8_t *bptr2;
	uint8_t *baseptr1;
	uint8_t *baseptr2;
	float windowMaskL = decoder->cfhddata.channel[0].FloatingWindowMaskL;
	float windowMaskR = decoder->cfhddata.channel[0].FloatingWindowMaskR;
	float frameTilt = decoder->cfhddata.channel[0].FrameTilt;
	float horizOffset = decoder->cfhddata.channel[1].HorizontalOffset;
	float horizOffsetR = decoder->cfhddata.channel[2].HorizontalOffset;
	float rotOffset = decoder->cfhddata.channel[1].RotationOffset;
	float rotOffsetR = decoder->cfhddata.channel[2].RotationOffset;
	float horizOffsetStep = 0;
	float horizOffsetStepR = 0;
	int flip1=0,flip2=0;
	int channel_flip = decoder->cfhddata.channel_flip;
	int source_pitch1 = source_pitch;
	int source_pitch2 = source_pitch;
	uint8_t *outputline = output+y*pitch;
	uint8_t *outputline2 = NULL;
	float horizOffsetBase;
	float rotOffsetBase;
	float horizOffsetBaseR;
	float rotOffsetBaseR;
	int formatdone = 0;
	float xmin = decoder->cfhddata.channel[0].FrameMask.topLftX;
	float xmax = decoder->cfhddata.channel[0].FrameMask.topRgtX;	
	//float ymin = decoder->cfhddata.channel[0].FrameMask.topLftY;
	float ymax = decoder->cfhddata.channel[0].FrameMask.botLftY;
	float zoom;
	float zoomR;
	float frameZoom1 = decoder->cfhddata.channel[1].FrameZoom;
	float frameZoom2 = decoder->cfhddata.channel[2].FrameZoom;
	float frameAutoZoom = decoder->cfhddata.channel[0].FrameAutoZoom;
	float frameDiffZoom1 = decoder->cfhddata.channel[1].FrameDiffZoom;
	float frameDiffZoom2 = decoder->cfhddata.channel[2].FrameDiffZoom;
	float frameHDynamic = decoder->cfhddata.FrameHDynamic;
	float frameHDynCenter = decoder->cfhddata.FrameHDynCenter;
	float frameHDynWidth = decoder->cfhddata.FrameHDynWidth;
	float frameHScale = decoder->cfhddata.FrameHScale;
	int alphachannel = 0;
	int whitepoint = 16;
	float blursharpenL = decoder->cfhddata.channel[1].user_blur_sharpen;
	float blursharpenR = decoder->cfhddata.channel[2].user_blur_sharpen;
	float vignette = decoder->cfhddata.channel[0].user_vignette_start;
	int flip_LR = 0;
	float vig_r1;
	float vig_r2;
	float vig_gain;

	if(blank) // blankline, no shifts required 
	{		
		windowMaskL = 0;
		windowMaskR = 0;
		frameTilt = 0;
		horizOffset = 0;
		horizOffsetR = 0;
		rotOffset = 0;
		rotOffsetR = 0;
		frameZoom1 = 1.0;
		frameZoom2 = 1.0;
		frameAutoZoom = 1.0;
		frameDiffZoom1 = 1.0;
		frameDiffZoom2 = 1.0;
		frameHScale = 1.0;
		frameHDynamic = 1.0;
		frameHDynCenter = 0.5;
		frameHDynWidth = 0.0;
	}

	if( decoder->StereoBufferFormat == DECODED_FORMAT_RG64 || 
		decoder->StereoBufferFormat == DECODED_FORMAT_W13A ||
		decoder->StereoBufferFormat == DECODED_FORMAT_RGB32)
	   alphachannel = 1;

	if(xmax == 0.0) xmax = 1.0;
	if(ymax == 0.0) ymax = 1.0;

	if(decoder->frame.resolution == DECODED_RESOLUTION_HALF_HORIZONTAL)
	{
		width *= 2;
	}

	if(decoder->source_channels < 2) // 2D
	{
		channel_flip &= 0x3;
		channel_flip |= channel_flip<<2;
		decoder->cfhddata.channel_flip = channel_flip;
	}

	if(!(decoder->cfhddata.process_path_flags & PROCESSING_COLORMATRIX) || 
		decoder->frame.resolution == DECODED_RESOLUTION_QUARTER || 
		decoder->frame.resolution == DECODED_RESOLUTION_LOWPASS_ONLY ||
		decoder->frame.resolution == DECODED_RESOLUTION_QUARTER_NODEBAYER_SCALED)
	{
		blursharpenL = 0.0;
		blursharpenR = 0.0;
	}

	if(!(decoder->cfhddata.process_path_flags & PROCESSING_ORIENTATION))
	{
		horizOffset = rotOffset = 0;
		horizOffsetR = rotOffsetR = 0;
		frameTilt = 0;
		frameAutoZoom = 1.0;
		frameDiffZoom1 = 1.0;
		frameDiffZoom2 = 1.0;
	}
	
	if(!(decoder->cfhddata.process_path_flags & PROCESSING_IMAGEFLIPS))
	{
		channel_flip = 0;
	}

	if(decoder->cfhddata.process_path_flags & PROCESSING_FRAMING)
	{
		horizOffset += decoder->cfhddata.FrameOffsetX;
		horizOffsetR -= decoder->cfhddata.FrameOffsetX;
		frameZoom1 += frameHScale - 1.0f;
		frameZoom2 += frameHScale - 1.0f;

		if(frameHDynamic != 1.0)
		{
			frameZoom1 += 0.00001f;
			frameZoom2 += 0.00001f;
		}

		if(vignette != 0.0)
		{
			float vig_diag = sqrtf(1.0f + ((float)decoder->frame.height / (float) decoder->frame.width) * ((float)decoder->frame.height / (float) decoder->frame.width));

			vig_r1 = (vignette+1.0f); 
			vig_r2 = (decoder->cfhddata.channel[0].user_vignette_end+1.0f);
			vig_gain = decoder->cfhddata.channel[0].user_vignette_gain;

			vig_r1 *= vig_diag;
			vig_r2 *= vig_diag;
		}
	}
	else
	{
		frameZoom1 = 1.0f;
		frameZoom2 = 1.0f;
		vignette = 0;
	}

	zoom = frameZoom1 * frameAutoZoom * frameDiffZoom1;
	if(frameDiffZoom2 != 0.0)
		zoomR = frameZoom2 * frameAutoZoom / frameDiffZoom2;
	else
		zoomR = 0.0;

	if(decoder->cfhddata.process_path_flags & PROCESSING_FRAMING)
	{
		if(decoder->cfhddata.InvertOffset)
		{
			rotOffset = -rotOffset;
			rotOffsetR = -rotOffsetR;

			rotOffset -= decoder->cfhddata.FrameOffsetR;
			rotOffsetR -= -decoder->cfhddata.FrameOffsetR;
		}
		else
		{
			rotOffset += decoder->cfhddata.FrameOffsetR;
			rotOffsetR += -decoder->cfhddata.FrameOffsetR;
		}
	}
	


	rotOffsetBase = rotOffset;
	horizOffsetBase = horizOffset;
	rotOffsetBaseR = rotOffsetR;
	horizOffsetBaseR = horizOffsetR;

	horizOffset -= rotOffset * 0.5f;
	horizOffsetStep = rotOffset / (float)height;
	horizOffsetR -= rotOffsetR * 0.5f;
	horizOffsetStepR = rotOffsetR / (float)height;

	horizOffset += horizOffsetStep * y;
	horizOffsetR += horizOffsetStepR * y;

	assert(bufferremain >= width * 8 * 2 * 2);

	baseptr1 = source_buffer;
	baseptr2 = source_buffer + channel_offset;

	if(channel_flip & 0xf)
	{
		if(channel_flip & 1)
		{
			flip1 = 1;
		}
		if(channel_flip & 4)
		{
			flip2 = 1;
		}
	}

	if(source_pitch1 < 0)
		flip_LR = 1;

	decoder->sharpen_flip = 0;
	if(channel_flip & 2) //ProcessLine3D
	{
		if(decoder->channel_blend_type == BLEND_NONE && decoder->channel_current == 1) // right channel only (stored in baseptr1)
		{
		}
		else
		{
			baseptr1 += source_pitch1*(height-1);
			source_pitch1 = -source_pitch1;
			decoder->sharpen_flip = 1;
		}
	}
	if(channel_flip & 8)
	{
		if(decoder->channel_blend_type == BLEND_NONE && decoder->channel_current == 1) // right channel only (stored in baseptr1)
		{
			baseptr1 += source_pitch1*(height-1);
			source_pitch1 = -source_pitch1;
			decoder->sharpen_flip = 1;
		}
		else
		{
			baseptr2 += source_pitch2*(height-1);
			source_pitch2 = -source_pitch2;
		}
	}

	bptr1 = baseptr1 + y*source_pitch1;
	bptr2 = baseptr2 + y*source_pitch2;
	
	y2 = y;
	if(decoder->channel_blend_type == BLEND_FREEVIEW) //FreeView
	{
		if(y2 < height/4)
		{
			blank = 1;
			y2 = 0;
		} 
		else
		{
			y2 -= height/4;
			y2 *= 2;

			if(y2 >= height-1)
			{
				blank = 1;
				y2 = height - 2;
			}
		}
		bptr1 = baseptr1 + y2*source_pitch1;
		bptr2 = baseptr2 + y2*source_pitch2;
	}

	srclineA = (uint16_t *)bptr1;
	srclineB = (uint16_t *)bptr2;

	scratchline = (uint16_t *)buffer;
	scratchline2 = (uint16_t *)(buffer + width * 6 + width) /* as we pad the line */ ;;
	scratchline3 = (uint16_t *)(buffer + width * 6*2 + width*2) /* as we pad the line */ ;

	if(alphachannel)
	{
		scratchline = (uint16_t *)buffer;
		scratchline2 = (uint16_t *)(buffer + width * 8 + width) /* as we pad the line */ ;;
		scratchline3 = (uint16_t *)(buffer + width * 8*2 + width*2) /* as we pad the line */ ;
	}

	dstlineA = sptr = scratchline;
	dstlineB = scratchline3;


	switch(decoder->StereoBufferFormat)
	{
	case DECODED_FORMAT_RG64:
		whitepoint = 16;
		skip = 8;
		sskip = 4;
		break;
	case DECODED_FORMAT_W13A:
		whitepoint = 13;
		skip = 8;
		sskip = 4;
		break;
	case DECODED_FORMAT_WP13:
		whitepoint = 13;
		skip = 6;
		sskip = 3;
		break;
	case DECODED_FORMAT_RG48:
		skip = 6;
		sskip = 3;
		break;
	case DECODED_FORMAT_RGB32:
		skip = 4;
		break;
	case DECODED_FORMAT_RGB24:
		skip = 3;
		break;
	case DECODED_FORMAT_YUYV:
		skip = 2;
		break;
	}

	if(blank)
	{
		if(srclineA)
			memset(srclineA, 0, width*skip);
		if(srclineB && decoder->channel_decodes > 1)
			memset(srclineB, 0, width*skip);
	}

	

	if(blursharpenL != 0.0 || blursharpenR != 0.0)
	{
		if(decoder->channel_blend_type == BLEND_FREEVIEW || 
			decoder->channel_blend_type == BLEND_STACKED_ANAMORPHIC ||
			decoder->channel_blend_type == BLEND_LINE_INTERLEAVED
			)
		{
			decoder->doVerticalFilter = 0;
		}
		else
		{
			decoder->doVerticalFilter = 1;
		}
	}

	{
		switch(decoder->channel_blend_type)
		{
		case BLEND_FREEVIEW:
		case BLEND_SIDEBYSIDE_ANAMORPHIC: //side by side
			if(!blank)
			{
				if(decoder->frame.resolution == DECODED_RESOLUTION_HALF_HORIZONTAL || decoder->frame.resolution == DECODED_RESOLUTION_HALF_HORIZONTAL_DEBAYER)
				{
					dstlineA = srclineA;
					sptr = dstlineA;

					if(zoom != 1.0 || zoomR != 1.0 || horizOffsetR || horizOffset || channel_flip || frameTilt)
					{
						if(!alphachannel)
						{
							if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
							{
								RGB48HoriShift(decoder, srclineA, scratchline2, width/2, -horizOffset, flip1);
								RGB48HoriShift(decoder, srclineB, scratchline2, width/2, horizOffsetR, flip2);
							}
							else
							{
								RGB48HoriShiftZoom(decoder, srclineA, scratchline2, width/2, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
								RGB48HoriShiftZoom(decoder, srclineB, scratchline2, width/2, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
							}
						}
						else
						{
							if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
							{
								RGBA64HoriShift(decoder, srclineA, scratchline2, width/2, -horizOffset, flip1);
								RGBA64HoriShift(decoder, srclineB, scratchline2, width/2, horizOffsetR, flip2);
							}
							else
							{
								RGBA64HoriShiftZoom(decoder, srclineA, scratchline2, width/2, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
								RGBA64HoriShiftZoom(decoder, srclineB, scratchline2, width/2, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
							}
						}
					}

					if(vignette != 0.0)
					{
						int cwidth= width/2;
						if(decoder->channel_blend_type == BLEND_SIDEBYSIDE_ANAMORPHIC)
							cwidth= width;

						FastVignetteInplaceWP13(decoder, width/2, cwidth, height, y, vig_r1, vig_r2, vig_gain,
							  (int16_t *)srclineA, decoder->frame.resolution, skip);
						FastVignetteInplaceWP13(decoder, width/2, cwidth, height, y, vig_r1, vig_r2, vig_gain,
							  (int16_t *)srclineB, decoder->frame.resolution, skip);
					}

					if(blursharpenL != 0.0) FastSharpeningBlurHinplaceWP13(width/2, (int16_t *)srclineA, blursharpenL, decoder->frame.resolution, skip);
					if(blursharpenR != 0.0) FastSharpeningBlurHinplaceWP13(width/2, (int16_t *)srclineB, blursharpenR, decoder->frame.resolution, skip);

					memcpy(dstlineA+sskip*(width/2), srclineB, width/2*sskip*2);
				}
				else
				{

					int16_t *ptr;
					int16_t *ptr1 = (int16_t *)srclineA;
					int16_t *ptr2 = (int16_t *)srclineB;

					if(!alphachannel)
					{
						if(zoom != 1.0 || zoomR != 1.0 || horizOffsetR || horizOffset || channel_flip || frameTilt)
						{					
							if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
							{
								RGB48HoriShift(decoder, srclineA, scratchline2, width, -horizOffset, flip1);
								RGB48HoriShift(decoder, srclineB, scratchline2, width, horizOffset, flip2);
							}
							else
							{
								RGB48HoriShiftZoom(decoder, srclineA, scratchline2, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
								RGB48HoriShiftZoom(decoder, srclineB, scratchline2, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
							}
						}
					}
					else
					{
						if(zoom != 1.0 || zoomR != 1.0 || horizOffsetR || horizOffset || channel_flip || frameTilt)
						{					
							if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
							{
								RGBA64HoriShift(decoder, srclineA, scratchline2, width, -horizOffset, flip1);
								RGBA64HoriShift(decoder, srclineB, scratchline2, width, horizOffset, flip2);
							}
							else
							{
								RGBA64HoriShiftZoom(decoder, srclineA, scratchline2, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
								RGBA64HoriShiftZoom(decoder, srclineB, scratchline2, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
							}
						}
					}
					
					if(vignette != 0.0)
					{
						int cwidth= width/2;
						if(decoder->channel_blend_type == BLEND_SIDEBYSIDE_ANAMORPHIC)
							cwidth= width;

						FastVignetteInplaceWP13(decoder, width, cwidth, height, y, vig_r1, vig_r2, vig_gain,
							  (int16_t *)srclineA, decoder->frame.resolution, skip);
						FastVignetteInplaceWP13(decoder, width, cwidth, height, y, vig_r1, vig_r2, vig_gain,
							  (int16_t *)srclineB, decoder->frame.resolution, skip);
					}
						
					if(blursharpenL != 0.0) FastSharpeningBlurHinplaceWP13(width, (int16_t *)srclineA, blursharpenL, decoder->frame.resolution, skip);
					if(blursharpenR != 0.0) FastSharpeningBlurHinplaceWP13(width, (int16_t *)srclineB, blursharpenR, decoder->frame.resolution, skip);

                    dstlineA = srclineA;
					ptr = (int16_t *)srclineA;
					for(x=0; x<width/2; x++)
					{
						*ptr++ = (ptr1[0]+ptr1[3])>>1;
						*ptr++ = (ptr1[1]+ptr1[4])>>1;
						*ptr++ = (ptr1[2]+ptr1[5])>>1 ;

						ptr1+=sskip*2;
					}
					for(; x<width; x++)
					{
						*ptr++ = (ptr2[0]+ptr2[3])>>1;
						*ptr++ = (ptr2[1]+ptr2[4])>>1;
						*ptr++ = (ptr2[2]+ptr2[5])>>1;

						ptr2+=sskip*2;
					}
				}


				if(windowMaskL || xmin)
				{
					float mask =  windowMaskL > xmin ? windowMaskL : xmin;
					RGB48WindowMask(decoder, dstlineA, width/2, 0, mask);

					if(windowMaskL < 0)
						RGB48WindowMask(decoder, dstlineA, width/2, 0, windowMaskL);

					if(xmin)
					{
						RGB48WindowMask(decoder, dstlineA, width/2, 1, xmin);
					}
				}		
				if(windowMaskR || (1.0-xmax))
				{
					float mask =  windowMaskR > (1.0f-xmax) ? windowMaskR : (1.0f-xmax);
					RGB48WindowMask(decoder, dstlineA+width*sskip/2, width/2, 1, mask);
					
					if(windowMaskR < 0)
						RGB48WindowMask(decoder, dstlineA+width*sskip/2, width/2, 1, windowMaskR);

					if(xmin)
					{
						RGB48WindowMask(decoder, dstlineA+width*sskip/2, width/2, 0, xmin);
					}
				}

				if(decoder->channel_swapped_flags & FLAG3D_GHOSTBUST)
				{
					if(decoder->ghost_bust_left || decoder->ghost_bust_right)
					{
						GhostBust(decoder, dstlineA, dstlineA+width*sskip/2, width/2, decoder->ghost_bust_left, decoder->ghost_bust_right);
					}
				}

				if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
				{
					memcpy(scratchline2+width*sskip/2, dstlineA, width*sskip*2/2);
					memcpy(dstlineA, dstlineA+width*sskip/2, width*sskip*2/2);
					memcpy(dstlineA+width*sskip/2, scratchline2+width*sskip/2, width*sskip*2/2);
				}
			}
			break;



		case BLEND_STACKED_ANAMORPHIC: //stacked
		case BLEND_LINE_INTERLEAVED: //fields
			if((y & 1) == 1) return;  

			if(!blank)
			{
				uint16_t *ptrA1 = (uint16_t *)srclineA;
				uint16_t *ptrA2 = (uint16_t *)srclineA + (source_pitch1>>1);
				uint16_t *ptrB1 = (uint16_t *)srclineB;
				uint16_t *ptrB2 = (uint16_t *)srclineB + (source_pitch2>>1);

				
				FastBlendWP13((short *)ptrA1, (short *)ptrA2, (short *)ptrA1/*output*/, width*skip);
				FastBlendWP13((short *)ptrB1, (short *)ptrB2, (short *)ptrB1/*output*/, width*skip);

				if(zoom != 1.0 || zoomR != 1.0 || horizOffset || horizOffsetR || channel_flip || frameTilt)
				{						
					if(!alphachannel)
					{
						if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
						{
							RGB48HoriShift(decoder, srclineA, scratchline2, width, -horizOffset, flip1);
							RGB48HoriShift(decoder, srclineB, scratchline2, width, horizOffsetR, flip2);
						}
						else
						{
							RGB48HoriShiftZoom(decoder, srclineA, scratchline2, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
							RGB48HoriShiftZoom(decoder, srclineB, scratchline2, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR,  flip2, frameTilt, 1);
						}
					}
					else
					{
						if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
						{
							RGBA64HoriShift(decoder, srclineA, scratchline2, width, -horizOffset, flip1);
							RGBA64HoriShift(decoder, srclineB, scratchline2, width, horizOffsetR, flip2);
						}
						else
						{
							RGBA64HoriShiftZoom(decoder, srclineA, scratchline2, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
							RGBA64HoriShiftZoom(decoder, srclineB, scratchline2, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR,  flip2, frameTilt, 1);
						}
					}
				}

				if(vignette != 0.0)
				{
					FastVignetteInplaceWP13(decoder, width, width, height, y, vig_r1, vig_r2, vig_gain,
						  (short *)srclineA, decoder->frame.resolution, skip);
					FastVignetteInplaceWP13(decoder, width, width, height, y, vig_r1, vig_r2, vig_gain,
						  (short *)srclineB, decoder->frame.resolution, skip);
				}

				if(blursharpenL != 0.0) FastSharpeningBlurHinplaceWP13(width, (short *)srclineA, blursharpenL, decoder->frame.resolution, skip);
				if(blursharpenR != 0.0) FastSharpeningBlurHinplaceWP13(width, (short *)srclineB, blursharpenR, decoder->frame.resolution, skip);

				
				if(windowMaskL || xmin)
				{
					float mask =  windowMaskL > xmin ? windowMaskL : xmin;
					RGB48WindowMask(decoder, srclineA, width, 0, mask);
						
					if(windowMaskL < 0)
						RGB48WindowMask(decoder, srclineA, width, 0, windowMaskL);
					
					if(xmin)
					{
						RGB48WindowMask(decoder, srclineA, width, 1, xmin);
					}
				}		
				if(windowMaskR || (1.0-xmax))
				{
					float mask =  windowMaskR > (1.0f-xmax) ? windowMaskR : (1.0f-xmax);
					RGB48WindowMask(decoder, srclineB, width, 1, mask);

					if(windowMaskR < 0)
						RGB48WindowMask(decoder, srclineB, width, 1, windowMaskR);

					if(xmin)
					{
						RGB48WindowMask(decoder, srclineB, width, 0, xmin);
					}
				}

				if(decoder->channel_swapped_flags & FLAG3D_GHOSTBUST)
				{
					if(decoder->ghost_bust_left || decoder->ghost_bust_right)
					{
						GhostBust(decoder, srclineA, srclineB, width, decoder->ghost_bust_left, decoder->ghost_bust_right);
					}
				}

				if(decoder->doVerticalFilter == 0)
				{
					if(decoder->channel_blend_type==BLEND_STACKED_ANAMORPHIC) //stacked
					{
						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							outputline2 = output+(y>>1)*pitch;
							outputline = output+((y>>1)+(height/2))*pitch;
						}
						else
						{
							outputline = output+(y>>1)*pitch;
							outputline2 = output+((y>>1)+(height/2))*pitch;
						}
					}
					else //fields
					{
						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							outputline = output+(y)*pitch;
							outputline2 = output+(y+1)*pitch;
						}
						else
						{
							outputline2 = output+(y)*pitch;
							outputline = output+(y+1)*pitch;
						}
					}
					
					if(flip_LR/*source_pitch1 < 0*/) // flip Left and Right
					{
						uint8_t *tmp = outputline2;
						outputline2 = outputline;
						outputline = tmp;
					}
				}
				else
				{
					if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
					{
						memcpy(scratchline2, srclineA, width*skip);
						memcpy(srclineA, srclineB, width*skip);
						memcpy(srclineB, scratchline2, width*skip);
					}
				}
			}
			break;


		case BLEND_ONION: //onion
		case BLEND_DIFFERENCE: //difference
		case BLEND_SPLITVIEW: //splitView
			if(!blank)
			{
				//dstlineA = source_buffer;
				//dstlineA += (source_pitch>>1) * y;
				sptr = dstlineA = srclineA;
				srclineA = (uint16_t *)bptr1;
				srclineB = (uint16_t *)bptr2;

				if(zoom != 1.0 || zoomR != 1.0 || horizOffset || horizOffsetR || channel_flip || frameTilt)
				{				
					if(!alphachannel)
					{
						if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
						{
							RGB48HoriShift(decoder, srclineA, scratchline2, width, -horizOffset, flip1);
							RGB48HoriShift(decoder, srclineB, scratchline2, width, horizOffsetR, flip2);
						}
						else
						{
							RGB48HoriShiftZoom(decoder, srclineA, scratchline2, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
							RGB48HoriShiftZoom(decoder, srclineB, scratchline2, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
						}
					}
					else
					{
						if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
						{
							RGBA64HoriShift(decoder, srclineA, scratchline2, width, -horizOffset, flip1);
							RGBA64HoriShift(decoder, srclineB, scratchline2, width, horizOffsetR, flip2);
						}
						else
						{
							RGBA64HoriShiftZoom(decoder, srclineA, scratchline2, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
							RGBA64HoriShiftZoom(decoder, srclineB, scratchline2, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
						}
					}
				}
				
				if(vignette != 0.0)
				{
					FastVignetteInplaceWP13(decoder, width, width, height, y, vig_r1, vig_r2, vig_gain,
						  (short *)srclineA, decoder->frame.resolution, skip);
					FastVignetteInplaceWP13(decoder, width, width, height, y, vig_r1, vig_r2, vig_gain,
						  (short *)srclineB, decoder->frame.resolution, skip);
				}

				if(blursharpenL != 0.0) FastSharpeningBlurHinplaceWP13(width, (short *)srclineA, blursharpenL, decoder->frame.resolution, skip);
				if(blursharpenR != 0.0) FastSharpeningBlurHinplaceWP13(width, (short *)srclineB, blursharpenR, decoder->frame.resolution, skip);

				if(windowMaskL || xmin)
				{
					float mask =  windowMaskL > xmin ? windowMaskL : xmin;
					RGB48WindowMask(decoder, srclineA, width, 0, mask);
					
					if(windowMaskL < 0)
						RGB48WindowMask(decoder, srclineA, width, 0, windowMaskL);

					if(xmin)
					{
						RGB48WindowMask(decoder, srclineA, width, 1, xmin);
					}
				}
				
				if(windowMaskR || (1.0-xmax))
				{
					float mask =  windowMaskR > (1.0f-xmax) ? windowMaskR : (1.0f-xmax);
					RGB48WindowMask(decoder, srclineB, width, 1, mask);

					if(windowMaskR < 0)
						RGB48WindowMask(decoder, srclineB, width, 1, windowMaskR);

					if(xmin)
					{
						RGB48WindowMask(decoder, srclineB, width, 0, xmin);
					}
				}

				x = 0;
				if(decoder->channel_blend_type == BLEND_SPLITVIEW) //split view
				{	
					int xsplit = width * (decoder->cfhddata.split_pos_xy & 0xff) / 255;
					for(x = xsplit*sskip; x<width*sskip; x++)
					{
						srclineA[x] = srclineB[x];
					}
				}
				else if(decoder->channel_blend_type == BLEND_ONION) //onion
				{
					FastBlendWP13((short *)srclineA, (short *)srclineB, (short *)dstlineA/*output*/, width*skip);
				}
				else if(decoder->channel_blend_type == BLEND_DIFFERENCE) //difference
				{
					int width8 = (width*sskip) & 0xfff8;
					__m128i mid_epi16;
					//int unaligned = ((int)sbase) & 15;
					//unaligned += ((int)in_rgb8) & 15;
					if(whitepoint == 13)
						mid_epi16 = _mm_set1_epi16(0x0fff);
					else
						mid_epi16 = _mm_set1_epi16(0x1fff);

					for(x=0; x<width8; x+=8)
					{
						__m128i rgb16A = _mm_load_si128((__m128i *)&srclineA[x]);
						__m128i rgb16B = _mm_load_si128((__m128i *)&srclineB[x]);

						// 0 to 0xffff
						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							rgb16A = _mm_subs_epi16(rgb16B, rgb16A); // -3fff to 3fff
						}
						else
						{
							rgb16A = _mm_subs_epi16(rgb16A, rgb16B);
						}
						rgb16A = _mm_adds_epi16(rgb16A, mid_epi16); // -0x1fff to 0x5fff , avg 0x1fff

						
						_mm_store_si128((__m128i *)&dstlineA[x], rgb16A);
					}
					for(; x<width*sskip; x++)
					{
						int val;

						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							val = (srclineB[x] - srclineA[x]) + 32768;
						}
						else
						{
							val = (srclineA[x] - srclineB[x]) + 32768;
						}
						if(val > 0x7fff) val = 0x7fff;
						if(val < 0) val = 0;
						dstlineA[x] = val;
					}
				}
			}
			break;

		case BLEND_ANAGLYPH_RC:
		case BLEND_ANAGLYPH_RC_BW:
		case BLEND_ANAGLYPH_AB:
		case BLEND_ANAGLYPH_AB_BW:
		case BLEND_ANAGLYPH_GM:
		case BLEND_ANAGLYPH_GM_BW:
		case BLEND_ANAGLYPH_DUBOIS: //Optimized
			{
				uint16_t *sptr1 = scratchline2;
				uint16_t *sptr2 = scratchline3;

				dstlineA = (uint16_t *)bptr1;
			//	dstlineA += (source_pitch>>1) * y;
				sptr = dstlineA;
				sptr1 = srclineA = (uint16_t *)bptr1;
				sptr2 = srclineB = (uint16_t *)bptr2;
			
				if(zoom != 1.0 || zoomR != 1.0 || horizOffset || horizOffsetR || channel_flip || frameTilt)
				{
					if(!alphachannel)
					{
						if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)			
						{
							RGB48HoriShift(decoder, srclineA, scratchline, width, -horizOffset, flip1);
							RGB48HoriShift(decoder, srclineB, scratchline, width, horizOffsetR, flip2);
						}
						else
						{
							RGB48HoriShiftZoom(decoder, srclineA, scratchline, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
							RGB48HoriShiftZoom(decoder, srclineB, scratchline, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
						}
					}
					else
					{
						if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)			
						{
							RGBA64HoriShift(decoder, scratchline2, scratchline, width, -horizOffset, flip1);
							RGBA64HoriShift(decoder, scratchline3, scratchline, width, horizOffsetR, flip2);
						}
						else
						{
							RGBA64HoriShiftZoom(decoder, scratchline2, scratchline, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
							RGBA64HoriShiftZoom(decoder, scratchline3, scratchline, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
						}
					}
				} 

				
				if(vignette != 0.0)
				{
					FastVignetteInplaceWP13(decoder, width, width, height, y, vig_r1, vig_r2, vig_gain,
						  (short *)srclineA, decoder->frame.resolution, skip);
					FastVignetteInplaceWP13(decoder, width, width, height, y, vig_r1, vig_r2, vig_gain,
						  (short *)srclineB, decoder->frame.resolution, skip);
				}

				if(blursharpenL != 0.0) FastSharpeningBlurHinplaceWP13(width, (short *)srclineA, blursharpenL, decoder->frame.resolution, skip);
				if(blursharpenR != 0.0) FastSharpeningBlurHinplaceWP13(width, (short *)srclineB, blursharpenR, decoder->frame.resolution, skip);

				if(decoder->channel_swapped_flags & FLAG3D_GHOSTBUST)
				{
					if(decoder->ghost_bust_left || decoder->ghost_bust_right)
					{
						GhostBust(decoder, srclineA, srclineB, width, decoder->ghost_bust_left, decoder->ghost_bust_right);
					}
				}

				if(windowMaskL || xmin)
				{
					float mask =  windowMaskL > xmin ? windowMaskL : xmin;
					RGB48WindowMask(decoder, srclineA, width, 0, mask);

					if(windowMaskL < 0)
						RGB48WindowMask(decoder, srclineA, width, 0, windowMaskL);

					if(xmin)
					{
						RGB48WindowMask(decoder, srclineA, width, 1, xmin);
					}
				}		
				if(windowMaskR || (1.0-xmax))
				{
					float mask =  windowMaskR > (1.0f-xmax) ? windowMaskR : (1.0f-xmax);
					RGB48WindowMask(decoder, srclineB, width, 1, mask);
					
					if(windowMaskR < 0)
						RGB48WindowMask(decoder, srclineB, width, 1, windowMaskR);

					if(xmin)
					{
						RGB48WindowMask(decoder, srclineB, width, 0, xmin);
					}
				}
				

				if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
				{
					uint16_t *tmp = srclineA;
					srclineA = srclineB;
					srclineB = tmp;
				}


				switch(decoder->channel_blend_type)
				{
				case BLEND_ANAGLYPH_RC:
					{
						int16_t *ptr1 = (int16_t *)srclineA;
						int16_t *ptr2 = (int16_t *)srclineB;

						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							for(x=0; x<width; x++)
							{						
								sptr[0] = ptr2[0];
								sptr[1] = ptr1[1];
								sptr[2] = ptr1[2];

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{						
								sptr[0] = ptr1[0];
								sptr[1] = ptr2[1];
								sptr[2] = ptr2[2];

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
					}
					break;
				case BLEND_ANAGLYPH_RC_BW:
					{
						int16_t *ptr1 = (int16_t *)srclineA;
						int16_t *ptr2 = (int16_t *)srclineB;

						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							for(x=0; x<width; x++)
							{						
								int y1 = (ptr1[0]*5+ptr1[1]*10+ptr1[2])>>4;
								int y2 = (ptr2[0]*5+ptr2[1]*10+ptr2[2])>>4;

								sptr[0] = y2;
								sptr[1] = y1;
								sptr[2] = y1;

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{						
								int y1 = (ptr1[0]*5+ptr1[1]*10+ptr1[2])>>4;
								int y2 = (ptr2[0]*5+ptr2[1]*10+ptr2[2])>>4;

								sptr[0] = y1;
								sptr[1] = y2;
								sptr[2] = y2;

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
					}
					break;

				case BLEND_ANAGLYPH_AB:
					{
						int16_t *ptr1 = (int16_t *)srclineA;
						int16_t *ptr2 = (int16_t *)srclineB;

						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							for(x=0; x<width; x++)
							{						
								sptr[0] = ptr2[0];
								sptr[1] = ptr2[1];
								sptr[2] = ptr1[2];

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
						else
						{	
							for(x=0; x<width; x++)
							{						
								sptr[0] = ptr1[0];
								sptr[1] = ptr1[1];
								sptr[2] = ptr2[2];

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
					}
					break;
				case BLEND_ANAGLYPH_AB_BW:
					{
						int16_t *ptr1 = (int16_t *)srclineA;
						int16_t *ptr2 = (int16_t *)srclineB;

						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							for(x=0; x<width; x++)
							{						
								int y1 = (ptr1[0]*5+ptr1[1]*10+ptr1[2])>>4;
								int y2 = (ptr2[0]*5+ptr2[1]*10+ptr2[2])>>4;

								sptr[0] = y2;
								sptr[1] = y2;
								sptr[2] = y1;

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{						
								int y1 = (ptr1[0]*5+ptr1[1]*10+ptr1[2])>>4;
								int y2 = (ptr2[0]*5+ptr2[1]*10+ptr2[2])>>4;

								sptr[0] = y1;
								sptr[1] = y1;
								sptr[2] = y2;

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
					}
					break;
				case BLEND_ANAGLYPH_GM:
					{
						int16_t *ptr1 = (int16_t *)srclineA;
						int16_t *ptr2 = (int16_t *)srclineB;

						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							for(x=0; x<width; x++)
							{						
								sptr[0] = ptr1[0];
								sptr[1] = ptr2[1];
								sptr[2] = ptr1[2];

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{						
								sptr[0] = ptr2[0];
								sptr[1] = ptr1[1];
								sptr[2] = ptr2[2];

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
					}
					break;
				case BLEND_ANAGLYPH_GM_BW:
					{
						int16_t *ptr1 = (int16_t *)srclineA;
						int16_t *ptr2 = (int16_t *)srclineB;

						if(decoder->channel_swapped_flags & FLAG3D_SWAPPED)
						{
							for(x=0; x<width; x++)
							{						
								int y1 = (ptr1[0]*5+ptr1[1]*10+ptr1[2])>>4;
								int y2 = (ptr2[0]*5+ptr2[1]*10+ptr2[2])>>4;

								sptr[0] = y1;
								sptr[1] = y2;
								sptr[2] = y1;

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{						
								int y1 = (ptr1[0]*5+ptr1[1]*10+ptr1[2])>>4;
								int y2 = (ptr2[0]*5+ptr2[1]*10+ptr2[2])>>4;

								sptr[0] = y2;
								sptr[1] = y1;
								sptr[2] = y2;

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
							}
						}
					}
					break;
				case BLEND_ANAGLYPH_DUBOIS: //Optimized
					{
						int16_t *ptr1 = (int16_t *)srclineA;
						int16_t *ptr2 = (int16_t *)srclineB;
						int r,g,b;

						for(x=0; x<width; x++)
						{								
							r =(ptr1[0]*456 + ptr1[1]*500 + ptr1[2]*176 + ptr2[0]*-43 + ptr2[1]*-88 + ptr2[2]*-2  ) / 1000;
							g =(ptr1[0]*-40 + ptr1[1]*-38 + ptr1[2]*-16 + ptr2[0]*378 + ptr2[1]*734 + ptr2[2]*-18 ) / 1000;
							b =(ptr1[0]*-15 + ptr1[1]*-21 + ptr1[2]*-5  + ptr2[0]*-72 + ptr2[1]*-113+ ptr2[2]*1226) / 1000;

							if(r<0) r=0; if(r>0x3fff) r=0x3fff;
							if(g<0) g=0; if(g>0x3fff) g=0x3fff;
							if(b<0) b=0; if(b>0x3fff) b=0x3fff;

							sptr[0] = r;
							sptr[1] = g;
							sptr[2] = b;

								ptr1 += sskip;
								ptr2 += sskip;	
								sptr += sskip;
						}
					}
					break;
				}
			}
			break;

		case BLEND_NONE: 
		default:		
			if(decoder->channel_decodes == 1) // only one channel
			{
				if(skip == 8)
				{
					//the data is already in the correct format
					sptr = (unsigned short *)bptr1;
					// shift if needed.
					if(zoom != 1.0 || zoomR != 1.0 || horizOffsetR || horizOffset || channel_flip || frameTilt)
					{
						if(decoder->channel_current == 0)
						{
							if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
								RGBA64HoriShift(decoder, sptr, scratchline2, width, -horizOffset, flip1);
							else
								RGBA64HoriShiftZoom(decoder, sptr, scratchline2, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
						}
						else
						{
							if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
								RGBA64HoriShift(decoder, sptr, scratchline2, width, horizOffsetR, flip2);
							else
								RGBA64HoriShiftZoom(decoder, sptr, scratchline2, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
						}
					}				
				}
				else if(skip == 6)
				{
					//the data is already in the correct format
					dstlineA = sptr = (unsigned short *)srclineA;
					// shift if needed.
					if(zoom != 1.0 || zoomR != 1.0 || horizOffsetR || horizOffset || channel_flip || frameTilt)
					{
						if(decoder->channel_current == 0)
						{
							if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
								RGB48HoriShift(decoder, srclineA, scratchline2, width, -horizOffset, flip1);
							else
								RGB48HoriShiftZoom(decoder, srclineA, scratchline2, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);
						}
						else
						{
							if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
								RGB48HoriShift(decoder, srclineA, scratchline2, width, horizOffsetR, flip2);
							else
								RGB48HoriShiftZoom(decoder, srclineA, scratchline2, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
						}
					}
					
					if(vignette != 0.0)
					{
						FastVignetteInplaceWP13(decoder, width, width, height, y, vig_r1, vig_r2, vig_gain,
							  (int16_t *)srclineA, decoder->frame.resolution, skip);
					}


					if(decoder->channel_current == 0)	
					{
						if(blursharpenL != 0.0) 
						{
							FastSharpeningBlurHinplaceWP13(width, (int16_t *)srclineA, blursharpenL, decoder->frame.resolution, skip);
						}
					}
					else
					{
						if(blursharpenR != 0.0) 
						{
							FastSharpeningBlurHinplaceWP13(width, (int16_t *)srclineA, blursharpenR, decoder->frame.resolution, skip);
						}
					}
				
				}

				if ((windowMaskL && decoder->channel_current == 0) || xmin)
				{
					float mask =  windowMaskL > xmin ? windowMaskL : xmin;
					if(decoder->channel_current != 0) mask = xmin;
					
					if(windowMaskL < 0)
						RGB48WindowMask(decoder, srclineA, width, 0, windowMaskL);

					RGB48WindowMask(decoder, srclineA, width, 0, mask);
				}
				
				if ((windowMaskR && decoder->channel_current == 1) || (1.0f-xmax))
				{
					float mask =  windowMaskR > (1.0f-xmax) ? windowMaskR : (1.0f-xmax);
					if(decoder->channel_current != 1) mask = (1.0f-xmax);
					
					if(windowMaskR < 0)
						RGB48WindowMask(decoder, srclineA, width, 1, windowMaskR);

					RGB48WindowMask(decoder, srclineA, width, 1, mask);
				}
			}
			else
			{
				outputline2 = output+(y+height)*pitch;
			
				if(zoom != 1.0 || zoomR != 1.0 || horizOffsetR || horizOffset || channel_flip || frameTilt)
				{					
					if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
						RGB48HoriShift(decoder, srclineA, scratchline2, width, -horizOffset, flip1);
					else
						RGB48HoriShiftZoom(decoder, srclineA, scratchline2, width, height, y, -horizOffsetBase, rotOffsetBase, zoom, flip1, frameTilt, 0);

					if(zoom == 1.0 && zoomR == 1.0 && frameTilt == 0.0)
						RGB48HoriShift(decoder, srclineB, scratchline2, width, horizOffset, flip2);
					else
						RGB48HoriShiftZoom(decoder, srclineB, scratchline2, width, height, y, horizOffsetBaseR, -rotOffsetBaseR, zoomR, flip2, frameTilt, 1);
				}

				if(windowMaskL || xmin)
				{
					float mask =  windowMaskL > xmin ? windowMaskL : xmin;
					RGB48WindowMask(decoder, srclineA, width, 0, mask);
					
					if(windowMaskL < 0)
						RGB48WindowMask(decoder, srclineA, width, 0, windowMaskL);
				}
				
				if(windowMaskR || (1.0-xmax))
				{
					float mask =  windowMaskR > (1.0f-xmax) ? windowMaskR : (1.0f-xmax);
					RGB48WindowMask(decoder, srclineB, width, 1, mask);

					if(windowMaskR < 0)
						RGB48WindowMask(decoder, srclineB, width, 1, windowMaskR);
				}

				if(decoder->channel_swapped_flags & FLAG3D_GHOSTBUST)
				{
					if(decoder->ghost_bust_left || decoder->ghost_bust_right)
					{
						GhostBust(decoder, srclineA, srclineB, width, decoder->ghost_bust_left, decoder->ghost_bust_right);
					}
				}
			}
			break;
		}
	}


	if(!formatdone)
	{
		int flags = ACTIVEMETADATA_PRESATURATED;
		int whitebitdepth = 16;
		if(decoder->StereoBufferFormat == DECODED_FORMAT_WP13 || decoder->StereoBufferFormat == DECODED_FORMAT_W13A)
		{
			flags = 0;
			whitebitdepth = 13;
		}

		if(outputline2)
		{
		//	if(decoder->cfhddata.ComputeFlags&2 && (0 == (y&3)) && decoder->tools)
		//		HistogramLine(decoder, srclineA, width, DECODED_FORMAT_RG48, whitebitdepth);

			if(decoder->doVerticalFilter == 0) // No sharp stage so output now
			{
				if(alphachannel)				
					Convert4444LinesToOutput(decoder, width, 1, y, srclineA,
						outputline, pitch, decoder->frame.format, whitebitdepth, flags);
				else
					ConvertLinesToOutput(decoder, width, 1, y, srclineA,
						outputline, pitch, decoder->frame.format, whitebitdepth, flags);

				//if(decoder->cfhddata.ComputeFlags&2 && (0 == (y&3)) && decoder->tools)
				//	HistogramLine(decoder, dstlineA, width, DECODED_FORMAT_RG48, whitebitdepth);

				if(alphachannel)	
					Convert4444LinesToOutput(decoder, width, 1, y, srclineB,
						outputline2, pitch, decoder->frame.format, whitebitdepth, flags);
				else
					ConvertLinesToOutput(decoder, width, 1, y, srclineB,
						outputline2, pitch, decoder->frame.format, whitebitdepth, flags);
			}
		}
		else
		{
			//if(decoder->cfhddata.ComputeFlags&2 && (0 == (y&3)) && decoder->tools)
			//{
			//	if(alphachannel)
			//		HistogramLine(decoder, srclineA, width, DECODED_FORMAT_RG64, whitebitdepth);
			//	else
			//		HistogramLine(decoder, srclineA, width, DECODED_FORMAT_RG48, whitebitdepth);
			//} 

			if(decoder->doVerticalFilter == 0) // No sharp stage so output now
			{
				if(alphachannel)
					Convert4444LinesToOutput(decoder, width, 1, y, srclineA,
						outputline, pitch, decoder->frame.format, whitebitdepth, flags);
				else
					ConvertLinesToOutput(decoder, width, 1, y, srclineA,
						outputline, pitch, decoder->frame.format, whitebitdepth, flags);
			}
		}
	}
}


/* ---- ReconstructSampleFrameToBuffer_sse2 ---- */
void ReconstructSampleFrameToBuffer_sse2(DECODER *decoder, int frame, uint8_t *output, int pitch)
{
	FRAME_INFO local_info;

#if (1 && DEBUG)
	FILE *logfile = decoder->logfile;
#endif
	FRAME_INFO *info = &local_info;

	CODEC_STATE *codec = &decoder->codec;
	int num_channels = codec->num_channels;
	int progressive = codec->progressive;

	TRANSFORM **transform_array = decoder->transform;
	IMAGE *lowpass_images[TRANSFORM_MAX_CHANNELS];
	IMAGE *wavelet;
	int wavelet_width;
	int wavelet_height;
	int decoded_width;
	int decoded_height;
	int resolution = decoder->frame.resolution;
	int chroma_offset = decoder->codec.chroma_offset;
	int uncompressed = decoder->uncompressed_chunk && decoder->uncompressed_size && decoder->sample_uncompressed;
	//TODO: Change this routine to return the codec error code
	CODEC_ERROR error = CODEC_ERROR_OKAY;

	//if(decoder->cfhddata.calibration)
	//	LoadTweak();

	//TODO: Change this routine to return an error code
	if (decoder == NULL) {
		return;
	}

	decoder->gop_frame_num = frame;

#if _THREADED_DECODER
	// Wait until the transform thread has finished all pending transforms
	WaitForTransformThread(decoder);
#endif

	//return;

	// copy frame info in a changable local structure
	memcpy(info, &decoder->frame, sizeof(FRAME_INFO));

	// Use the old code for reconstructing the frame

#if (0 && DEBUG)
	// Force quarter resolution decoding for debugging that feature
	resolution = DECODED_RESOLUTION_QUARTER;
#endif

#if (0 && DEBUG)
	if (logfile) {
		fprintf(logfile, "Inverting last wavelet, frame: %d\n", frame);
	}
#endif

	// The decoder can decode a video sample without returning a frame
	if (output == NULL || pitch == 0) return;

#if (1 && DEBUG_ROW16U)
	// Force decoding to 16-bit pixels for debugging
	info->format = DECODED_FORMAT_YR16;
#endif

#if 0
	if (info->format == DECODED_FORMAT_YR16)
	{
		// Force interlaced or progressive decoding for debugging
		//progressive = false;
		progressive = true;
	}
#endif

#if (0 && DEBUG)
	if (logfile) {
		fprintf(logfile, "Decoder flags: 0x%p\n", decoder->flags);
	}
#endif

	// Does this frame have to be reconstructed?
	if ((decoder->flags & DECODER_FLAGS_RENDER) == 0) {
#if (0 && DEBUG)
		if (logfile) {
			fprintf(logfile, "Decoder discarding frame: %d\n", frame);
		}
#endif
		return;
	}

	// Check that the requested frame is within the limits of the group of frames
	assert(0 <= frame && frame < decoder->gop_length);

	// Check that the frame resolution is valid
	assert(IsValidFrameResolution(resolution));
	if (!IsValidFrameResolution(resolution)) {
		decoder->error = CODEC_ERROR_RESOLUTION;
		return;
	}

#if (0 && TIMING)	//(0 && DEBUG)
	// Override progressive flag read from the bitstream for debugging
	//progressive = 0;		// Use the inverse frame transform
	progressive = 1;		// Use the inverse spatial transform
#endif

	// Build the 3D LUTs if needed
	ComputeCube(decoder);

	//HACK DAN20110131 -- some formats will not directly decode so need to use the AM route
	{
		if(	decoder->codec.encoded_format == ENCODED_FORMAT_YUV_422 && 
			resolution == DECODED_RESOLUTION_HALF)
		{
			if(	decoder->frame.format == COLOR_FORMAT_R408 || 
				decoder->frame.format == COLOR_FORMAT_V408)
			{
			
				decoder->use_active_metadata_decoder = true;
				decoder->apply_color_active_metadata = true;
			}
		}

		if(	decoder->frame.format == COLOR_FORMAT_NV12)
		{		
			decoder->use_active_metadata_decoder = true;
			
			decoder->apply_color_active_metadata = true; // TODO, make it work with this.
		}

		if (decoder->codec.progressive == false && decoder->frame.format == COLOR_FORMAT_RGB24)
		{
			decoder->use_active_metadata_decoder = true;
			decoder->apply_color_active_metadata = true;
		}
	}

	// Get the decoding scale
	if(!uncompressed)
	{
		switch(resolution)
		{
			case DECODED_RESOLUTION_FULL:
			case DECODED_RESOLUTION_HALF_HORIZONTAL_DEBAYER:
				//assert(AllTransformBandsValid(transform_array, num_channels, frame));
				if (!AllTransformBandsValid(transform_array, num_channels, frame))
				{
					decoder->error = CODEC_ERROR_BAD_FRAME;
					return;
				}

				wavelet = transform_array[0]->wavelet[0];
				// Get the decoded frame dimensions
				//assert(wavelet != NULL);
				if (wavelet == NULL) {
					decoder->error = CODEC_ERROR_RESOLUTION;
					return;
				}
				wavelet_width = wavelet->width;
				wavelet_height = wavelet->height;
				decoded_width = 2 * wavelet_width;
				decoded_height = 2 * wavelet_height;
				break;

			case DECODED_RESOLUTION_HALF:
				//assert(AllTransformBandsValid(transform_array, num_channels, frame));
				if (!AllTransformBandsValid(transform_array, num_channels, frame))
				{
					decoder->error = CODEC_ERROR_BAD_FRAME;
					return;
				}

				wavelet = transform_array[0]->wavelet[0];
				// Get the decoded frame dimensions
				//assert(wavelet != NULL);
				if (wavelet == NULL) {
					decoder->error = CODEC_ERROR_RESOLUTION;
					return;
				}
				wavelet_width = wavelet->width;
				wavelet_height = wavelet->height;
				decoded_width = wavelet_width;
				decoded_height = wavelet_height;
				break;

			case DECODED_RESOLUTION_HALF_HORIZONTAL:
				//assert(AllTransformBandsValid(transform_array, num_channels, frame));
				if (!AllTransformBandsValid(transform_array, num_channels, frame))
				{
					decoder->error = CODEC_ERROR_BAD_FRAME;
					return;
				}

				wavelet = transform_array[0]->wavelet[0];
				// Get the decoded frame dimensions
				//assert(wavelet != NULL);
				if (wavelet == NULL) {
					decoder->error = CODEC_ERROR_RESOLUTION;
					return;
				}
				wavelet_width = wavelet->width;
				wavelet_height = wavelet->height;
				decoded_width = wavelet_width;
				decoded_height = 2 * wavelet_height;
				break;

			case DECODED_RESOLUTION_QUARTER:
				if(decoder->codec.encoded_format == ENCODED_FORMAT_BAYER)
				{
					//assert(AllTransformBandsValid(transform_array, num_channels, frame));
					if (!AllTransformBandsValid(transform_array, num_channels, frame))
					{
						decoder->error = CODEC_ERROR_BAD_FRAME;
						return;
					}

					wavelet = transform_array[0]->wavelet[0];
				}
				else
				{
					wavelet = transform_array[0]->wavelet[3];
				}
				
				// Get the decoded frame dimensions
				//assert(wavelet != NULL);
				if(wavelet == NULL) {
					decoder->error = CODEC_ERROR_RESOLUTION;
					return;
				}
				wavelet_width = wavelet->width;
				wavelet_height = wavelet->height;
				decoded_width = wavelet_width;
				decoded_height = wavelet_height;
				break;

			case DECODED_RESOLUTION_LOWPASS_ONLY:
				wavelet = transform_array[0]->wavelet[5];
				if(wavelet == NULL) // there Intra Frame compressed
					wavelet = transform_array[0]->wavelet[2];
				
				// Get the decoded frame dimensions
				//assert(wavelet != NULL);
				if (wavelet == NULL) {
					decoder->error = CODEC_ERROR_RESOLUTION;
					return;
				}
				wavelet_width = wavelet->width;
				wavelet_height = wavelet->height;
				decoded_width = wavelet_width;
				decoded_height = wavelet_height;
				break;

			default:
				assert(0);
				break;
		}
	}
	else
	{
		if(decoder->codec.encoded_format == ENCODED_FORMAT_BAYER)
		{
			decoded_width = info->width/2;
			decoded_height = info->height/2;
		}
		else
		{
			decoded_width = info->width;
			decoded_height = info->height;
		}
	}

	if(decoder->codec.encoded_format == ENCODED_FORMAT_BAYER)
	{
		if(resolution == DECODED_RESOLUTION_FULL)
		{
			if(decoded_width*2 == info->width)
			{
				info->width /= 2;
				info->height /= 2;

				info->resolution = resolution = DECODED_RESOLUTION_FULL_DEBAYER;
			}
		}
		else if(resolution == DECODED_RESOLUTION_HALF_HORIZONTAL_DEBAYER)
		{
			if(decoded_width*2 == info->width)
			{
				info->width /= 2;
				info->height /= 2;
			}
		}
		else if(resolution == DECODED_RESOLUTION_HALF_HORIZONTAL)
		{
			if(decoded_width*2 == info->width)
			{
				info->height /= 2;
				info->resolution = resolution = DECODED_RESOLUTION_HALF_HORIZONTAL_DEBAYER;
			}
		}
		else if(decoder->frame.format == DECODED_FORMAT_BYR2 || decoder->frame.format == DECODED_FORMAT_BYR4)
		{
			if(decoded_width*2 == info->width)
			{
				info->width /= 2;
				info->height /= 2;

				info->resolution = resolution = DECODED_RESOLUTION_HALF_NODEBAYER;
			}
		}
		else
		{
			if(resolution == DECODED_RESOLUTION_HALF)
			{
				if(decoded_width*2 == info->width)
				{
					decoded_width *= 2;
					decoded_height *= 2;
					info->resolution = resolution = DECODED_RESOLUTION_FULL;
				}
			}
			else if(resolution == DECODED_RESOLUTION_QUARTER)
			{
				if(uncompressed)
				{
					decoded_width *= 2;
					decoded_height *= 2;
					info->resolution = resolution = DECODED_RESOLUTION_QUARTER_NODEBAYER_SCALED;
				}
				else
				{
					if(decoded_width == info->width)
					{
						info->resolution = resolution = DECODED_RESOLUTION_HALF;
					}
				}
			}
		}
	}

	if(uncompressed)
	{
		// Call the appropriate routine for the encoded format
		switch (decoder->codec.encoded_format)
		{
		case ENCODED_FORMAT_YUVA_4444:		// Four planes of YUVA 4:4:4:4
			// Not implemented
			assert(0);
			error = CODEC_ERROR_UNSUPPORTED_FORMAT;
			break;

		case ENCODED_FORMAT_BAYER:			// Bayer encoded data
			// Add new code here for the final steps in decoding the Bayer format
			error = UncompressedSampleFrameBayerToBuffer(decoder, info, frame, output, pitch);
			break;

		case ENCODED_FORMAT_YUV_422:		// Original encoding scheme for YUV 4:2:2 (always v210)
			error = UncompressedSampleFrameYUVToBuffer(decoder, info, frame, output, pitch);//CODEC_ERROR_UNSUPPORTED_FORMAT;
			break;

		case ENCODED_FORMAT_RGB_444:		// Original encoding scheme for RGB 444 (always DPX0)
			error = UncompressedSampleFrameRGBToBuffer(decoder, info, frame, output, pitch);//CODEC_ERROR_UNSUPPORTED_FORMAT;
			break;

		default:
			// Fall through into the old code for reconstructing frames
			error = CODEC_ERROR_UNSUPPORTED_FORMAT;
			break;
		}
	}
	else
	{
		if (decoder->codec.num_channels < 3 || decoder->codec.num_channels > 4)
		{
			decoder->error = CODEC_ERROR_BAD_FRAME;
			return;
		}
		// Call the appropriate routine for the encoded format
		switch (decoder->codec.encoded_format)
		{
		case ENCODED_FORMAT_RGB_444:		// channels = decoder->codec.num_channels; planes of RGB 4:4:4
		case ENCODED_FORMAT_RGBA_4444:		// Four planes of ARGB 4:4:4:4
			error = ReconstructSampleFrameRGB444ToBuffer(decoder, frame, output, pitch);
			break;

		case ENCODED_FORMAT_YUVA_4444:		// Four planes of YUVA 4:4:4:4
			// Not implemented
			assert(0);
			//error = ReconstructSampleFrameYUVA4444ToBuffer(decoder, frame, output, pitch);
			break;

		case ENCODED_FORMAT_BAYER:			// Bayer encoded data
			// Add new code here for the final steps in decoding the Bayer format
			error = ReconstructSampleFrameBayerToBuffer(decoder, info, frame, output, pitch);
			break;

		case ENCODED_FORMAT_YUV_422:		// Original encoding scheme for YUV 4:2:2
			// Add new code here for the final steps in decoding the original YUV 4:2:2 format
			error = ReconstructSampleFrameYUV422ToBuffer(decoder, frame, output, pitch);
			break;

		default:
			// Fall through into the old code for reconstructing frames
			error = CODEC_ERROR_UNSUPPORTED_FORMAT;
			break;
		}
	}

	// Was the newer code able to successfully reconstruct the frame?
	if (error != CODEC_ERROR_UNSUPPORTED_FORMAT)
	{
		// Save the codec error code in the decoder state and return
		decoder->error = error;
		return;
	}

#if (0 && DEBUG)
	if (logfile) {
		fprintf(logfile, "Decoded scale: %d, decoded width: %d, wavelet width: %d\n", decoded_scale, decoded_width, wavelet_width);
	}
#endif

#if (0 && DEBUG)
	if (logfile) {
		fprintf(logfile, "Decoded width: %d, height: %d, frame width: %d, height: %d, output pitch: %d\n",
				decoded_width, decoded_height, info->width, info->height, pitch);
	}
#endif

#if (0 && DEBUG)
	if (logfile) {
		IMAGE *wavelet = transform[0]->wavelet[frame];
		int band = 0;
		fprintf(logfile, "Luminance wavelet, frame: %d, band: %d\n", frame, band);
		DumpArray16s("Lowpass Band", wavelet->band[band], wavelet->width, wavelet->height, wavelet->pitch, logfile);
	}
#endif

	// Check that the requested frame is large enough to hold the decoded frame
#if (0 && DEBUG)
	//if (! (info->width >= decoded_width))
	{
		if (logfile) {
			//fprintf(logfile, "Requested frame not large enough to hold decoded frame: %d < %d\n", info->width, decoded_width);
			fprintf(logfile, "Output frame width: %d, decoded frame width: %d\n", info->width, decoded_width);
		}
	}
#endif
	assert(info->width >= decoded_width);
	assert((info->height+7)/8 >= (decoded_height+7)/8);

	if (!(info->width >= decoded_width && (info->height+7)/8 >= (decoded_height+7)/8)) {
		decoder->error = CODEC_ERROR_FRAMESIZE;
		return;
	}

#if (0 && DEBUG)
	if (logfile) {
		//SUBIMAGE subimage = SUBIMAGE_UPPER_LEFT(16, 16);
		SUBIMAGE subimage = SUBIMAGE_UPPER_RIGHT(16, 16);

		// Adjust the subimage to be at the middle of the right border
		//subimage.row += wavelet_height/2 - 8;

		DumpBand("SIF Image", wavelet, 0, &subimage, logfile);
	}
#endif

	START(tk_inverse);

	if (resolution == DECODED_RESOLUTION_QUARTER)
	{
		int precision = codec->precision;

		// Reconstruct the frame to quarter resolution
		ReconstructQuarterFrame(decoder, num_channels, frame, output, pitch,
								info, &decoder->scratch, precision);
	}
	else

	// Was the first transform a frame transform (used for interlaced frames)?
	if (!progressive)
	{
		// Can the inverse frame transform and output byte packing be done in one pass?
		if ((resolution == DECODED_RESOLUTION_FULL) &&
			(info->format == DECODED_FORMAT_YUYV || info->format == DECODED_FORMAT_UYVY))
		{
			// Apply the inverse frame transform and pack the results into the output buffer
			int precision = codec->precision;

#if (0 && DEBUG)
			DumpWaveletBandsPGM(wavelet, frame, num_channels);
#endif
#if _INTERLACED_WORKER_THREADS
			StartInterlaceWorkerThreads(decoder);

			//TODO: support new threading
			// Send the upper and lower rows of the transforms to the worker threads
			TransformInverseFrameThreadedToYUV(decoder, frame, num_channels, output, pitch,
											   info, chroma_offset, precision);
#else
			// Transform the wavelets for each channel to the output image (not threaded)
			TransformInverseFrameToYUV(transform_array, frame, num_channels, output, pitch,
									   info, &decoder->scratch, chroma_offset, precision);
#endif
		}

//#if BUILD_PROSPECT
		else if (resolution == DECODED_RESOLUTION_FULL && info->format == DECODED_FORMAT_YR16)
		{
			// Apply the inverse frame transform and output rows of luma and chroma

			//DWORD dwThreadID1;
			//DWORD dwThreadID2;
			//HANDLE thread1;
			//HANDLE thread2;
			int precision = codec->precision;

#if _INTERLACED_WORKER_THREADS
			StartInterlaceWorkerThreads(decoder);

			//TODO: support new threading
			// Send the upper and lower rows of the transforms to the worker threads
			TransformInverseFrameThreadedToRow16u(decoder, frame, num_channels,
												  (PIXEL16U *)output, pitch,
												  info, chroma_offset, precision);
#else
			// Transform the wavelets for each channel to the output image (not threaded)
			TransformInverseFrameToRow16u(decoder, transform_array, frame, num_channels,
										  (PIXEL16U *)output, pitch, info,
										  &decoder->scratch, chroma_offset, precision);
#endif
		}
//#endif
		else
		{
			// Reconstruct the frame as separate planes and combine the planes into a packed output image
			int channel;

			if (resolution == DECODED_RESOLUTION_LOWPASS_ONLY)
			{
				int scale = 13;

				for (channel = 0; channel < num_channels; channel++)
				{
					lowpass_images[channel] = transform_array[channel]->wavelet[5];
					if(lowpass_images[channel] == NULL) // therefore IntreFrame compressed.
					{
						scale = 12;
						lowpass_images[channel] = transform_array[channel]->wavelet[2];
					}
				}

				STOP(tk_inverse);

				CopyLowpass16sToBuffer(decoder, lowpass_images, num_channels, output, pitch, info, chroma_offset,
					scale, decoder->codec.encoded_format, decoder->frame.white_point);

				START(tk_inverse);
			}
			else
			// In SIF resolution, no need to reconstruct the bottom-level wavelet transforms
			// Just copy the lowpass images directly into output frame
			if (resolution == DECODED_RESOLUTION_HALF)
			{
				int precision = codec->precision;

				for (channel = 0; channel < num_channels; channel++)
				{
					lowpass_images[channel] = transform_array[channel]->wavelet[frame];
				}

				STOP(tk_inverse);

				CopyLowpass16sToBuffer(decoder, lowpass_images, num_channels, output, pitch, info, chroma_offset,
					precision, decoder->codec.encoded_format, decoder->frame.white_point);

				START(tk_inverse);
			}

			// In full resolution, reconstruct the frame wavelet and
			// convert the YUYV output to the specified color format
			else
			{
				int precision = codec->precision;
				TransformInverseFrameToBuffer(transform_array, frame, num_channels, output, pitch,
											  info, &decoder->scratch, chroma_offset, precision);
			}
		}
	}
	else	// The first transform was a spatial transform (used for progressive frames)
	{
		// Can the inverse frame transform and output byte packing be done in one pass?

		if ((resolution == DECODED_RESOLUTION_FULL) &&
			(info->format == DECODED_FORMAT_YUYV || info->format == DECODED_FORMAT_UYVY) && // Output YUV
			1)
		{
			int precision = codec->precision;

			//DWORD dwThreadID1;
			//DWORD dwThreadID2;
			//HANDLE thread1;
			//HANDLE thread2;


			// Apply the inverse frame transform and pack the results into the output buffer
#if _THREADED
			if(decoder->codec.encoded_format == ENCODED_FORMAT_BAYER)
			{
				uint8_t *pixoutput = output;

				if(decoder->use_active_metadata_decoder) //WIP
				{
					TransformInverseSpatialUniversalThreadedToOutput(decoder, frame, num_channels,
											 pixoutput, pitch,
											 info, chroma_offset, precision,
											 InvertHorizontalStrip16sBayerThruLUT);
				}
				else
				{
					TransformInverseSpatialUniversalThreadedToOutput(decoder, frame, num_channels,
											 pixoutput, pitch,
											 info, chroma_offset, precision,
											 InvertHorizontalStrip16sToBayerYUV);
				}
			}
			else if((decoder->codec.encoded_format == ENCODED_FORMAT_RGB_444) ||
					(decoder->codec.encoded_format == ENCODED_FORMAT_RGBA_4444))
			{
				TransformInverseSpatialUniversalThreadedToOutput(decoder, frame, num_channels,
											 output, pitch,
											 info, chroma_offset, precision,
											 InvertHorizontalStrip16sRGB2YUV);
			}
			else
			{
				TransformInverseSpatialUniversalThreadedToOutput(decoder, frame, num_channels,
											 output, pitch,
											 info, chroma_offset, precision,
											 InvertHorizontalStrip16sToYUV);
			}
#else
			//TODO : Accelerated BAYER for single thread decoding.

			assert(0);
			// Transform the wavelets for each channel to the output image (not threaded)
			//TransformInverseSpatialToYUV(decoder, transform_array, frame, num_channels, output, pitch, info,
			//							 &decoder->scratch, chroma_offset, precision);
#endif
		}

		else if ((resolution == DECODED_RESOLUTION_FULL) && decoder->codec.encoded_format == ENCODED_FORMAT_BAYER &&
			(info->format == DECODED_FORMAT_RGB24 || info->format == DECODED_FORMAT_RGB32) && // Output RGB
			1 && decoder->use_active_metadata_decoder)
		{
			int precision = codec->precision;

			//DWORD dwThreadID1;
			//DWORD dwThreadID2;
			//HANDLE thread1;
			//HANDLE thread2;


			// Apply the inverse frame transform and pack the results into the output buffer
#if _THREADED
			{
				uint8_t *pixoutput = output;

				if(info->format == DECODED_FORMAT_RGB24 || info->format == DECODED_FORMAT_RGB32)
				{
					pixoutput += (info->height-1)*pitch;
					pitch = -pitch;
				}

				TransformInverseSpatialUniversalThreadedToOutput(decoder, frame, num_channels,
										 pixoutput, pitch,
										 info, chroma_offset, precision,
										 InvertHorizontalStrip16sBayerThruLUT);
			}
#endif
		}


//#if BUILD_PROSPECT
		else if (resolution == DECODED_RESOLUTION_FULL && info->format == DECODED_FORMAT_YR16)
		{
			// Apply the inverse frame transform and output rows of luma and chroma
			int precision = codec->precision;

#if _THREADED
			TransformInverseSpatialUniversalThreadedToRow16u(decoder, frame, num_channels,
													(uint8_t *)output, pitch,
													info, chroma_offset, precision);
#else
			// Transform the wavelets for each channel to the output image (not threaded)
			TransformInverseSpatialToRow16u(transform_array, frame, num_channels,
											(PIXEL16U *)output, pitch, info,
											&decoder->scratch, chroma_offset, precision);
#endif
		}
//#endif
		else
		{
			// Reconstruct the frame as separate planes and combine the planes into a packed output image
			int channel;

			if (resolution == DECODED_RESOLUTION_LOWPASS_ONLY)
			{
				//int precision = codec->precision;
				int scale = 13;

				//DAN20081203 -- fix for 444 decodes in AE32-bit float
				decoder->frame.white_point = 16;
				//decoder->frame.signed_pixels = 0;

				for (channel = 0; channel < num_channels; channel++)
				{
					lowpass_images[channel] = transform_array[channel]->wavelet[5];
					if(lowpass_images[channel] == NULL) // therefore IntreFrame compressed.
					{
						scale = 12;
						lowpass_images[channel] = transform_array[channel]->wavelet[2];
					}
				}

				STOP(tk_inverse);

				CopyLowpass16sToBuffer(decoder, lowpass_images, num_channels, output, pitch, info, chroma_offset,
					scale, decoder->codec.encoded_format, decoder->frame.white_point);

				START(tk_inverse);
			}
			else
			// In SIF resolution, no need to reconstruct the bottom-level wavelet transforms
			// Just copy the lowpass images directly into output frame
			if (resolution == DECODED_RESOLUTION_HALF || resolution == DECODED_RESOLUTION_HALF_NODEBAYER)// || resolution == DECODED_RESOLUTION_HALF_HORIZONTAL_DEBAYER)
			{
				int precision = codec->precision;

				for (channel = 0; channel < num_channels; channel++)
				{
					lowpass_images[channel] = transform_array[channel]->wavelet[frame];
#if (0 && DEBUG)
					if (logfile) {
						char label[_MAX_PATH];
						char *format = decoded_format_string[info->format];
						sprintf(label, "Output, channel: %d, format: %s", channel, format);
						DumpImageStatistics(label, lowpass_images[channel], logfile);
					}
#endif
				}

				STOP(tk_inverse);


#if 1 //|| BAYER_SUPPORT
				if(decoder->codec.encoded_format == ENCODED_FORMAT_BAYER)
				{
#if _THREADED
					WORKER_THREAD_DATA *mailbox = &decoder->worker_thread.data;

	#if _DELAY_THREAD_START
					if(decoder->worker_thread.pool.thread_count == 0)
					{
						CreateLock(&decoder->worker_thread.lock);
						// Initialize the pool of transform worker threads
						ThreadPoolCreate(&decoder->worker_thread.pool,
										decoder->thread_cntrl.capabilities >> 16/*cpus*/,
										WorkerThreadProc,
										decoder);
					}
	#endif

					// Post a message to the mailbox
					mailbox->output = output;
					mailbox->pitch = pitch;
					memcpy(&mailbox->info, info, sizeof(FRAME_INFO));
					mailbox->jobType = JOB_TYPE_OUTPUT;

					// Set the work count to the number of rows to process
					ThreadPoolSetWorkCount(&decoder->worker_thread.pool, info->height);

					// Start the transform worker threads
					ThreadPoolSendMessage(&decoder->worker_thread.pool, THREAD_MESSAGE_START);

					// Wait for all of the worker threads to finish
					ThreadPoolWaitAllDone(&decoder->worker_thread.pool);

#else
					//unsigned short scanline[4096*3],*sptr;
					//unsigned short scanline2[4096*3],*sptr2;
					unsigned short *scanline,*sptr;
					unsigned short *scanline2,*sptr2;
                    char *buffer = decoder->scratch.free_ptr;
					size_t buffer_size = decoder->scratch.free_size;

					IMAGE *g_image = lowpass_images[0];
					IMAGE *rg_image = lowpass_images[1];
					IMAGE *bg_image = lowpass_images[2];
					IMAGE *gd_image = lowpass_images[3];

					uint8_t *outyuv,*line = output;
					PIXEL *bayer_line, *bayerptr;
					PIXEL *G,*RG,*BG,*GD;
					int x,y;
					int bayer_pitch = info->width*4;
					int format = info->format;
					bool inverted = false;
					int maxbound = 4095; //10-bit source
					int midpoint = 32768>>3;
					int shift = 4;

					if(precision == 12)
					{
						maxbound = 16383;
						midpoint = 32768>>1;
						shift = 2;
					}


					if(buffer_size < info->width * 2 * 3 * 2)
						assert(0); // not enough memory

					if (format == DECODED_FORMAT_RGB24 || format == DECODED_FORMAT_RGB32)
					{
						inverted = true;
						line += (info->height-1)*pitch;
						pitch = -pitch;
					}

					scanline = (unsigned short *)buffer;
					buffer += info->width * 2 * 3;
					scanline2 = (unsigned short *)buffer;

					G = g_image->band[0];
					RG = rg_image->band[0];
					BG = bg_image->band[0];


					for(y=0; y<info->height; y++)
					{
						uint8_t *newline = line;
						PIXEL *newG=G,*newRG=RG,*newBG=BG;
						PIXEL *gptr,*rgptr,*bgptr,*gdptr;
						int r,g,b,rg,bg,y1,y2,u,v;
						int r1,g1,b1;
						int i;

						newline += pitch*y;

						newG += y * (g_image->pitch / sizeof(PIXEL));
						newRG += y * (rg_image->pitch / sizeof(PIXEL));
						newBG += y * (bg_image->pitch / sizeof(PIXEL));

						gptr = newG;
						rgptr = newRG;
						bgptr = newBG;

						sptr = scanline;

						for(x=0; x<info->width; x++)
						{
							g = (*gptr++);
							if(g > maxbound) g = maxbound;
							rg = (*rgptr++);
							bg = (*bgptr++);

							r = (rg<<1) - midpoint + g;
							b = (bg<<1) - midpoint + g;

							if(r > maxbound) r = maxbound;
							if(b > maxbound) b = maxbound;

							if(r < 0) r = 0;
							if(g < 0) g = 0;
							if(b < 0) b = 0;

							*sptr++ = r<<shift;
							*sptr++ = g<<shift;
							*sptr++ = b<<shift;
						}

						{
							int flags = 0;
							int whitebitdepth = 16;

							sptr = scanline;
							if(decoder->apply_color_active_metadata)
								sptr = ApplyActiveMetaData(decoder, info->width, 1, y, scanline, scanline2,
									info->format, &whitebitdepth, &flags);

							ConvertLinesToOutput(decoder, info->width, 1, sptr,
								newline, y, pitch,
								info->format, whitebitdepth, flags);
						}
					}
#endif
				}
				else if((decoder->codec.encoded_format == ENCODED_FORMAT_RGB_444) ||
					(decoder->codec.encoded_format == ENCODED_FORMAT_RGBA_4444))
				{

					IMAGE *g_image = lowpass_images[0];
					IMAGE *rg_image = lowpass_images[1];
					IMAGE *bg_image = lowpass_images[2];

					uint8_t *line = output;
					unsigned char *rgb8;
					PIXEL *G,*RG,*BG;
					int x,y;

					G = g_image->band[0];
					RG = rg_image->band[0];
					BG = bg_image->band[0];

					if(info->format == DECODED_FORMAT_RGB32)
					{
						line = output;
						line += (info->height-1) * pitch;
						for(y=0; y<info->height; y++)
						{
							PIXEL *gptr,*rgptr,*bgptr;
							int r,g,b;
							int i,noisearray[32];
							for(i=0; i<32; i++)
							{
								noisearray[i] = (rand() & 63);
							}

							gptr = G;
							rgptr = RG;
							bgptr = BG;

							rgb8 = (unsigned char *)line;
							for(x=0; x<info->width; x++)
							{
								int rnd = noisearray[x&31];

								g = ((*gptr++) + rnd) >> 6;
								r = ((*rgptr++) + rnd) >> 6;
								b = ((*bgptr++) + rnd) >> 6;

								if(r < 0) r=0; if(r > 255) r=255;
								if(g < 0) g=0; if(g > 255) g=255;
								if(b < 0) b=0; if(b > 255) b=255;

								*rgb8++ = b;
								*rgb8++ = g;
								*rgb8++ = r;
								*rgb8++ = 255;
							}

							line -= pitch;
							G += g_image->pitch / sizeof(PIXEL);
							RG += rg_image->pitch / sizeof(PIXEL);
							BG += bg_image->pitch / sizeof(PIXEL);
						}
					}
					else if(info->format == DECODED_FORMAT_RGB24)
					{
						line = output;
						line += (info->height-1) * pitch;
						for(y=0; y<info->height; y++)
						{
							PIXEL *gptr,*rgptr,*bgptr;
							int r,g,b;
							int i,noisearray[32];
							for(i=0; i<32; i++)
							{
								noisearray[i] = (rand() & 63);
							}

							gptr = G;
							rgptr = RG;
							bgptr = BG;

							rgb8 = (unsigned char *)line;
							for(x=0; x<info->width; x++)
							{
								int rnd = noisearray[x&31];

								g = ((*gptr++) + rnd) >> 6;
								r = ((*rgptr++) + rnd) >> 6;
								b = ((*bgptr++) + rnd) >> 6;

								if(r < 0) r=0; if(r > 255) r=255;
								if(g < 0) g=0; if(g > 255) g=255;
								if(b < 0) b=0; if(b > 255) b=255;

								*rgb8++ = b;
								*rgb8++ = g;
								*rgb8++ = r;
							}

							line -= pitch;
							G += g_image->pitch / sizeof(PIXEL);
							RG += rg_image->pitch / sizeof(PIXEL);
							BG += bg_image->pitch / sizeof(PIXEL);
						}
					}
				}
				else
#endif
				{
					CopyLowpass16sToBuffer(decoder, lowpass_images, num_channels, output, pitch, info, chroma_offset,
						precision, decoder->codec.encoded_format, decoder->frame.white_point);
				}

				START(tk_inverse);

#if (0 && DEBUG)
				if (logfile) {
					char label[_MAX_PATH];
					int width = info->width;
					int height = info->height;

					sprintf(label, "Output");
					DumpBufferStatistics(label, output, width, height, pitch, logfile);
				}
#endif
			}

			// In full resolution, reconstruct the frame wavelet and
			// convert the YUYV output to the specified color format
			else
			{
				// Handle inversion of the output image in this routine
				FRAME_INFO info2;
				int format;
				bool inverted = false;
				int precision = codec->precision;

				memcpy(&info2, info, sizeof(FRAME_INFO));

				format = info2.format;

				if (format == DECODED_FORMAT_RGB24) {
					format = DECODED_FORMAT_RGB24_INVERTED;
					info2.format = format;
					inverted = true;
				}
				else if (format == DECODED_FORMAT_RGB32) {
					format = DECODED_FORMAT_RGB32_INVERTED;
					info2.format = format;
					inverted = true;
				}

				// Have the output location and pitch been inverted?
				if (inverted && pitch > 0) {
					int height = info->height;
					if(resolution == DECODED_RESOLUTION_FULL_DEBAYER)
						height *= 2;
					output += (height - 1) * pitch;		// Start at the bottom row
					pitch = NEG(pitch);					// Negate the pitch to go up
				}

//#if BUILD_PROSPECT
				// Output the frame in V210 foramt?
				if(	(format == DECODED_FORMAT_V210 ||
					format == DECODED_FORMAT_YU64) &&
					decoder->codec.encoded_format != ENCODED_FORMAT_BAYER )
				{
					//char *buffer = decoder->buffer;
					//size_t buffer_size = decoder->buffer_size;
					int precision = codec->precision;

					// The output buffer is an array of 10-bit pixels packed into double words
	#if 0
					TransformInverseSpatialToV210(transform_array, frame, num_channels, output, pitch, &info2,
												  buffer, buffer_size, chroma_offset, decoder->codec.precision);
	#else
					TransformInverseSpatialToV210(transform_array, frame, num_channels, output, pitch,
												  &info2, &decoder->scratch, chroma_offset, precision);
	#endif
				}
				else
//#endif
				// Decoding a full resolution progressive frame to a Bayer output format?
				if(decoder->codec.encoded_format == ENCODED_FORMAT_BAYER)
				{
					//char *buffer = decoder->buffer;
					//size_t buffer_size = decoder->buffer_size;
					int precision = codec->precision;
				//	PIXEL16U *RawBayer16 = (PIXEL16U *)MEMORY_ALIGNED_ALLOC(info->width*decoded_height*4*sizeof(PIXEL), 16);
					if(decoder->RawBayer16 == NULL)
					{
#if _ALLOCATOR
						ALLOCATOR *allocator = decoder->allocator;
						size_t size = info->width*decoded_height*4*sizeof(PIXEL);

						decoder->RawBayer16 =
							(PIXEL16U *)AllocAligned(allocator, size, 16);
#else
						decoder->RawBayer16 =
							(PIXEL16U *)MEMORY_ALIGNED_ALLOC(info->width*decoded_height*4*sizeof(PIXEL), 16);
#endif
						decoder->RawBayerSize = info->width*decoded_height*4*sizeof(PIXEL);
					}
					//TODO: Replace this memory allocation with a scratch buffer allocation
//#ifdef SHARPENING
					if(decoder->RGBFilterBuffer16 == NULL)
					{
#if _ALLOCATOR
						ALLOCATOR *allocator = decoder->allocator;
						size_t size = info->width*decoded_height*4*3*sizeof(PIXEL);

						decoder->RGBFilterBuffer16 =
							(PIXEL16U *)AllocAligned(allocator, size, 16);
#else
						decoder->RGBFilterBuffer16 =
							(PIXEL16U *)MEMORY_ALIGNED_ALLOC(info->width*decoded_height*4*3*sizeof(PIXEL), 16);
#endif
						decoder->RGBFilterBufferSize = info->width*decoded_height*4*3*sizeof(PIXEL);
					}
//#endif

					if(decoder->RawBayer16 == NULL || decoder->RGBFilterBuffer16 == NULL)
					{
						decoder->error = CODEC_ERROR_MEMORY_ALLOC;
						return;
					}


					if(decoder->RawBayer16)
					{
						uint8_t *line;
						PIXEL16U *bayer_line, *bayerptr, *outA16, *outB16;
						PIXEL16U *G,*RG,*BG,*GD;
						int x,y;
						int bayer_pitch = info->width*4;

						//float scale = 256.0;

						//int matrix_non_unity = 0;
						//int wb_non_unity = 0;
						//float curve2lin[2048];
						//float lin2curve[2048+512+2];
#if 0
						static float rgb2yuv[3][4] =
						{
                            {0.183f, 0.614f, 0.062f, 16.0f/256.0f},
                            {-0.101f,-0.338f, 0.439f, 0.5f},
                            {0.439f,-0.399f,-0.040f, 0.5f}
						};

						float mtrx[3][4] =
						{
                            {1.0f,  0,   0,   0},
                            {0,  1.0f,   0,   0},
                            {0,    0, 1.0f,   0}
						};

						float whitebalance[3] = { 1.0f, 1.0f, 1.0f };
#endif
                        
#if 0 // Matrix disabled as it can only be correct handled by the 3D LUT due to the required linear conversions
/*						if(decoder->cfhddata.MagicNumber == CFHDDATA_MAGIC_NUMBER && decoder->cfhddata.version >= 2)
						{
							float fval = 0.0;
							int i;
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

							// not active as VFW isn't yet support the 3D LUTs
							if(decoder->cfhddata.version >= 5)
							{
								int j;
								float encode_curvebase = 90.0;
								float decode_curvebase = 90.0;
								int encode_curve_type = decoder->cfhddata.encode_curve >> 16;
								int decode_curve_type = decoder->cfhddata.decode_curve >> 16;


								if(decoder->cfhddata.user_white_balance[0] > 0.0)
								{
									wb_non_unity = 1;

									whitebalance[0] = decoder->cfhddata.user_white_balance[0];
									whitebalance[1] = (decoder->cfhddata.user_white_balance[1]+decoder->cfhddata.user_white_balance[2])/2.0;
									whitebalance[2] = decoder->cfhddata.user_white_balance[3];
								}


								if(encode_curve_type) //1 or 2
									encode_curvebase = (float)((decoder->cfhddata.encode_curve >> 8) & 0xff) / (float)(decoder->cfhddata.encode_curve & 0xff);
								else
								{
									encode_curve_type = 1;
									encode_curvebase = 90.0;
								}

								if(decode_curve_type) //1 or 2
									decode_curvebase = (float)((decoder->cfhddata.decode_curve >> 8) & 0xff) / (float)(decoder->cfhddata.decode_curve & 0xff);
								else
								{
									decode_curve_type = 1;
									decode_curvebase = 90.0;
								}


								for(j=0; j<2048; j++)
								{
									if(encode_curve_type == 1)
										curve2lin[j] = CURVE_LOG2LIN((float)j/2047.0,encode_curvebase);
									else
										curve2lin[j] = CURVE_GAM2LIN((float)j/2047.0,encode_curvebase);

								}

								for(j=-512; j<=2048; j++) // -1 to +4
								{
									if(encode_curve_type == CURVE_TYPE_LOG)
										lin2curve[j+512] = CURVE_LIN2LOG((float)j/512.0,encode_curvebase);
									else
										lin2curve[j+512] = CURVE_LIN2GAM((float)j/512.0,encode_curvebase);

								}
							}
						}*/
#endif


#if _THREADED
						TransformInverseSpatialUniversalThreadedToRow16u(decoder, frame, num_channels,
											(uint8_t *)decoder->RawBayer16, bayer_pitch*sizeof(PIXEL),
											info, chroma_offset, precision);
#else
						// Decode that last transform to rows of Bayer data (one row per channel)
						TransformInverseSpatialToRow16u(transform_array, frame, num_channels,
											decoder->RawBayer16, bayer_pitch*sizeof(PIXEL), info,
											&decoder->scratch, chroma_offset, precision);
#endif

						if(resolution == DECODED_RESOLUTION_FULL_DEBAYER &&
							(info->format < DECODED_FORMAT_BYR1 || info->format > DECODED_FORMAT_BYR4))
						{

#if _THREADED				//DemosaicRAW
							WORKER_THREAD_DATA *mailbox = &decoder->worker_thread.data;
	#if _DELAY_THREAD_START
							if(decoder->worker_thread.pool.thread_count == 0)
							{
								CreateLock(&decoder->worker_thread.lock);
								// Initialize the pool of transform worker threads
								ThreadPoolCreate(&decoder->worker_thread.pool,
												decoder->thread_cntrl.capabilities >> 16/*cpus*/,
												WorkerThreadProc,
												decoder);
							}
	#endif
							// Post a message to the mailbox
							mailbox->output = output;
							mailbox->pitch = pitch;
							memcpy(&mailbox->info, info, sizeof(FRAME_INFO));
							mailbox->jobType = JOB_TYPE_OUTPUT;

							// Set the work count to the number of rows to process
							ThreadPoolSetWorkCount(&decoder->worker_thread.pool, info->height);

							// Start the transform worker threads
							ThreadPoolSendMessage(&decoder->worker_thread.pool, THREAD_MESSAGE_START);

							// Wait for all of the worker threads to finish
							ThreadPoolWaitAllDone(&decoder->worker_thread.pool);

#else
							assert(0) // old code disabled
				/*			int bayer_format = decoder->cfhddata.bayer_format;
							unsigned char *outA8, *outB8;
							unsigned short *lineStartA16, *lineStartB16;
							unsigned short *lineA16, *lineB16;

						//	int stats1=0, stats2=0, statsd=0;
						//	double dstats1=0, dstats2=0, dstatsd=0;

							line = output;
							bayer_line = decoder->RawBayer16;
							for(y=0; y<info->height+DEMOSAIC_DELAYLINES; y++)
							{
								bayer_line = decoder->RawBayer16;
								bayer_line += bayer_pitch * y;

								if(y<info->height)
								{
									ColorDifference2Bayer(info->width,
										bayer_line, bayer_pitch, bayer_format);
								}

								if(y>=3+DEMOSAIC_DELAYLINES && y<info->height-3+DEMOSAIC_DELAYLINES) //middle scanline
								{
									unsigned short *delayptr = decoder->RawBayer16;
									delayptr += bayer_pitch * (y-DEMOSAIC_DELAYLINES);

									BayerRippleFilter(info->width,
										delayptr, bayer_pitch, bayer_format, decoder->RawBayer16);
								}

								if(y>=DEMOSAIC_DELAYLINES)
								{
									int delay_y = y - DEMOSAIC_DELAYLINES;
									unsigned short *sptr, scanline[8192*3];
									outA8 = line;
									line += pitch;
									outB8 = line;
									line += pitch;

									sptr = scanline;

									DebayerLine(info->width*2, info->height*2, delay_y*2,
										decoder->RawBayer16,  bayer_format, sptr, sharpening);

									for(x=0; x<info->width*2; x++)
									{
										outA8[2] = *sptr++>>8;
										outA8[1] = *sptr++>>8;
										outA8[0] = *sptr++>>8;
										outA8+=3;
									}
									for(x=0; x<info->width*2; x++)
									{
										outB8[2] = *sptr++>>8;
										outB8[1] = *sptr++>>8;
										outB8[0] = *sptr++>>8;
										outB8+=3;
									}
								}
							}*/
#endif // _THREADED
						}
						else


						if(format == DECODED_FORMAT_BYR2 || format == DECODED_FORMAT_BYR4)
						{
#if _THREADED
							WORKER_THREAD_DATA *mailbox = &decoder->worker_thread.data;

	#if _DELAY_THREAD_START
							if(decoder->worker_thread.pool.thread_count == 0)
							{
								CreateLock(&decoder->worker_thread.lock);
								// Initialize the pool of transform worker threads
								ThreadPoolCreate(&decoder->worker_thread.pool,
												decoder->thread_cntrl.capabilities >> 16/*cpus*/,
												WorkerThreadProc,
												decoder);
							}
	#endif
							// Post a message to the mailbox
							mailbox->output = output;
							mailbox->pitch = pitch;
							memcpy(&mailbox->info, info, sizeof(FRAME_INFO));
							mailbox->jobType = JOB_TYPE_OUTPUT;

							// Set the work count to the number of rows to process
							ThreadPoolSetWorkCount(&decoder->worker_thread.pool, info->height);

							// Start the transform worker threads
							ThreadPoolSendMessage(&decoder->worker_thread.pool, THREAD_MESSAGE_START);

							// Wait for all of the worker threads to finish
							ThreadPoolWaitAllDone(&decoder->worker_thread.pool);
#else
							assert(0) // old code disabled
						/*	{
								int bayer_format = decoder->cfhddata.bayer_format;
							//	int stats1=0, stats2=0, statsd=0;
							//	double dstats1=0, dstats2=0, dstatsd=0;
								line = output;
								bayer_line = decoder->RawBayer16;

								for(y=0; y<info->height; y++)
								{
									outA16 = (PIXEL16U *)line;
									line += pitch;
									outB16 = (PIXEL16U *)line;
									line += pitch;

									bayerptr = bayer_line;
									G = bayerptr;
									RG = G + bayer_pitch/4;
									BG = RG + bayer_pitch/4;
									GD = BG + bayer_pitch/4;
									for(x=0; x<info->width; x++)
									{
										int r,g,b,rg,bg,gd,g1,g2,y1,y2,u,v,dither;


										g = (*G++);
										rg = (*RG++);
										bg = (*BG++);
										gd = (*GD++) - 32768;

										r = ((rg - 32768)<<1) + g;
										b = ((bg - 32768)<<1) + g;
										g1 = g + gd;
										g2 = g - gd; //TODO:  Is there a DC offset to gd (causes a check in output )

									//	stats1+=g1;
									//	stats2+=g2;
									//	statsd+=gd;

										if(r < 0) r = 0;
										if(g1 < 0) g1 = 0;
										if(g2 < 0) g2 = 0;
										if(b < 0) b = 0;

										if(r > 0xffff) r = 0xffff;
										if(g1 > 0xffff) g1 = 0xffff;
										if(g2 > 0xffff) g2 = 0xffff;
										if(b > 0xffff) b = 0xffff;

										switch(bayer_format)
										{
										case BAYER_FORMAT_RED_GRN: //Red-grn phase
											*outA16++ = r;
											*outA16++ = g1;
											*outB16++ = g2;
											*outB16++ = b;
											break;
										case BAYER_FORMAT_GRN_RED:// grn-red
											*outA16++ = g1;
											*outA16++ = r;
											*outB16++ = b;
											*outB16++ = g2;
											break;
										case BAYER_FORMAT_GRN_BLU:
											*outA16++ = g1;
											*outA16++ = b;
											*outB16++ = r;
											*outB16++ = g2;
											break;
										case BAYER_FORMAT_BLU_GRN:
											*outA16++ = b;
											*outA16++ = g1;
											*outB16++ = g2;
											*outB16++ = r;
											break;
										}
									}

									bayer_line += bayer_pitch;
								}


								if(decoder->flags & DECODER_FLAGS_HIGH_QUALITY)
								{
									int bayer_format = decoder->cfhddata.bayer_format;

									for(y=2; y<info->height-3; y++)
									{
										int offset = pitch>>1;

										line = output; //0
										line += pitch * y * 2;

										// If on a red line, move to a blue line
										if(bayer_format == BAYER_FORMAT_GRN_RED || bayer_format == BAYER_FORMAT_RED_GRN)
											line -= pitch;


										{
											int offset = pitch>>1;
											outA16 = (PIXEL16U *)line;

											outA16++; //g //for BAYER_FORMAT_RED_GRN input
											outA16++; //b

											outA16++; //g
											outA16++; //b

											//point to green pixel with *outA16
											if(bayer_format == BAYER_FORMAT_GRN_RED || bayer_format == BAYER_FORMAT_GRN_BLU)
												outA16++;

											for(x=2; x<info->width-2; x++)
											{
												int mn,mx,g;
												int range = 8*256; //1<<11
												int shift = 11;
												int delta;
												int alpha;

												g =  *outA16;

												// lines below do not need to be tested for a corrected value
												mn = mx = outA16[offset+1];
												if(mn > outA16[offset-1]) mn = outA16[offset-1];
												if(mx < outA16[offset-1]) mx = outA16[offset-1];
												if((outA16[-offset-1] & 1)==0)

												{
													if(mn > outA16[-offset-1]) mn = outA16[-offset-1];
													if(mx < outA16[-offset-1]) mx = outA16[-offset-1];
												}
												if((outA16[-offset+1] & 1)==0)
												{
													if(mn > outA16[-offset+1]) mn = outA16[-offset+1];
													if(mx < outA16[-offset+1]) mx = outA16[-offset+1];
												}

												delta = mx - mn;

												if(delta < range && ((mn-range < g && g < mn) || (mx+range > g && g > mx)))
												{
													int gmn,gmx;

													gmn = gmx = g;
													if((outA16[-2*offset-2] & 1)==0)
													{
														if(gmn > outA16[-2*offset-2]) gmn = outA16[-2*offset-2];
														if(gmx < outA16[-2*offset-2]) gmx = outA16[-2*offset-2];
													}
													if((outA16[-2*offset] & 1)==0)
													{
														if(gmn > outA16[-2*offset]) gmn = outA16[-2*offset];
														if(gmx < outA16[-2*offset]) gmx = outA16[-2*offset];
													}
													if((outA16[-2*offset+2] & 1)==0)
													{
														if(gmn > outA16[-2*offset+2]) gmn = outA16[-2*offset+2];
														if(gmx < outA16[-2*offset+2]) gmx = outA16[-2*offset+2];
													}
													if((outA16[-2] & 1)==0)
													{
														if(gmn > outA16[-2]) gmn = outA16[-2];
														if(gmx < outA16[-2]) gmx = outA16[-2];
													}
													// lines below do not need to be tested for a corrected value
													if(gmn > outA16[2*offset-2]) gmn = outA16[2*offset-2];
													if(gmx < outA16[2*offset-2]) gmx = outA16[2*offset-2];
													if(gmn > outA16[2*offset]) gmn = outA16[2*offset];
													if(gmx < outA16[2*offset]) gmx = outA16[2*offset];
													if(gmn > outA16[2*offset+2]) gmn = outA16[2*offset+2];
													if(gmx < outA16[2*offset+2]) gmx = outA16[2*offset+2];
													if(gmn > outA16[2]) gmn = outA16[2];
													if(gmx < outA16[2]) gmx = outA16[2];


													if((gmx - gmn) < range)
													{
														alpha = range;//delta;

														if(g > mx)
														{
															alpha *= (g-mx); //max range
															alpha >>= shift;
														}
														else // g < mn
														{
															alpha *= (mn-g); //max range
															alpha >>= shift;
														}

														alpha *= alpha;
														alpha >>= shift;


													//	avg = (outA16[-offset-1] + outA16[offset-1] + outA16[-offset+1] + outA16[offset+1] + 2) >> 2;
													//	*outA16 = avg; //good
													//	*outA16 = mn; //spotty

														if( (abs(outA16[offset] - outA16[-offset]) < range)
															&& ((abs(outA16[1] - outA16[-1]) < range)))
														{
															int val = (alpha*g + (range - alpha)*((mn+mx)>>1))>>shift;
															if(val > 0xffff) val = 0xffff;
															if(val < 0) val = 0;
															val |= 1;
															*outA16 = val;

														//	*outA16 = ((mn+mx)>>1) | 1; // like avg but less compute
														}
													}
												}

												outA16++; //g
												outA16++; //b
											}
										}
									}
								}
							}*/
#endif
						}

						// Pack the rows of Bayer data (full resolution progressive) into BYR3 format?
						else if (format == DECODED_FORMAT_BYR3)
						{
							PIXEL16U *outR, *outG1, *outG2, *outB;
						//	int stats1=0, stats2=0, statsd=0;
						//	double dstats1=0, dstats2=0, dstatsd=0;

						//	#pragma omp parallel for
							for(y=0; y<info->height; y++)
							{

								uint8_t *line = output;
								PIXEL *bayerptr = (PIXEL *)decoder->RawBayer16;

								line += pitch*2*y;
								bayerptr += bayer_pitch * y;

								outR = (PIXEL16U *)line;
								outG1 = outR + (pitch/4);
								outG2 = outR + (pitch/4)*2;
								outB = outR + (pitch/4)*3;

								G = (PIXEL16U *)bayerptr;
								RG = G + bayer_pitch/4;
								BG = RG + bayer_pitch/4;
								GD = BG + bayer_pitch/4;

								// Pack the rows of Bayer components into the BYR3 pattern
								x = 0;
								{

									__m128i *G_128 = (__m128i *)G;
									__m128i *RG_128 = (__m128i *)RG;
									__m128i *BG_128 = (__m128i *)BG;
									__m128i *GD_128 = (__m128i *)GD;

									__m128i *outR_128 = (__m128i *)outR;
									__m128i *outG1_128 = (__m128i *)outG1;
									__m128i *outG2_128 = (__m128i *)outG2;
									__m128i *outB_128 = (__m128i *)outB;

									__m128i limiter = _mm_set1_epi16(0x7fff - 0x3ff);
									__m128i midpoint1 = _mm_set1_epi16(32768>>6);
									__m128i midpoint2 = _mm_set1_epi16(32768>>5);

									int column_step = 8;
									int post_column = (info->width) - ((info->width) % column_step);

									for (x=0; x < post_column; x += column_step)
									{
										__m128i r_128;
										__m128i g1_128;
										__m128i g2_128;
										__m128i b_128;

										__m128i g_128;
										__m128i rg_128;
										__m128i bg_128;
										__m128i gd_128;

										g_128 = _mm_load_si128(G_128++);
										rg_128 = _mm_load_si128(RG_128++);
										bg_128 = _mm_load_si128(BG_128++);
										gd_128 = _mm_load_si128(GD_128++);


										g_128 = _mm_srli_epi16(g_128, 6);
										rg_128 = _mm_srli_epi16(rg_128, 5);
										bg_128 = _mm_srli_epi16(bg_128, 5);
										gd_128 = _mm_srli_epi16(gd_128, 6);
										gd_128 = _mm_subs_epi16(gd_128, midpoint1);

										rg_128 = _mm_subs_epi16(rg_128, midpoint2);
										bg_128 = _mm_subs_epi16(bg_128, midpoint2);
										r_128 = _mm_adds_epi16(rg_128, g_128);
										b_128 = _mm_adds_epi16(bg_128, g_128);
										g1_128 = _mm_adds_epi16(g_128, gd_128);
										g2_128 = _mm_subs_epi16(g_128, gd_128);

										r_128 = _mm_adds_epi16(r_128, limiter);
										r_128 = _mm_subs_epu16(r_128, limiter);
										g1_128 = _mm_adds_epi16(g1_128, limiter);
										g1_128 = _mm_subs_epu16(g1_128, limiter);
										g2_128 = _mm_adds_epi16(g2_128, limiter);
										g2_128 = _mm_subs_epu16(g2_128, limiter);
										b_128 = _mm_adds_epi16(b_128, limiter);
										b_128 = _mm_subs_epu16(b_128, limiter);


										_mm_store_si128(outR_128++, r_128);
										_mm_store_si128(outG1_128++, g1_128);
										_mm_store_si128(outG2_128++, g2_128);
										_mm_store_si128(outB_128++, b_128);
									}

									G  = (PIXEL16U *)G_128;
									RG = (PIXEL16U *)RG_128;
									BG = (PIXEL16U *)BG_128;
									GD = (PIXEL16U *)GD_128;

									outR = (PIXEL16U *)outR_128;
									outG1 = (PIXEL16U *)outG1_128;
									outG2 = (PIXEL16U *)outG2_128;
									outB = (PIXEL16U *)outB_128;

								}

								for(; x<info->width; x++)
								{
									int r,g,b,rg,bg,gd,g1,g2;


									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);
									gd = (*GD++) - 32768;

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;
									g1 = g + gd;
									g2 = g - gd; //TODO:  Is there a DC offset to gd (causes a check in output )

									if(r < 0) r = 0;
									if(g1 < 0) g1 = 0;
									if(g2 < 0) g2 = 0;
									if(b < 0) b = 0;

									if(r > 0xffff) r = 0xffff;
									if(g1 > 0xffff) g1 = 0xffff;
									if(g2 > 0xffff) g2 = 0xffff;
									if(b > 0xffff) b = 0xffff;

									//Red-grn phase
									*outR++ = r>>6;
									*outG1++ = g1>>6;
									*outG2++ = g2>>6;
									*outB++ = b>>6;
								}
							}
						}

						// Pack the rows of Bayer data (full resolution progressive) into BYR4 format?
						else if (format == DECODED_FORMAT_BYR4)
						{
							int bayer_format = decoder->cfhddata.bayer_format;
							line = output;
							bayer_line = decoder->RawBayer16;

							for(y=0; y<info->height; y++)
							{
								outA16 = (PIXEL16U *)line;
								line += pitch;
								outB16 = (PIXEL16U *)line;
								line += pitch;

								bayerptr = bayer_line;
								G = bayerptr;
								RG = G + bayer_pitch/4;
								BG = RG + bayer_pitch/4;
								GD = BG + bayer_pitch/4;
								for(x=0; x<info->width; x++)
								{
									//int r,g,b,rg,bg,gd,g1,g2,y1,y2,u,v,dither;
									int32_t r, g, b, rg, bg, gd, g1, g2;

									// The output of the inverse transform is unsigned 16-bit integers
									const int midpoint = 32768;

									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);
									gd = (*GD++) - midpoint;

									r = ((rg - midpoint)<<1) + g;
									b = ((bg - midpoint)<<1) + g;
									g1 = g + gd;
									g2 = g - gd;

									r = SATURATE_16U(r);
									g1 = SATURATE_16U(g1);
									g2 = SATURATE_16U(g2);
									b = SATURATE_16U(b);

								//	stats1+=g1;
								//	stats2+=g2;
								//	statsd+=gd;

									switch(bayer_format)
									{
									case BAYER_FORMAT_RED_GRN: //Red-grn phase
										*outA16++ = r;
										*outA16++ = g1;
										*outB16++ = g2;
										*outB16++ = b;
										break;
									case BAYER_FORMAT_GRN_RED:// grn-red
										*outA16++ = g1;
										*outA16++ = r;
										*outB16++ = b;
										*outB16++ = g2;
										break;
									case BAYER_FORMAT_GRN_BLU:
										*outA16++ = g1;
										*outA16++ = b;
										*outB16++ = r;
										*outB16++ = g2;
										break;
									case BAYER_FORMAT_BLU_GRN:
										*outA16++ = b;
										*outA16++ = g1;
										*outB16++ = g2;
										*outB16++ = r;
										break;

									default:
										// Unsupported Bayer format
										assert(0);
										*outA16++ = 0;
										*outA16++ = 0;
										*outB16++ = 0;
										*outB16++ = 0;
										break;
									}
								}

								bayer_line += bayer_pitch;
							}


							if(decoder->flags & DECODER_FLAGS_HIGH_QUALITY)
							{
								for(y=2; y<info->height-3; y++)
								{
									//int offset = pitch>>1;

									line = output; //0
									line += pitch * y * 2;

									// If on a red line, move to a blue line
									if(bayer_format == BAYER_FORMAT_GRN_RED || bayer_format == BAYER_FORMAT_RED_GRN)
										line -= pitch;


									{
										int offset = pitch>>1;
										outA16 = (PIXEL16U *)line;

										outA16++; //g //for BAYER_FORMAT_RED_GRN input
										outA16++; //b

										outA16++; //g
										outA16++; //b

										//point to green pixel with *outA16
										if(bayer_format == BAYER_FORMAT_GRN_RED || bayer_format == BAYER_FORMAT_GRN_BLU)
											outA16++;



										for(x=2; x<info->width-2; x++)
										{
											int mn,mx,g;
											int range = 8*256; //1<<11
											int shift = 11;
											int delta;
											int alpha;

											g =  *outA16;

											// lines below do not need to be tested for a corrected value
											mn = mx = outA16[offset+1];
											if(mn > outA16[offset-1]) mn = outA16[offset-1];
											if(mx < outA16[offset-1]) mx = outA16[offset-1];
											if((outA16[-offset-1] & 1)==0)
											{
												if(mn > outA16[-offset-1]) mn = outA16[-offset-1];
												if(mx < outA16[-offset-1]) mx = outA16[-offset-1];
											}
											if((outA16[-offset+1] & 1)==0)
											{
												if(mn > outA16[-offset+1]) mn = outA16[-offset+1];
												if(mx < outA16[-offset+1]) mx = outA16[-offset+1];
											}

											delta = mx - mn;

											if(delta < range && ((mn-range < g && g < mn) || (mx+range > g && g > mx)))
											{
												int gmn,gmx;

												gmn = gmx = g;
												if((outA16[-2*offset-2] & 1)==0)
												{
													if(gmn > outA16[-2*offset-2]) gmn = outA16[-2*offset-2];
													if(gmx < outA16[-2*offset-2]) gmx = outA16[-2*offset-2];
												}
												if((outA16[-2*offset] & 1)==0)
												{
													if(gmn > outA16[-2*offset]) gmn = outA16[-2*offset];
													if(gmx < outA16[-2*offset]) gmx = outA16[-2*offset];
												}
												if((outA16[-2*offset+2] & 1)==0)
												{
													if(gmn > outA16[-2*offset+2]) gmn = outA16[-2*offset+2];
													if(gmx < outA16[-2*offset+2]) gmx = outA16[-2*offset+2];
												}
												if((outA16[-2] & 1)==0)
												{
													if(gmn > outA16[-2]) gmn = outA16[-2];
													if(gmx < outA16[-2]) gmx = outA16[-2];
												}
												// lines below do not need to be tested for a corrected value
												if(gmn > outA16[2*offset-2]) gmn = outA16[2*offset-2];
												if(gmx < outA16[2*offset-2]) gmx = outA16[2*offset-2];
												if(gmn > outA16[2*offset]) gmn = outA16[2*offset];
												if(gmx < outA16[2*offset]) gmx = outA16[2*offset];
												if(gmn > outA16[2*offset+2]) gmn = outA16[2*offset+2];
												if(gmx < outA16[2*offset+2]) gmx = outA16[2*offset+2];
												if(gmn > outA16[2]) gmn = outA16[2];
												if(gmx < outA16[2]) gmx = outA16[2];


												if((gmx - gmn) < range)
												{
													alpha = range;//delta;

													if(g > mx)
													{
														alpha *= (g-mx); //max range
														alpha >>= shift;
													}
													else // g < mn
													{
														alpha *= (mn-g); //max range
														alpha >>= shift;
													}

													alpha *= alpha;
													alpha >>= shift;


												//	avg = (outA16[-offset-1] + outA16[offset-1] + outA16[-offset+1] + outA16[offset+1] + 2) >> 2;
												//	*outA16 = avg; //good
												//	*outA16 = mn; //spotty

													if( (abs(outA16[offset] - outA16[-offset]) < range)
														&& ((abs(outA16[1] - outA16[-1]) < range)))
													{
														int val = (alpha*g + (range - alpha)*((mn+mx)>>1))>>shift;
														if(val > 0xffff) val = 0xffff;
														if(val < 0) val = 0;
														val |= 1;
														*outA16 = val;

													//	*outA16 = ((mn+mx)>>1) | 1; // like avg but less compute
													}
												}
											}

											outA16++; //g
											outA16++; //b
										}
									}
								}


							}
							// Linear restore
							{
								unsigned short *buff = (unsigned short *)output;
								//static int pos = 0;
								for(y=0; y<info->height*2; y++)
								{
									for(x=0; x<info->width*2; x++)
									{
										float val = (float)buff[y*info->width*2 + x]/65535.0f;
										float encode_curvebase = 90.0;
										int encode_curve_type = CURVE_TYPE_LOG;
										int encode_curve_neg;

										if((decoder->cfhddata.encode_curve)>>16) //1 or 2
										{
											encode_curve_type = (decoder->cfhddata.encode_curve)>>16;
											if(encode_curve_type & CURVE_TYPE_EXTENDED)
												encode_curvebase = (float)(decoder->cfhddata.encode_curve & 0xffff); // use all 16-bits for larger log bases
											else
												encode_curvebase = (float)((decoder->cfhddata.encode_curve >> 8) & 0xff) / (float)(decoder->cfhddata.encode_curve & 0xff);			
										}

										if(encode_curvebase == 1.0 && encode_curve_type <= CURVE_TYPE_LINEAR)
											encode_curve_type = CURVE_TYPE_LINEAR;
										
										encode_curve_neg = encode_curve_type & CURVE_TYPE_NEGATIVE;

										switch(encode_curve_type & CURVE_TYPE_MASK)
										{
										case CURVE_TYPE_LOG:
											val = CURVE_LOG2LIN(val,encode_curvebase);
											break;

										case CURVE_TYPE_GAMMA:
											val = CURVE_GAM2LIN(val,encode_curvebase);
											break;

										case CURVE_TYPE_CINEON:
											val = CURVE_CINEON2LIN(val,encode_curvebase);
											break;

										case CURVE_TYPE_CINE985:
											val = CURVE_CINE9852LIN(val,encode_curvebase);
											break;

										case CURVE_TYPE_PARA:
											val = CURVE_PARA2LIN(val,(int)((decoder->cfhddata.encode_curve >> 8) & 0xff), (int)(decoder->cfhddata.encode_curve & 0xff));
											break;

										case CURVE_TYPE_CSTYLE:
											val = CURVE_CSTYLE2LIN((float)val,(int)((decoder->cfhddata.encode_curve >> 8) & 0xff));
											break;
											
										case CURVE_TYPE_SLOG:
											val = CURVE_SLOG2LIN((float)val);
											break;

										case CURVE_TYPE_LOGC:
											val = CURVE_LOGC2LIN((float)val);
											break;

										case CURVE_TYPE_LINEAR:
										default:
											break;
										}

										buff[y*info->width*2 + x] = (int)(val*4095.0);
									}
								}
							}
						}
						else
						{
#if _THREADED
							WORKER_THREAD_DATA *mailbox = &decoder->worker_thread.data;

	#if _DELAY_THREAD_START
							if(decoder->worker_thread.pool.thread_count == 0)
							{
								CreateLock(&decoder->worker_thread.lock);
								// Initialize the pool of transform worker threads
								ThreadPoolCreate(&decoder->worker_thread.pool,
												decoder->thread_cntrl.capabilities >> 16/*cpus*/,
												WorkerThreadProc,
												decoder);
							}
	#endif
							// Post a message to the mailbox
							mailbox->output = output;
							mailbox->pitch = pitch;
							memcpy(&mailbox->info, info, sizeof(FRAME_INFO));
							mailbox->jobType = JOB_TYPE_OUTPUT;

							// Set the work count to the number of rows to process
							ThreadPoolSetWorkCount(&decoder->worker_thread.pool, info->height);

							// Start the transform worker threads
							ThreadPoolSendMessage(&decoder->worker_thread.pool, THREAD_MESSAGE_START);

							// Wait for all of the worker threads to finish
							ThreadPoolWaitAllDone(&decoder->worker_thread.pool);
#else
							//unsigned short scanline[8192*3],*sptr;
							//unsigned short scanline2[8192*3],*sptr2;
							unsigned short *scanline,*sptr;
							unsigned short *scanline2,*sptr2;
						    char *buffer = decoder->scratch.free_ptr;
							size_t buffer_size = decoder->scratch.free_size;

							uint8_t *outyuv,*line = output;
							PIXEL *bayerptr;
							int x,y;

							if(buffer_size < info->width * 2 * 3 * 2)
								assert(0); // not enough memory

							scanline = (unsigned short *)buffer;
							buffer += info->width * 2 * 3;
							scanline2 = (unsigned short *)buffer;

							line = output;
							bayer_line = decoder->RawBayer16;

							for(y=0; y<info->height; y++)
							{
								int r,g,b,rg,bg,y1,y2,u,v;
								int r1,g1,b1;
								int i;

								__m128i gggggggg,ggggggg2,rgrgrgrg,bgbgbgbg;
								__m128i rrrrrrrr,bbbbbbbb;
								__m128i mid8192 = _mm_set1_epi16(8192);
								__m128i mid16384 = _mm_set1_epi16(16384);
								__m128i mid32768 = _mm_set1_epi16(32768);

								__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-0x3fff);
								int sse2width = info->width & 0xfff8;

								bayerptr = bayer_line;
								G = bayerptr;
								RG = G + bayer_pitch/4;
								BG = RG + bayer_pitch/4;
								GD = BG + bayer_pitch/4;

								sptr = scanline;



								x = 0;
								for(; x<sse2width; x+=8)
								{
									gggggggg = _mm_loadu_si128((__m128i *)G); G+=8;
									rgrgrgrg = _mm_loadu_si128((__m128i *)RG); RG+=8;
									bgbgbgbg = _mm_loadu_si128((__m128i *)BG); BG+=8;


									ggggggg2 = _mm_srli_epi16(gggggggg, 2);// 0-16383 14bit unsigned
									rgrgrgrg = _mm_srli_epi16(rgrgrgrg, 2);// 14bit unsigned
									bgbgbgbg = _mm_srli_epi16(bgbgbgbg, 2);// 14bit unsigned

									rrrrrrrr = _mm_subs_epi16(rgrgrgrg, mid8192);// -8191 to 8191 14bit signed
									rrrrrrrr = _mm_slli_epi16(rrrrrrrr, 1);		// -16382 to 16382 15bit signed
									rrrrrrrr = _mm_adds_epi16(rrrrrrrr, ggggggg2); // -16382 to 32767

									bbbbbbbb = _mm_subs_epi16(bgbgbgbg, mid8192);// -8191 to 8191 14bit signed
									bbbbbbbb = _mm_slli_epi16(bbbbbbbb, 1);		// -16382 to 16382 15bit signed
									bbbbbbbb = _mm_adds_epi16(bbbbbbbb, ggggggg2); // -16382 to 32767

									//limit to 0 to 16383
									rrrrrrrr = _mm_adds_epi16(rrrrrrrr, overflowprotectRGB_epi16);
									rrrrrrrr = _mm_subs_epu16(rrrrrrrr, overflowprotectRGB_epi16);

									//limit to 0 to 16383
									bbbbbbbb = _mm_adds_epi16(bbbbbbbb, overflowprotectRGB_epi16);
									bbbbbbbb = _mm_subs_epu16(bbbbbbbb, overflowprotectRGB_epi16);

									rrrrrrrr = _mm_slli_epi16(rrrrrrrr, 2); // restore to 0 to 65535
									bbbbbbbb = _mm_slli_epi16(bbbbbbbb, 2); // restore to 0 to 65535


									*sptr++ = _mm_extract_epi16(rrrrrrrr, 0);
									*sptr++ = _mm_extract_epi16(gggggggg, 0);
									*sptr++ = _mm_extract_epi16(bbbbbbbb, 0);

									*sptr++ = _mm_extract_epi16(rrrrrrrr, 1);
									*sptr++ = _mm_extract_epi16(gggggggg, 1);
									*sptr++ = _mm_extract_epi16(bbbbbbbb, 1);

									*sptr++ = _mm_extract_epi16(rrrrrrrr, 2);
									*sptr++ = _mm_extract_epi16(gggggggg, 2);
									*sptr++ = _mm_extract_epi16(bbbbbbbb, 2);

									*sptr++ = _mm_extract_epi16(rrrrrrrr, 3);
									*sptr++ = _mm_extract_epi16(gggggggg, 3);
									*sptr++ = _mm_extract_epi16(bbbbbbbb, 3);

									*sptr++ = _mm_extract_epi16(rrrrrrrr, 4);
									*sptr++ = _mm_extract_epi16(gggggggg, 4);
									*sptr++ = _mm_extract_epi16(bbbbbbbb, 4);

									*sptr++ = _mm_extract_epi16(rrrrrrrr, 5);
									*sptr++ = _mm_extract_epi16(gggggggg, 5);
									*sptr++ = _mm_extract_epi16(bbbbbbbb, 5);

									*sptr++ = _mm_extract_epi16(rrrrrrrr, 6);
									*sptr++ = _mm_extract_epi16(gggggggg, 6);
									*sptr++ = _mm_extract_epi16(bbbbbbbb, 6);

									*sptr++ = _mm_extract_epi16(rrrrrrrr, 7);
									*sptr++ = _mm_extract_epi16(gggggggg, 7);
									*sptr++ = _mm_extract_epi16(bbbbbbbb, 7);
								}

								for(; x<info->width; x++)
								{
									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;

									if(r < 0) r = 0;  if(r > 0xffff) r = 0xffff;
									if(g < 0) g = 0;  if(g > 0xffff) g = 0xffff;
									if(b < 0) b = 0;  if(b > 0xffff) b = 0xffff;

									*sptr++ = r;
									*sptr++ = g;
									*sptr++ = b;
								}

								{
									int flags = 0;
									int whitebitdepth = 16;

									sptr = scanline;
									if(decoder->apply_color_active_metadata)
										sptr = ApplyActiveMetaData(decoder, info->width, 1, y, scanline, scanline2,
											info->format, &whitebitdepth, &flags);

									ConvertLinesToOutput(decoder, info->width, 1, sptr, line, pitch,
										info->format, whitebitdepth, flags);
								}

								line += pitch;
								bayer_line += bayer_pitch;
							}
#endif
						}
						/* // switch to using the ApplyActiveMetaData() and ConvertLinesToOutput() calls - DAN20071201

						// Pack the rows of Bayer data (full resolution progressive) into BYR2 format?
						else if (format == DECODED_FORMAT_YUYV)
						{
							line = output;
							bayer_line = decoder->RawBayer16;


							scale = 256.0;

							y_rmult = ((rgb2yuv[0][0]) * scale);
							y_gmult = ((rgb2yuv[0][1]) * scale);
							y_bmult = ((rgb2yuv[0][2]) * scale);
							y_offset= ((rgb2yuv[0][3]) * scale);

							u_rmult = ((rgb2yuv[1][0]) * scale);
							u_gmult = ((rgb2yuv[1][1]) * scale);
							u_bmult = ((rgb2yuv[1][2]) * scale);
							u_offset= ((rgb2yuv[1][3]) * scale);

							v_rmult = ((rgb2yuv[2][0]) * scale);
							v_gmult = ((rgb2yuv[2][1]) * scale);
							v_bmult = ((rgb2yuv[2][2]) * scale);
							v_offset= ((rgb2yuv[2][3]) * scale);


							r_rmult= (mtrx[0][0] * scale * whitebalance[0]);
							r_gmult= (mtrx[0][1] * scale * whitebalance[1]);
							r_bmult= (mtrx[0][2] * scale * whitebalance[2]);
							r_offset= (mtrx[0][3] * scale);

							g_rmult= (mtrx[1][0] * scale * whitebalance[0]);
							g_gmult= (mtrx[1][1] * scale * whitebalance[1]);
							g_bmult= (mtrx[1][2] * scale * whitebalance[2]);
							g_offset= (mtrx[1][3] * scale);

							b_rmult= (mtrx[2][0] * scale * whitebalance[0]);
							b_gmult= (mtrx[2][1] * scale * whitebalance[1]);
							b_bmult= (mtrx[2][2] * scale * whitebalance[2]);
							b_offset= (mtrx[2][3] * scale);


							for(y=0; y<info->height; y++)
							{
								outyuv = line;
								bayerptr = bayer_line;
								G = bayerptr;
								RG = G + bayer_pitch/4;
								BG = RG + bayer_pitch/4;
								for(x=0; x<info->width; x+=2)
								{
									int r,g,b,r1,g1,b1,rg,bg,y1,y2,u,v,dither;


									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;

								//	dither = (rand() & 65535)<<1;


									if(matrix_non_unity)
									{
										//TODO : need on convert to linear first.

										r1= (( r_rmult * r + r_gmult * g + r_bmult * b + r_offset)>>8);
										g1= (( g_rmult * r + g_gmult * g + g_bmult * b + g_offset)>>8);
										b1= (( b_rmult * r + b_gmult * g + b_bmult * b + b_offset)>>8);

										//TODO : need on convert back to log/display curve.

										if(r1 < 0) r1 = 0;
										if(r1 > 65535) r1 = 65535;
										if(g1 < 0) g1 = 0;
										if(g1 > 65535) g1 = 65535;
										if(b1 < 0) b1 = 0;
										if(b1 > 65535) b1 = 65535;
									}
									else
									{
										r1 = r;
										g1 = g;
										b1 = b;
									}

									y1= ( y_rmult * r1 + y_gmult * g1 + y_bmult * b1 + 32768)>>16;
									u = (-u_rmult * r1 - u_gmult * g1 + u_bmult * b1 + 32768)>>16;
									v = ( v_rmult * r1 - v_gmult * g1 - v_bmult * b1 + 32768)>>16;


									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;

								//	dither = (rand() & 65535)<<1;

									if(matrix_non_unity)
									{
										//TODO : need on convert to linear first.

										r1= (( r_rmult * r + r_gmult * g + r_bmult * b + r_offset)>>8);
										g1= (( g_rmult * r + g_gmult * g + g_bmult * b + g_offset)>>8);
										b1= (( b_rmult * r + b_gmult * g + b_bmult * b + b_offset)>>8);

										//TODO : need on convert back to log/display curve.

										if(r1 < 0) r1 = 0;
										if(r1 > 65535) r1 = 65535;
										if(g1 < 0) g1 = 0;
										if(g1 > 65535) g1 = 65535;
										if(b1 < 0) b1 = 0;
										if(b1 > 65535) b1 = 65535;
									}
									else
									{
										r1 = r;
										g1 = g;
										b1 = b;
									}

									y2 = ( y_rmult * r1 + y_gmult * g1 + y_bmult * b1 + 32768)>>16;
									u += (-u_rmult * r1 - u_gmult * g1 + u_bmult * b1 + 32768)>>16;
									v += ( v_rmult * r1 - v_gmult * g1 - v_bmult * b1 + 32768)>>16;

									u >>= 1;
									v >>= 1;

									y1 += y_offset;
									y2 += y_offset;
									u += u_offset;
									v += v_offset;

									if(y1 < 0) y1 = 0;
									if(y1 > 255) y1 = 255;
									if(y2 < 0) y2 = 0;
									if(y2 > 255) y2 = 255;
									if(u < 0) u = 0;
									if(u > 255) u = 255;
									if(v < 0) v = 0;
									if(v > 255) v = 255;


									*outyuv++ = y1;
									*outyuv++ = u;
									*outyuv++ = y2;
									*outyuv++ = v;
								}
								line += pitch;
								bayer_line += bayer_pitch;
							}
						}
						else if (format == DECODED_FORMAT_YU64)
						{
							int shift = 14;
							PIXEL16U *outyuv64;
							line = output;
							bayer_line = decoder->RawBayer16;


							scale = 16384.0;
							//_mm_empty();	// Clear the mmx register state


							y_rmult = ((rgb2yuv[0][0]) * scale);
							y_gmult = ((rgb2yuv[0][1]) * scale);
							y_bmult = ((rgb2yuv[0][2]) * scale);
							y_offset= ((rgb2yuv[0][3]) * scale * 4.0);

							u_rmult = ((rgb2yuv[1][0]) * scale);
							u_gmult = ((rgb2yuv[1][1]) * scale);
							u_bmult = ((rgb2yuv[1][2]) * scale);
							u_offset= ((rgb2yuv[1][3]) * scale * 4.0);

							v_rmult = ((rgb2yuv[2][0]) * scale);
							v_gmult = ((rgb2yuv[2][1]) * scale);
							v_bmult = ((rgb2yuv[2][2]) * scale);
							v_offset= ((rgb2yuv[2][3]) * scale * 4.0);


							scale = 4096.0;
							r_rmult= (mtrx[0][0] * scale * whitebalance[0]);
							r_gmult= (mtrx[0][1] * scale * whitebalance[1]);
							r_bmult= (mtrx[0][2] * scale * whitebalance[2]);
							r_offset= (mtrx[0][3] * scale);

							g_rmult= (mtrx[1][0] * scale * whitebalance[0]);
							g_gmult= (mtrx[1][1] * scale * whitebalance[1]);
							g_bmult= (mtrx[1][2] * scale * whitebalance[2]);
							g_offset= (mtrx[1][3] * scale);

							b_rmult= (mtrx[2][0] * scale * whitebalance[0]);
							b_gmult= (mtrx[2][1] * scale * whitebalance[1]);
							b_bmult= (mtrx[2][2] * scale * whitebalance[2]);
							b_offset= (mtrx[2][3] * scale);



							y_offset += 26;
							u_offset += 26;
							v_offset += 26;


							for(y=0; y<info->height; y++)
							{
								outyuv64 = (PIXEL16U *)line;
								bayerptr = bayer_line;
								G = bayerptr;
								RG = G + bayer_pitch/4;
								BG = RG + bayer_pitch/4;
								for(x=0; x<info->width; x+=2)
								{
									int r,g,b,r1,g1,b1,rg,bg,y1,y2,u,v,dither;


									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;

								//	dither = (rand() & 65535)<<1;

									if(matrix_non_unity)
									{
										//TODO : need on convert to linear first.

										r1= (( r_rmult * r + r_gmult * g + r_bmult * b + r_offset)>>12);
										g1= (( g_rmult * r + g_gmult * g + g_bmult * b + g_offset)>>12);
										b1= (( b_rmult * r + b_gmult * g + b_bmult * b + b_offset)>>12);

										//TODO : need on convert back to log/display curve.

										if(r1 < 0) r1 = 0;
										if(r1 > 65535) r1 = 65535;
										if(g1 < 0) g1 = 0;
										if(g1 > 65535) g1 = 65535;
										if(b1 < 0) b1 = 0;
										if(b1 > 65535) b1 = 65535;
									}
									else
									{
										r1 = r;
										g1 = g;
										b1 = b;
									}

									y1= (( y_rmult * r1 + y_gmult * g1 + y_bmult * b1)>>shift) + y_offset;
									u = (( u_rmult * r1 + u_gmult * g1 + u_bmult * b1)>>shift);
									v = (( v_rmult * r1 + v_gmult * g1 + v_bmult * b1)>>shift);

									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;

								//	dither = (rand() & 65535)<<1;

									if(matrix_non_unity)
									{
										//TODO : need on convert to linear first.

										r1= (( r_rmult * r + r_gmult * g + r_bmult * b + r_offset)>>12);
										g1= (( g_rmult * r + g_gmult * g + g_bmult * b + g_offset)>>12);
										b1= (( b_rmult * r + b_gmult * g + b_bmult * b + b_offset)>>12);

										//TODO : need on convert back to log/display curve.

										if(r1 < 0) r1 = 0;
										if(r1 > 65535) r1 = 65535;
										if(g1 < 0) g1 = 0;
										if(g1 > 65535) g1 = 65535;
										if(b1 < 0) b1 = 0;
										if(b1 > 65535) b1 = 65535;
									}
									else
									{
										r1 = r;
										g1 = g;
										b1 = b;
									}

									y2= (( y_rmult * r1 + y_gmult * g1 + y_bmult * b1)>>shift) + y_offset;
									u+= (( u_rmult * r1 + u_gmult * g1 + u_bmult * b1)>>shift);
									v+= (( v_rmult * r1 + v_gmult * g1 + v_bmult * b1)>>shift);

									u >>= 1;
									v >>= 1;

									u += u_offset;
									v += v_offset;

									if(y1 < 0) y1 = 0;
									if(y1 > 65535) y1 = 65535;
									if(y2 < 0) y2 = 0;
									if(y2 > 65535) y2 = 65535;
									if(u < 0) u = 0;
									if(u > 65535) u = 65535;
									if(v < 0) v = 0;
									if(v > 65535) v = 65535;


									*outyuv64++ = y1;
									*outyuv64++ = v;
									*outyuv64++ = y2;
									*outyuv64++ = u;
								}
								line += pitch;
								bayer_line += bayer_pitch;
							}
						}
						else //RGBs
						{
							line = output;
							bayer_line = decoder->RawBayer16;

							scale = 256.0;

							r_rmult = (mtrx[0][0]) * scale * whitebalance[0];
							r_gmult = (mtrx[0][1]) * scale * whitebalance[1];
							r_bmult = (mtrx[0][2]) * scale * whitebalance[2];
							r_offset= (mtrx[0][3]) * scale;

							g_rmult = (mtrx[1][0]) * scale * whitebalance[0];
							g_gmult = (mtrx[1][1]) * scale * whitebalance[1];
							g_bmult = (mtrx[1][2]) * scale * whitebalance[2];
							g_offset= (mtrx[1][3]) * scale;

							b_rmult = (mtrx[2][0]) * scale * whitebalance[0];
							b_gmult = (mtrx[2][1]) * scale * whitebalance[1];
							b_bmult = (mtrx[2][2]) * scale * whitebalance[2];
							b_offset= (mtrx[2][3]) * scale;


							for(y=0; y<info->height; y++)
							{
								int i,noisearray[32];
								outyuv = line;
								bayerptr = bayer_line;
								G = bayerptr;
								RG = G + bayer_pitch/4;
								BG = RG + bayer_pitch/4;
								GD = RG + bayer_pitch/4;

								for(i=0; i<32; i++)
								{
									noisearray[i] = (rand() & 127);
								}

								if(info->format == DECODED_FORMAT_RGB32)
								{
									for(x=0; x<info->width; x++)
									{
										int R1,G1,B1;
										int rnd = noisearray[x&31];
									//	*ptr++ = *bayerptr++ >> 8;
									//	*ptr++ = 0x80;
									//	*ptr++ = *bayerptr++ >> 8;
									//	*ptr++ = 0x80;

										int r,g,b,g1,g2,gdiff,y1,y2,u,v;

									//	g = (g1+g2)>>1;
									//	*g_row_ptr++ = g;
									//	*rg_row_ptr++ = (r-g+256)>>1;
									//	*bg_row_ptr++ = (b-g+256)>>1;
									//	*gdiff_row_ptr++ = (g1-g2+256)>>1;

										g = ((*G++)>>1);
										r = ((*RG++ + 64)>>0)-(256<<7)+g;
										b = ((*BG++ + 64)>>0)-(256<<7)+g;
									//	gdiff = ((*GD++ + 64)>>7)-256+g;

										if(matrix_non_unity)
										{
											//TODO : need on convert to linear first.

											R1 = ((r*r_rmult + g*r_gmult + b*r_bmult + r_offset)>>8) + rnd;
											G1 = ((r*g_rmult + g*g_gmult + b*g_bmult + g_offset)>>8) + rnd;
											B1 = ((r*b_rmult + g*b_gmult + b*b_bmult + b_offset)>>8) + rnd;

											//TODO : need on convert back to log/display curve.
										}
										else
										{
											R1 = r + rnd;
											G1 = g + rnd;
											B1 = b + rnd;
										}

										R1 >>= 7;
										G1 >>= 7;
										B1 >>= 7;

										if(R1 < 0) R1 = 0;
										if(R1 > 255) R1 = 255;
										if(G1 < 0) G1 = 0;
										if(G1 > 255) G1 = 255;
										if(B1 < 0) B1 = 0;
										if(B1 > 255) B1 = 255;


										*outyuv++ = B1;
										*outyuv++ = G1;
										*outyuv++ = R1;
										*outyuv++ = 255;
									}
								}
								else
								{
									for(x=0; x<info->width; x++)
									{
										int R1,G1,B1;
										int rnd = noisearray[x&31];
									//	*ptr++ = *bayerptr++ >> 8;
									//	*ptr++ = 0x80;
									//	*ptr++ = *bayerptr++ >> 8;
									//	*ptr++ = 0x80;

										int r,g,b,g1,g2,gdiff,y1,y2,u,v;
										//g = (g1+g2)>>1;
									//	*g_row_ptr++ = g;
									//	*rg_row_ptr++ = (r-g+256)>>1;
									//	*bg_row_ptr++ = (b-g+256)>>1;
									//	*gdiff_row_ptr++ = (g1-g2+256)>>1;

										g = ((*G++)>>1);
										r = ((*RG++ + 64)>>0)-(256<<7)+g;
										b = ((*BG++ + 64)>>0)-(256<<7)+g;
									//	gdiff = ((*GD++ + 64)>>7)-256+g;

										if(matrix_non_unity)
										{
											//TODO: Need to convert to linear first.

											R1 = ((r*r_rmult + g*r_gmult + b*r_bmult + r_offset)>>8) + rnd;
											G1 = ((r*g_rmult + g*g_gmult + b*g_bmult + g_offset)>>8) + rnd;
											B1 = ((r*b_rmult + g*b_gmult + b*b_bmult + b_offset)>>8) + rnd;

											//TODO: Need to convert back to log/display curve.
										}
										else
										{
											R1 = r + rnd;
											G1 = g + rnd;
											B1 = b + rnd;
										}

										R1 >>= 7;
										G1 >>= 7;
										B1 >>= 7;

										if(R1 < 0) R1 = 0;
										if(R1 > 255) R1 = 255;
										if(G1 < 0) G1 = 0;
										if(G1 > 255) G1 = 255;
										if(B1 < 0) B1 = 0;
										if(B1 > 255) B1 = 255;


										*outyuv++ = B1;
										*outyuv++ = G1;
										*outyuv++ = R1;
									}
								}

								line += pitch;
								bayer_line += bayer_pitch;
							}
						}
						*/
						//MEMORY_ALIGNED_FREE(RawBayer16);
					}
				}
				else
				if((decoder->codec.encoded_format == ENCODED_FORMAT_RGB_444) ||
					(decoder->codec.encoded_format == ENCODED_FORMAT_RGBA_4444))
				{
					int precision = codec->precision;
					if(decoder->RawBayer16 == NULL)
					{
#if _ALLOCATOR
						ALLOCATOR *allocator = decoder->allocator;
						size_t size = info->width*info->height*num_channels*sizeof(PIXEL);

						decoder->RawBayer16 =
							(PIXEL16U *)AllocAligned(allocator, size, 16);
#else
						decoder->RawBayer16 =
							(PIXEL16U *)MEMORY_ALIGNED_ALLOC(info->width*info->height*num_channels*sizeof(PIXEL), 16);
#endif
						decoder->RawBayerSize = info->width*info->height*num_channels*sizeof(PIXEL);
					}

//#ifdef SHARPENING
					if(decoder->RGBFilterBuffer16 == NULL)
					{
						int frame_size = info->width*decoded_height*4*3*sizeof(PIXEL);
						if(decoder->codec.encoded_format == ENCODED_FORMAT_RGBA_4444 && ALPHAOUTPUT(decoder->frame.format))
							frame_size = info->width*decoded_height*4*4*sizeof(PIXEL);
#if _ALLOCATOR
						{
							ALLOCATOR *allocator = decoder->allocator;
							decoder->RGBFilterBuffer16 =
								(PIXEL16U *)AllocAligned(allocator, frame_size, 16);
						}
#else
						decoder->RGBFilterBuffer16 =
							(PIXEL16U *)MEMORY_ALIGNED_ALLOC(frame_size, 16);
#endif
						decoder->RGBFilterBufferSize = frame_size;
					}
//#endif

					if(decoder->RawBayer16 == NULL || decoder->RGBFilterBuffer16 == NULL)
					{
						decoder->error = CODEC_ERROR_MEMORY_ALLOC;
						return;
					}


					//TODO: Replace this memory allocation with a scratch buffer allocation

					if(decoder->RawBayer16)
					{
						uint8_t *outyuv,*line, *source_line;
						PIXEL16U *bayerptr;
						PIXEL16U *G,*RG,*BG;
						int x,y;
						int src_pitch = info->width*num_channels*sizeof(PIXEL);

                        int y_rmult,y_gmult,y_bmult,y_offset;//shift=8;
						int u_rmult,u_gmult,u_bmult,u_offset;
						int v_rmult,v_gmult,v_bmult,v_offset;
						
						float scale = 256.0;

						//int matrix_non_unity = 0;
						//int wb_non_unity = 0;
						//float curve2lin[2048];
						//float lin2curve[2048+512+2];

						static float rgb2yuv[3][4] =
						{
                            {0.183f, 0.614f, 0.062f, 16.0f/256.0f},
                            {-0.101f,-0.338f, 0.439f, 0.5f},
                            {0.439f,-0.399f,-0.040f, 0.5}
						};

#if _THREADED
						TransformInverseSpatialUniversalThreadedToRow16u(decoder, frame, num_channels,
											(uint8_t *)decoder->RawBayer16, src_pitch,
											info, chroma_offset, precision);
#else
						TransformInverseSpatialToRow16u(transform_array, frame, num_channels,
											decoder->RawBayer16, src_pitch, info,
											&decoder->scratch, chroma_offset, precision);
#endif


						if (format == DECODED_FORMAT_YUYV)
						{
							line = output;
							source_line = (unsigned char *)decoder->RawBayer16;


							scale = 256.0;

							y_rmult = (int)((rgb2yuv[0][0]));
							y_gmult = (int)((rgb2yuv[0][1]));
							y_bmult = (int)((rgb2yuv[0][2]));
							y_offset= (int)((rgb2yuv[0][3]));

							u_rmult = (int)((rgb2yuv[1][0]));
							u_gmult = (int)((rgb2yuv[1][1]));
							u_bmult = (int)((rgb2yuv[1][2]));
							u_offset= (int)((rgb2yuv[1][3]));

							v_rmult = (int)((rgb2yuv[2][0]));
							v_gmult = (int)((rgb2yuv[2][1]));
							v_bmult = (int)((rgb2yuv[2][2]));
							v_offset= (int)((rgb2yuv[2][3]));


							for(y=0; y<info->height; y++)
							{
								outyuv = line;
								bayerptr = (PIXEL16U *)source_line;
								G = bayerptr;
								RG = G + src_pitch/(2*num_channels);
								BG = RG + src_pitch/(2*num_channels);
								for(x=0; x<info->width; x+=2)
								{
									int r,g,b,r1,g1,b1,rg,bg,y1,y2,u,v;

									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;

									r1 = r;
									g1 = g;
									b1 = b;

									y1= ( y_rmult * r1 + y_gmult * g1 + y_bmult * b1 + 32768)>>16;
									u = (-u_rmult * r1 - u_gmult * g1 + u_bmult * b1 + 32768)>>16;
									v = ( v_rmult * r1 - v_gmult * g1 - v_bmult * b1 + 32768)>>16;

									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;

									r1 = r;
									g1 = g;
									b1 = b;

									y2 = ( y_rmult * r1 + y_gmult * g1 + y_bmult * b1 + 32768)>>16;
									u += (-u_rmult * r1 - u_gmult * g1 + u_bmult * b1 + 32768)>>16;
									v += ( v_rmult * r1 - v_gmult * g1 - v_bmult * b1 + 32768)>>16;

									u >>= 1;
									v >>= 1;

									y1 += y_offset;
									y2 += y_offset;
									u += u_offset;
									v += v_offset;

									if(y1 < 0) y1 = 0;
									if(y1 > 255) y1 = 255;
									if(y2 < 0) y2 = 0;
									if(y2 > 255) y2 = 255;
									if(u < 0) u = 0;
									if(u > 255) u = 255;
									if(v < 0) v = 0;
									if(v > 255) v = 255;

									*outyuv++ = y1;
									*outyuv++ = u;
									*outyuv++ = y2;
									*outyuv++ = v;
								}
								line += pitch;
								source_line += src_pitch;
							}
						}
						else if (format == DECODED_FORMAT_YU64)
						{
							int shift = 14;
							PIXEL16U *outyuv64;
							line = output;
							source_line = (unsigned char *)decoder->RawBayer16;

							scale = 16384.0;

							y_rmult = (int)((rgb2yuv[0][0]) * scale);
							y_gmult = (int)((rgb2yuv[0][1]) * scale);
							y_bmult = (int)((rgb2yuv[0][2]) * scale);
							y_offset= (int)((rgb2yuv[0][3]) * scale * 4.0f);

							u_rmult = (int)((rgb2yuv[1][0]) * scale);
							u_gmult = (int)((rgb2yuv[1][1]) * scale);
							u_bmult = (int)((rgb2yuv[1][2]) * scale);
							u_offset= (int)((rgb2yuv[1][3]) * scale * 4.0f);

							v_rmult = (int)((rgb2yuv[2][0]) * scale);
							v_gmult = (int)((rgb2yuv[2][1]) * scale);
							v_bmult = (int)((rgb2yuv[2][2]) * scale);
							v_offset= (int)((rgb2yuv[2][3]) * scale * 4.0f);


							scale = 4096.0;

							y_offset += 26;
							u_offset += 26;
							v_offset += 26;


							for(y=0; y<info->height; y++)
							{
								outyuv64 = (PIXEL16U *)line;
								bayerptr = (PIXEL16U *)source_line;
								G = bayerptr;
								RG = G + src_pitch/(2*num_channels);
								BG = RG + src_pitch/(2*num_channels);
								for(x=0; x<info->width; x+=2)
								{
									int r,g,b,r1,g1,b1,rg,bg,y1,y2,u,v;


									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;

									r1 = r;
									g1 = g;
									b1 = b;

									y1= (( y_rmult * r1 + y_gmult * g1 + y_bmult * b1)>>shift) + y_offset;
									u = (( u_rmult * r1 + u_gmult * g1 + u_bmult * b1)>>shift);
									v = (( v_rmult * r1 + v_gmult * g1 + v_bmult * b1)>>shift);

									g = (*G++);
									rg = (*RG++);
									bg = (*BG++);

									r = ((rg - 32768)<<1) + g;
									b = ((bg - 32768)<<1) + g;

									r1 = r;
									g1 = g;
									b1 = b;

									y2= (( y_rmult * r1 + y_gmult * g1 + y_bmult * b1)>>shift) + y_offset;
									u+= (( u_rmult * r1 + u_gmult * g1 + u_bmult * b1)>>shift);
									v+= (( v_rmult * r1 + v_gmult * g1 + v_bmult * b1)>>shift);

									u >>= 1;
									v >>= 1;

									u += u_offset;
									v += v_offset;

									if(y1 < 0) y1 = 0;
									if(y1 > 65535) y1 = 65535;
									if(y2 < 0) y2 = 0;
									if(y2 > 65535) y2 = 65535;
									if(u < 0) u = 0;
									if(u > 65535) u = 65535;
									if(v < 0) v = 0;
									if(v > 65535) v = 65535;


									*outyuv64++ = y1;
									*outyuv64++ = v;
									*outyuv64++ = y2;
									*outyuv64++ = u;
								}
								line += pitch;
								source_line += src_pitch;
							}
						}
						else //RGBs
						{
							line = output;
							source_line = (unsigned char *)decoder->RawBayer16;

							for(y=0; y<info->height; y++)
							{
								int i,noisearray[32];
								unsigned short *rgb16 = (unsigned short *)line;
								outyuv = line;
								bayerptr = (PIXEL16U *)source_line;
								G = bayerptr;
								RG = G + src_pitch/(2*num_channels);
								BG = RG + src_pitch/(2*num_channels);

								for(i=0; i<32; i++)
								{
									noisearray[i] = (rand() & 255);
								}

								if(info->format == DECODED_FORMAT_RGB32)
								{
									for(x=0; x<info->width; x++)
									{
										int R1,G1,B1;
										int rnd = noisearray[x&31];

										#if 0
										G1 = (*G++) + rnd;
										R1 = ((*RG++<<1) - (128<<9)) + G1;
										B1 = ((*BG++<<1) - (128<<9)) + G1;
										#else
										G1 = (*G++) + rnd;
										R1 = (*RG++) + rnd;
										B1 = (*BG++) + rnd;
										#endif

										R1 >>= 8;
										G1 >>= 8;
										B1 >>= 8;

										if(R1 < 0) R1 = 0;
										if(R1 > 255) R1 = 255;
										if(G1 < 0) G1 = 0;
										if(G1 > 255) G1 = 255;
										if(B1 < 0) B1 = 0;
										if(B1 > 255) B1 = 255;

										*outyuv++ = B1;
										*outyuv++ = G1;
										*outyuv++ = R1;
										*outyuv++ = 255;
									}
								}
								else if(info->format == DECODED_FORMAT_RGB24)
								{
									for(x=0; x<info->width; x++)
									{
										int R1,G1,B1;
										int rnd = noisearray[x&31];

										#if 0
										G1 = (*G++) + rnd;
										R1 = ((*RG++<<1) - (128<<9)) + G1;
										B1 = ((*BG++<<1) - (128<<9)) + G1;
										#else
										G1 = (*G++) + rnd;
										R1 = (*RG++) + rnd;
										B1 = (*BG++) + rnd;
										#endif

										R1 >>= 8;
										G1 >>= 8;
										B1 >>= 8;

										if(R1 < 0) R1 = 0;
										if(R1 > 255) R1 = 255;
										if(G1 < 0) G1 = 0;
										if(G1 > 255) G1 = 255;
										if(B1 < 0) B1 = 0;
										if(B1 > 255) B1 = 255;

										*outyuv++ = B1;
										*outyuv++ = G1;
										*outyuv++ = R1;
									}
								}
								else if(info->format == DECODED_FORMAT_RG48)
								{
									for(x=0; x<info->width; x++)
									{
										int R1,G1,B1;

										G1 = (*G++);
										R1 = (*RG++);
										B1 = (*BG++);

										*rgb16++ = R1;
										*rgb16++ = G1;
										*rgb16++ = B1;
									}
								}

								line += pitch;
								source_line += src_pitch;
							}
						}

						//MEMORY_ALIGNED_FREE(RawBayer16);
					}
				}
				else // Output the frame in one of the RGB 8-bit formats
				{
					//char *buffer = decoder->buffer;
					//size_t buffer_size = decoder->buffer_size;

					// Invert the bottom wavelet and convert the output to the requested color format
#if _THREADED
					TransformInverseSpatialUniversalThreadedToOutput(decoder, frame, num_channels,
											 output, pitch,
											 info, chroma_offset, precision,
											 InvertHorizontalStrip16sYUVtoRGB);
#else
					TransformInverseSpatialToBuffer(decoder, transform_array, frame, num_channels, output, pitch,
													&info2, &decoder->scratch, chroma_offset, precision);
#endif
				}
			}
		}

#if TIMING
		// Count the number of progressive frames that were decoded
		progressive_decode_count++;
#endif
	}

	STOP(tk_inverse);

#ifdef ADOBE_MEMORY_FUNCTIONS
	if((decoder->RawBayer16 && decoder->RawBayerSize > 2048*1152*2) ||
	   (decoder->RGBFilterBuffer16 && decoder->RGBFilterBufferSize > 2048*1152*2))
	{
#if _ALLOCATOR
		if(decoder->RawBayer16)
		{
			FreeAligned(decoder->allocator, decoder->RawBayer16);
			decoder->RawBayer16 = NULL;
			decoder->RawBayerSize = NULL;
		}
		if(decoder->RGBFilterBuffer16)
		{
			FreeAligned(decoder->allocator, decoder->RGBFilterBuffer16);
			decoder->RGBFilterBuffer16 = NULL;
			decoder->RGBFilterBufferSize = NULL;
		}
#else
		if(decoder->RawBayer16)
		{
			MEMORY_ALIGNED_FREE(decoder->RawBayer16);
			decoder->RawBayer16 = NULL;
			decoder->RawBayerSize = NULL;
		}
		if(decoder->RGBFilterBuffer16)
		{
			MEMORY_ALIGNED_FREE(decoder->RGBFilterBuffer16);
			decoder->RGBFilterBuffer16 = NULL;
			decoder->RGBFilterBufferSize = NULL;
		}
#endif
	}
#endif

#if (0 && DEBUG)
	if (logfile) {
		//uint8_t *subimage = output;
		uint8_t *subimage = output + (2 * info->width) - 16;
		DumpArray8u("YUV Image", subimage, 16, 16, pitch, logfile);
	}
#endif

#if (0 && DEBUG)
	if (logfile) {
		fprintf(logfile, "Exit ReconstructFrameToBuffer\n");
	}
#endif

#if (0 && DEBUG && _WIN32)
	_CrtCheckMemory();
#endif

}


#endif /* CFHD_HAS_X86_SSE2 */
