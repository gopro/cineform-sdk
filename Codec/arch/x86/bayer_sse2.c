/*! @file bayer_sse2.c
*
*  @brief x86 SSE2 bayer/demosaic/output-conversion kernels separated from Codec/bayer.c.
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

#include <emmintrin.h>
#include "../../stdafx.h"
#include "image.h"
#include "codec.h"
#include "bayer.h"
#include "thread.h"
#include "decoder.h"
#include "convert.h"
#include "DemoasicFrames.h"
#include "swap.h"
#include "draw.h"
#include "RGB2YUV.h"
#if WARPSTUFF
#include "WarpLib.h"
#endif

#ifndef countof
#define countof(a)	((int)(sizeof(a)/sizeof(a[0])))
#endif
#ifndef neg
#define neg(x)		(-(x))
#endif
#ifndef ALIGNED_PTR
#define ALIGNED_PTR(p)	((((uintptr_t)(p)) + 0x0F) & (UINTPTR_MAX & ~0x0F))
#endif
#ifndef PTR_DIFF
#define PTR_DIFF(p, q) ((intptr_t)(p) - (intptr_t)(q))
#endif

static const float rgb2yuv709[3][4] =
{
    {0.183f, 0.614f, 0.062f, 16.0f/255.0f},
    {-0.101f,-0.338f, 0.439f, 128.0f/255.0f},
    {0.439f,-0.399f,-0.040f, 128.0f/255.0f}
};
static const float rgb2yuv601[3][4] =
{
    {0.257f, 0.504f, 0.098f, 16.0f/255.0f},
    {-0.148f,-0.291f, 0.439f, 128.0f/255.0f},
    {0.439f,-0.368f,-0.071f, 128.0f/255.0f}
};
static const float rgb2yuvVS601[3][4] =
{
    {0.299f,0.587f,0.114f,0},
    {-0.172f,-0.339f,0.511f,128.0f/255.0f},
    {0.511f,-0.428f,-0.083f,128.0f/255.0f}
};
static const float rgb2yuvVS709[3][4] =
{
    {0.213f,0.715f,0.072f,0},
    {-0.117f,-0.394f,0.511f,128.0f/255.0f},
    {0.511f,-0.464f,-0.047f,128.0f/255.0f}
};

void DrawBlankLUT(unsigned short *sptr, int width, int y, int lines);
void *ApplyActiveMetaData4444(DECODER *decoder, int width, int height, int ypos,
                              uint32_t *src, uint32_t *dst, int colorformat,
                              int *whitebitdepth, int *flags);


/* ---- ConvertLinesToOutput_sse2 ---- */
void ConvertLinesToOutput_sse2(DECODER *decoder, int width, int height, int linenum,
						    unsigned short *src, uint8_t *output, int pitch,
							int format, int whitepoint, int flags)
{
	//
	//	colorformatdone: TRUE = 3D LUT was used for color space conversion.  Only
	//								applies to YUV output formats
	//	planar: TRUE = row planar (YU16 for YUV)
	int x,lines;
	unsigned short *sptr = src;
	short *signed_sptr = (short *)src;
	//int white = (1<<whitepoint)-1;
	int dnshiftto8bit = whitepoint - 8;
	//int dnshiftto8bitmask = (1 << dnshiftto8bit) - 1;
	int dnshiftto10bit = whitepoint-10;
	int upshiftto16bit = 16-whitepoint;
	int dnshiftto13bit = whitepoint-13;
	int saturate = ((whitepoint < 16) && !(flags & ACTIVEMETADATA_PRESATURATED));
	int colorformatdone = (flags & ACTIVEMETADATA_COLORFORMATDONE);
	uint8_t *outA8 = output;
	int colorspace = decoder->frame.colorspace;
	int y_rmult,u_rmult,v_rmult;
	int y_gmult,u_gmult,v_gmult;
	int y_bmult,u_bmult,v_bmult;
	float rgb2yuv[3][4];
	int rgb2yuv_i[3][4];
	int yoffset = 16;
	int row;
	int cg2vs = 0;
#if NEWDITHER
	int seed = rand();
	//dnshiftto8bitmask >>= 1; //50% Dither
	//dnshiftto8bitmask = 0; //0% Dither
#endif

	if(!colorformatdone && LUTYUV(format))
	{
		switch(colorspace & COLORSPACE_MASK)
		{
		case COLOR_SPACE_CG_601:
			if(whitepoint == 16 || decoder->broadcastLimit)
			{
				memcpy(rgb2yuv, rgb2yuv601, 12*sizeof(float));
			}
			else
			{
				cg2vs = 1;
				memcpy(rgb2yuv, rgb2yuvVS601, 12*sizeof(float));
			}
			break;
		default: //assert(0);
		case COLOR_SPACE_CG_709:			
			if(whitepoint == 16 || decoder->broadcastLimit)
			{
				memcpy(rgb2yuv, rgb2yuv709, 12*sizeof(float));
			}
			else
			{
				cg2vs = 1;
				memcpy(rgb2yuv, rgb2yuvVS709, 12*sizeof(float));
			}
			break;
		case COLOR_SPACE_VS_601:
			memcpy(rgb2yuv, rgb2yuvVS601, 12*sizeof(float));
			break;
		case COLOR_SPACE_VS_709:
			memcpy(rgb2yuv, rgb2yuvVS709, 12*sizeof(float));
			break;
		}
		y_rmult = rgb2yuv_i[0][0] = (int)(rgb2yuv[0][0] * 32768.0f);
		y_gmult = rgb2yuv_i[0][1] = (int)(rgb2yuv[0][1] * 32768.0f);
		y_bmult = rgb2yuv_i[0][2] = (int)(rgb2yuv[0][2] * 32768.0f);
		u_rmult = rgb2yuv_i[1][0] = (int)(rgb2yuv[1][0] * 32768.0f);
		u_gmult = rgb2yuv_i[1][1] = (int)(rgb2yuv[1][1] * 32768.0f);
		u_bmult = rgb2yuv_i[1][2] = (int)(rgb2yuv[1][2] * 32768.0f);
		v_rmult = rgb2yuv_i[2][0] = (int)(rgb2yuv[2][0] * 32768.0f);
		v_gmult = rgb2yuv_i[2][1] = (int)(rgb2yuv[2][1] * 32768.0f);
		v_bmult = rgb2yuv_i[2][2] = (int)(rgb2yuv[2][2] * 32768.0f);

		if(rgb2yuv[0][3] == 0.0)
			yoffset = 0;
	}



	switch(format & 0x7ffffff)
	{
		case COLOR_FORMAT_RGB24:
			if(saturate && whitepoint<16 && !(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR))
			{
				int totalpixel = width * 3;
//				int totalpixel15 = totalpixel - (totalpixel % 15) - 15;
				
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;

					x=0;
/*					for(; x<totalpixel15; x+=15)
					{
						__m128i rgbrgbr1;
						__m128i rgbrgbr2;
						uint8_t b;

						rgbrgbr1 = _mm_loadu_si128((__m128i *)signed_sptr); signed_sptr+=8;
						rgbrgbr1 = _mm_adds_epi16(rgbrgbr1, overflowprotectRGB_epi16);
						rgbrgbr1 = _mm_subs_epu16(rgbrgbr1, overflowprotectRGB_epi16);
						rgbrgbr1 = _mm_srli_epi16(rgbrgbr1, dnshiftto8bit);

						rgbrgbr2 = _mm_loadu_si128((__m128i *)signed_sptr); signed_sptr+=7;
						rgbrgbr2 = _mm_adds_epi16(rgbrgbr2, overflowprotectRGB_epi16);
						rgbrgbr2 = _mm_subs_epu16(rgbrgbr2, overflowprotectRGB_epi16);
						rgbrgbr2 = _mm_srli_epi16(rgbrgbr2, dnshiftto8bit);

						rgbrgbr1 = _mm_packus_epi16(rgbrgbr1, rgbrgbr2);

						_mm_storeu_si128((__m128i *)outA8, rgbrgbr1);


						b = outA8[2];
						outA8[2] = outA8[0];//r
						outA8[0] = b;

						b = outA8[5];
						outA8[5] = outA8[3];//r
						outA8[3] = b;

						b = outA8[8];
						outA8[8] = outA8[6];//r
						outA8[6] = b;

						b = outA8[11];
						outA8[11] = outA8[9];//r
						outA8[9] = b;

						b = outA8[14];
						outA8[14] = outA8[12];//r
						outA8[12] = b;

						outA8+=15;
					}
*/
					for(; x<totalpixel; x+=3)
					{
#if NEWDITHER
						int dither = (seed >> 16) & dnshiftto8bitmask;
						int r = (signed_sptr[0] + dither) >> dnshiftto8bit;
						int g = (signed_sptr[1] + dither) >> dnshiftto8bit;
						int b = (signed_sptr[2] + dither) >> dnshiftto8bit;
#else
						int r = (signed_sptr[0]) >> dnshiftto8bit;
						int g = (signed_sptr[1]) >> dnshiftto8bit;
						int b = (signed_sptr[2]) >> dnshiftto8bit;
#endif

						signed_sptr+=3;

						if(r>255) r=255; if(r<0) r=0;
						if(g>255) g=255; if(g<0) g=0;
						if(b>255) b=255; if(b<0) b=0;

						outA8[2] = r;
						outA8[1] = g;
						outA8[0] = b;
						outA8+=3;

#if NEWDITHER
						seed = (214013 * seed + 2531011);
#endif
					}
					output += pitch;
				}
			}
			else
			{
				if(saturate && whitepoint<16)
				{
					for(lines=0; lines<height; lines++)
					{
						outA8 = output;
						if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
						{
							for(x=0; x<width; x+=8)
							{
								int xx;
								for(xx=0;xx<8; xx++)
								{
									int ri, gi, bi;
#if NEWDITHER
									int dither = (seed >> 16) & dnshiftto8bitmask;
									ri = (signed_sptr[0] + dither) >> dnshiftto8bit;
									gi = (signed_sptr[8] + dither) >> dnshiftto8bit;
									bi = (signed_sptr[16] + dither) >> dnshiftto8bit;
#else
									ri = (signed_sptr[0]) >> dnshiftto8bit;
									gi = (signed_sptr[8]) >> dnshiftto8bit;
									bi = (signed_sptr[16]) >> dnshiftto8bit;
#endif

									signed_sptr++;

									if(ri>255) ri=255; if(ri<0) ri=0;
									if(gi>255) gi=255; if(gi<0) gi=0;
									if(bi>255) bi=255; if(bi<0) bi=0;

									outA8[2] = ri;
									outA8[1] = gi;
									outA8[0] = bi;
									outA8+=3;

#if NEWDITHER
									seed = (214013 * seed + 2531011);
#endif

								}
								signed_sptr += 16;
							}
						}
						else if(flags & ACTIVEMETADATA_PLANAR)
						{
							for(x=0; x<width; x++)
							{
								int ri, gi, bi;
#if NEWDITHER
								int dither = (seed >> 16) & dnshiftto8bitmask;
								ri = (signed_sptr[0] + dither) >> dnshiftto8bit;
								gi = (signed_sptr[width] + dither) >> dnshiftto8bit;
								bi = (signed_sptr[width * 2] + dither) >> dnshiftto8bit;
#else
								ri = (signed_sptr[0]) >> dnshiftto8bit;
								gi = (signed_sptr[width]) >> dnshiftto8bit;
								bi = (signed_sptr[width * 2]) >> dnshiftto8bit;
#endif

								signed_sptr++;

								if(ri>255) ri=255; if(ri<0) ri=0;
								if(gi>255) gi=255; if(gi<0) gi=0;
								if(bi>255) bi=255; if(bi<0) bi=0;

								outA8[2] = ri;
								outA8[1] = gi;
								outA8[0] = bi;
								outA8 += 3;

#if NEWDITHER
								seed = (214013 * seed + 2531011);
#endif

							}
						}
						else
						{
							for(x=0; x<width; x++)
							{
								int ri, gi, bi;
#if NEWDITHER
								int dither = (seed >> 16) & dnshiftto8bitmask;
								ri = (signed_sptr[0] + dither) >> dnshiftto8bit;
								gi = (signed_sptr[1] + dither) >> dnshiftto8bit;
								bi = (signed_sptr[2] + dither) >> dnshiftto8bit;
#else
								ri = (signed_sptr[0]) >> dnshiftto8bit;
								gi = (signed_sptr[1]) >> dnshiftto8bit;
								bi = (signed_sptr[2]) >> dnshiftto8bit;
#endif

								signed_sptr+=3;
								
								if(ri>255) ri=255; if(ri<0) ri=0;
								if(gi>255) gi=255; if(gi<0) gi=0;
								if(bi>255) bi=255; if(bi<0) bi=0;

								outA8[2] = ri;
								outA8[1] = gi;
								outA8[0] = bi;
								outA8 += 3;

#if NEWDITHER
								seed = (214013 * seed + 2531011);
#endif

							}
						}
						output += pitch;
					}
				}
				else
				{
					for(lines=0; lines<height; lines++)
					{
						outA8 = output;
						if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
						{
							for(x=0; x<width; x+=8)
							{
								int xx;
								for(xx=0;xx<8; xx++)
								{
									int ri,gi,bi;
									ri = sptr[0]>>dnshiftto8bit;
									gi = sptr[8]>>dnshiftto8bit;
									bi = sptr[16]>>dnshiftto8bit;
									sptr++;

									outA8[2] = ri;
									outA8[1] = gi;
									outA8[0] = bi;
									outA8+=3;
								}
								sptr += 16;
							}
						}
						else if(flags & ACTIVEMETADATA_PLANAR)
						{
							for(x=0; x<width; x++)
							{
								int ri,gi,bi;
								ri = sptr[0]>>dnshiftto8bit;
								gi = sptr[width]>>dnshiftto8bit;
								bi = sptr[width*2]>>dnshiftto8bit;
								sptr++;

								outA8[2] = ri;
								outA8[1] = gi;
								outA8[0] = bi;
								outA8+=3;
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{
								//TODO SSE2
								outA8[2] = sptr[0]>>dnshiftto8bit;
								outA8[1] = sptr[1]>>dnshiftto8bit;
								outA8[0] = sptr[2]>>dnshiftto8bit;
								outA8+=3;
								sptr+=3;
							}
						}
						output += pitch;
					}
				}
			}
			break;

		case COLOR_FORMAT_RGB32:
			if(saturate && whitepoint<16)
			{
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								int ri, gi, bi;
#if NEWDITHER
								int dither = (seed >> 16) & dnshiftto8bitmask;
								ri = (signed_sptr[0] + dither) >> dnshiftto8bit;
								gi = (signed_sptr[8] + dither) >> dnshiftto8bit;
								bi = (signed_sptr[16] + dither) >> dnshiftto8bit;
#else
								ri = (signed_sptr[0]) >> dnshiftto8bit;
								gi = (signed_sptr[8]) >> dnshiftto8bit;
								bi = (signed_sptr[16]) >> dnshiftto8bit;
#endif

								signed_sptr++;

								if(ri>255) ri=255; if(ri<0) ri=0;
								if(gi>255) gi=255; if(gi<0) gi=0;
								if(bi>255) bi=255; if(bi<0) bi=0;

								outA8[3] = 0xff;
								outA8[2] = ri;
								outA8[1] = gi;
								outA8[0] = bi;
								outA8 += 4;

#if NEWDITHER
								seed = (214013 * seed + 2531011);
#endif

							}
							signed_sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							int ri, gi, bi;
#if NEWDITHER
							int dither = (seed >> 16) & dnshiftto8bitmask;
							ri = (signed_sptr[0] + dither) >> dnshiftto8bit;
							gi = (signed_sptr[width] + dither) >> dnshiftto8bit;
							bi = (signed_sptr[width * 2] + dither) >> dnshiftto8bit;
#else
							ri = (signed_sptr[0]) >> dnshiftto8bit;
							gi = (signed_sptr[width]) >> dnshiftto8bit;
							bi = (signed_sptr[width * 2]) >> dnshiftto8bit;
#endif

							signed_sptr++;

							if(ri>255) ri=255; if(ri<0) ri=0;
							if(gi>255) gi=255; if(gi<0) gi=0;
							if(bi>255) bi=255; if(bi<0) bi=0;

							outA8[3] = 0xff;
							outA8[2] = ri;
							outA8[1] = gi;
							outA8[0] = bi;
							outA8 += 4;

#if NEWDITHER
							seed = (214013 * seed + 2531011);
#endif

						}
					}
					else
					{
						for(x=0; x<width; x++)
						{
#if NEWDITHER
							int dither = (seed >> 16) & dnshiftto8bitmask;
							int r = (signed_sptr[0] + dither) >> dnshiftto8bit;
							int g = (signed_sptr[1] + dither) >> dnshiftto8bit;
							int b = (signed_sptr[2] + dither) >> dnshiftto8bit;
#else
							int r = (signed_sptr[0]) >> dnshiftto8bit;
							int g = (signed_sptr[1]) >> dnshiftto8bit;
							int b = (signed_sptr[2]) >> dnshiftto8bit;
#endif

							signed_sptr+=3;

							if(r>255) r=255; if(r<0) r=0;
							if(g>255) g=255; if(g<0) g=0;
							if(b>255) b=255; if(b<0) b=0;

							outA8[3] = 0xff;
							outA8[2] = r;
							outA8[1] = g;
							outA8[0] = b;
							outA8+=4;

#if NEWDITHER
							seed = (214013 * seed + 2531011);
#endif

						}
					}
					output += pitch;
				}
			}
			else
			{
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								int ri,gi,bi;
								ri = sptr[0]>>dnshiftto8bit;
								gi = sptr[8]>>dnshiftto8bit;
								bi = sptr[16]>>dnshiftto8bit;
								sptr++;

								outA8[3] = 0xff;
								outA8[2] = ri;
								outA8[1] = gi;
								outA8[0] = bi;
								outA8+=4;
							}
							sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							int ri,gi,bi;
							ri = sptr[0]>>dnshiftto8bit;
							gi = sptr[width]>>dnshiftto8bit;
							bi = sptr[width*2]>>dnshiftto8bit;
							sptr++;

							outA8[3] = 0xff;
							outA8[2] = ri;
							outA8[1] = gi;
							outA8[0] = bi;
							outA8+=4;
						}
					}
					else
					{
						//int rounding = (1<<dnshiftto8bit)>>1;
						for(x=0; x<width; x++)
						{
							outA8[3] = 0xff;
							outA8[2] = (sptr[0]/*+rounding*/)>>dnshiftto8bit;
							outA8[1] = (sptr[1]/*+rounding*/)>>dnshiftto8bit;
							outA8[0] = (sptr[2]/*+rounding*/)>>dnshiftto8bit;
							outA8+=4;
							sptr+=3;
						}
					}
					output += pitch;
				}
			}
			break;

		case COLOR_FORMAT_B64A: //TODO SSe2
			if(whitepoint != 16 && whitepoint !=0 )
			{
				//int totalpixel = width * 4;
				//int totalpixel8 = totalpixel & 0xfff8;
				short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (short *)outA8;

					x=0;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						//int shift = whitepoint - decoder->frame.white_point;

						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{								
								int r = signed_sptr[0]<<upshiftto16bit;
								int g = signed_sptr[8]<<upshiftto16bit;
								int b = signed_sptr[16]<<upshiftto16bit;
								if(r>65535) r=65535; if(r<0) r=0;
								if(g>65535) g=65535; if(g<0) g=0;
								if(b>65535) b=65535; if(b<0) b=0;

								outA16[0] = 0xffff;
								outA16[1] = r;
								outA16[2] = g;
								outA16[3] = b;
								signed_sptr++;
								outA16+=4;
							}
							signed_sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						//int shift = whitepoint - decoder->frame.white_point;

						for(x=0; x<width; x++)
						{							
							int r = signed_sptr[0]<<upshiftto16bit;
							int g = signed_sptr[width]<<upshiftto16bit;
							int b = signed_sptr[width*2]<<upshiftto16bit;
							if(r>65535) r=65535; if(r<0) r=0;
							if(g>65535) g=65535; if(g<0) g=0;
							if(b>65535) b=65535; if(b<0) b=0;

							outA16[0] = 0xffff;
							outA16[1] = r;
							outA16[2] = g;
							outA16[3] = b;

							signed_sptr++;
							outA16+=4;
						}
					}
					else
					{
						for(x=0;x<width; x++)
						{								
							int r = signed_sptr[0]<<upshiftto16bit;
							int g = signed_sptr[1]<<upshiftto16bit;
							int b = signed_sptr[2]<<upshiftto16bit;
							if(r>65535) r=65535; if(r<0) r=0;
							if(g>65535) g=65535; if(g<0) g=0;
							if(b>65535) b=65535; if(b<0) b=0;

							outA16[0] = 0xffff;
							outA16[1] = r;
							outA16[2] = g;
							outA16[3] = b;

							signed_sptr += 3;
							outA16+=4;
						}
					}
					output += pitch;
				}
			}
			else
			{
				unsigned short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (unsigned short *)outA8;


					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								outA16[0] = 0xffff;
								outA16[1] = sptr[0];
								outA16[2] = sptr[8];
								outA16[3] = sptr[16];
								sptr++;
								outA16+=4;
							}
							sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							outA16[0] = 0xffff;
							outA16[1] = sptr[0];
							outA16[2] = sptr[width];
							outA16[3] = sptr[width*2];
							sptr++;
							outA16+=4;
						}
					}
					else
					{
						for(x=0; x<width; x++)
						{
							outA16[0] = 0xffff;
							outA16[1] = sptr[0];
							outA16[2] = sptr[1];
							outA16[3] = sptr[2];
							outA16+=4;
							sptr+=3;
						}
					}
					output += pitch;
				}
			}
			break;

		case COLOR_FORMAT_W13A: //TODO need own stuff
			if(whitepoint < 16)// assume white point is (1<13-1) && decoder->frame.white_point
			{
				//int totalpixel = width * 4;
				//int totalpixel8 = totalpixel & 0xfff8;
				short *outA16;
				int shift = whitepoint - decoder->frame.white_point;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (short *)outA8;

					x=0;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{

						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								outA16[0] = signed_sptr[0]>>shift;
								outA16[1] = signed_sptr[8]>>shift;
								outA16[2] = signed_sptr[16]>>shift;
								outA16[3] = 0x1fff;
								signed_sptr++;
								outA16+=4;
							}
							signed_sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						int shift = whitepoint - decoder->frame.white_point;

						for(x=0; x<width; x++)
						{
							outA16[0] = signed_sptr[0]>>shift;
							outA16[1] = signed_sptr[width]>>shift;
							outA16[2] = signed_sptr[width*2]>>shift;
							outA16[3] = 0x1fff;
							signed_sptr++;
							outA16+=4;
						}
					}
					else
					{
						if(decoder->frame.white_point == whitepoint)
						{
							for(x=0;x<width; x++)
							{
								outA16[0] = *signed_sptr++;
								outA16[1] = *signed_sptr++;
								outA16[2] = *signed_sptr++;
								outA16[3] = 0x1fff;

								outA16+=4;
							}
						}
						else
						{
							int shift = whitepoint - decoder->frame.white_point;

							for(x=0;x<width; x++)
							{
								outA16[0] = *signed_sptr++>>shift;
								outA16[1] = *signed_sptr++>>shift;
								outA16[2] = *signed_sptr++>>shift;
								outA16[3] = 0x1fff;

								outA16+=4;
							}
						}
					}
					output += pitch;
				}
			}
			else// if(whitepoint == 16)
			{
				//int totalpixel = width * 4;
				//int totalpixel8 = totalpixel & 0xfff8;
				short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (short *)outA8;

					x=0;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{

						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								outA16[0] = sptr[0]>>dnshiftto13bit;
								outA16[1] = sptr[8]>>dnshiftto13bit;
								outA16[2] = sptr[16]>>dnshiftto13bit;
								outA16[3] = 0x1fff;
								sptr++;
								outA16+=4;
							}
							sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							outA16[0] = sptr[0]>>dnshiftto13bit;
							outA16[1] = sptr[width]>>dnshiftto13bit;
							outA16[2] = sptr[width*2]>>dnshiftto13bit;
							outA16[3] = 0x1fff;
							sptr++;
							outA16+=4;
						}
					}
					else
					{
						for(x=0;x<width*3; x+=3)
						{
							outA16[0] = sptr[x+0]>>dnshiftto13bit;
							outA16[1] = sptr[x+1]>>dnshiftto13bit;
							outA16[2] = sptr[x+2]>>dnshiftto13bit;
							outA16[3] = 0x1fff;

							outA16+=4;
						}
					}
					output += pitch;
				}
			}
			break;

		case COLOR_FORMAT_RG48:
			if(whitepoint != 16 && whitepoint !=0 )
			{
				//int totalpixel = width * 4;
				//int totalpixel8 = totalpixel & 0xfff8;
				short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (short *)outA8;

					x=0;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						//int shift = whitepoint - decoder->frame.white_point;

						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{								
								int r = signed_sptr[0]<<upshiftto16bit;
								int g = signed_sptr[8]<<upshiftto16bit;
								int b = signed_sptr[16]<<upshiftto16bit;
								if(r>65535) r=65535; if(r<0) r=0;
								if(g>65535) g=65535; if(g<0) g=0;
								if(b>65535) b=65535; if(b<0) b=0;

								outA16[0] = r;
								outA16[1] = g;
								outA16[2] = b;
								signed_sptr++;
								outA16+=3;
							}
							signed_sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						//int shift = whitepoint - decoder->frame.white_point;

						for(x=0; x<width; x++)
						{							
							int r = signed_sptr[0]<<upshiftto16bit;
							int g = signed_sptr[width]<<upshiftto16bit;
							int b = signed_sptr[width*2]<<upshiftto16bit;
							if(r>65535) r=65535; if(r<0) r=0;
							if(g>65535) g=65535; if(g<0) g=0;
							if(b>65535) b=65535; if(b<0) b=0;

							outA16[0] = r;
							outA16[1] = g;
							outA16[2] = b;

							signed_sptr++;
							outA16+=3;
						}
					}
					else
					{
						for(x=0;x<width; x++)
						{								
							int r = signed_sptr[0]<<upshiftto16bit;
							int g = signed_sptr[1]<<upshiftto16bit;
							int b = signed_sptr[2]<<upshiftto16bit;
							if(r>65535) r=65535; if(r<0) r=0;
							if(g>65535) g=65535; if(g<0) g=0;
							if(b>65535) b=65535; if(b<0) b=0;

							outA16[0] = r;
							outA16[1] = g;
							outA16[2] = b;

							signed_sptr += 3;
							outA16+=3;
						}
					}
					output += pitch;
				}
			}
			else
			{
				unsigned short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (unsigned short *)outA8;


					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								outA16[0] = sptr[0];
								outA16[1] = sptr[8];
								outA16[2] = sptr[16];
								sptr++;
								outA16+=3;
							}
							sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							outA16[0] = sptr[0];
							outA16[1] = sptr[width];
							outA16[2] = sptr[width*2];
							sptr++;
							outA16+=3;
						}
					}
					else
					{
						for(x=0; x<width; x++)
						{
							outA16[0] = sptr[0];
							outA16[1] = sptr[1];
							outA16[2] = sptr[2];
							outA16+=3;
							sptr+=3;
						}
					}
					output += pitch;
				}
			}
			break;

		case COLOR_FORMAT_WP13: //TODO need own stuff
			if(whitepoint < 16) // assume white point is (1<13-1) && decoder->frame.white_point
			{
				int totalpixel = width * 3;
				int totalpixel8 = totalpixel & 0xfff8;
				short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (short *)outA8;

					x=0;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						int shift = whitepoint - decoder->frame.white_point;

						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								outA16[0] = sptr[0]>>shift;
								outA16[1] = sptr[8]>>shift;
								outA16[2] = sptr[16]>>shift;
								sptr++;
								outA16+=3;
							}
							sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						int shift = whitepoint - decoder->frame.white_point;

						for(x=0; x<width; x++)
						{
							outA16[0] = sptr[0]>>shift;
							outA16[1] = sptr[width]>>shift;
							outA16[2] = sptr[width*2]>>shift;
							sptr++;
							outA16+=3;
						}
					}
					else
					{/*    3D Fix for P3D CS3?
						if(format == COLOR_FORMAT_RG48 && decoder->frame.white_point == 13 && whitepoint == 13)
						{
							__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-((1<<(15-(upshiftto16bit-1)))-1));
							
							for(; x<totalpixel8; x+=8)
							{
								__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)sptr); sptr+=8;

								//limit 0 to white point
								rgbrgbrg = _mm_adds_epi16(rgbrgbrg, overflowprotectRGB_epi16);
								rgbrgbrg = _mm_subs_epu16(rgbrgbrg, overflowprotectRGB_epi16);

								rgbrgbrg = _mm_slli_epi16(rgbrgbrg, upshiftto16bit);
								_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
							}
							for(; x<totalpixel; x++)
							{
								int value = *sptr++<<upshiftto16bit;
								if(value < 0) value = 0;
								if(value > 65535) value = 65535;
								*outA16++ = value;
							}
						}
						else	*/
						if(decoder->frame.white_point == whitepoint)
						{
							for(; x<totalpixel8; x+=8)
							{
								__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)signed_sptr); signed_sptr+=8;
								_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
							}

							for(; x<totalpixel; x++)
							{
								*outA16++ = *signed_sptr++;
							}
						}
						else
						{
							int shift = whitepoint - decoder->frame.white_point;
							for(; x<totalpixel8; x+=8)
							{
								__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)sptr); sptr+=8;
								rgbrgbrg = _mm_srli_epi16(rgbrgbrg, shift);
								_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
							}

							for(; x<totalpixel; x++)
							{
								*outA16++ = *sptr++>>shift;
							}
						}
					}
					output += pitch;
				}
			}
			else //16-bit unsigned shift to 13-bit
			{
				int totalpixel = width * 3;
				int totalpixel8 = totalpixel & 0xfff8;
				unsigned short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (unsigned short *)outA8;

					x=0;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						int width8 = (width>>3)*8;
						for(x=0; x<width8*3; x+=8*3)
						{
							__m128i rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
							__m128i gggggggg = _mm_loadu_si128((__m128i *)&sptr[8]);
							__m128i bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[16]);

							rrrrrrrr = _mm_srli_epi16(rrrrrrrr, dnshiftto13bit);
							gggggggg = _mm_srli_epi16(gggggggg, dnshiftto13bit);
							bbbbbbbb = _mm_srli_epi16(bbbbbbbb, dnshiftto13bit);

							outA16[0]  = _mm_extract_epi16(rrrrrrrr, 0);
							outA16[1]  = _mm_extract_epi16(gggggggg, 0);
							outA16[2]  = _mm_extract_epi16(bbbbbbbb, 0);
							outA16[3]  = _mm_extract_epi16(rrrrrrrr, 1);
							outA16[4]  = _mm_extract_epi16(gggggggg, 1);
							outA16[5]  = _mm_extract_epi16(bbbbbbbb, 1);
							outA16[6]  = _mm_extract_epi16(rrrrrrrr, 2);
							outA16[7]  = _mm_extract_epi16(gggggggg, 2);
							outA16[8]  = _mm_extract_epi16(bbbbbbbb, 2);
							outA16[9]  = _mm_extract_epi16(rrrrrrrr, 3);
							outA16[10]  = _mm_extract_epi16(gggggggg, 3);
							outA16[11]  = _mm_extract_epi16(bbbbbbbb, 3);
							outA16[12]  = _mm_extract_epi16(rrrrrrrr, 4);
							outA16[13]  = _mm_extract_epi16(gggggggg, 4);
							outA16[14]  = _mm_extract_epi16(bbbbbbbb, 4);
							outA16[15]  = _mm_extract_epi16(rrrrrrrr, 5);
							outA16[16]  = _mm_extract_epi16(gggggggg, 5);
							outA16[17]  = _mm_extract_epi16(bbbbbbbb, 5);
							outA16[18]  = _mm_extract_epi16(rrrrrrrr, 6);
							outA16[19]  = _mm_extract_epi16(gggggggg, 6);
							outA16[20]  = _mm_extract_epi16(bbbbbbbb, 6);
							outA16[21]  = _mm_extract_epi16(rrrrrrrr, 7);
							outA16[22]  = _mm_extract_epi16(gggggggg, 7);
							outA16[23]  = _mm_extract_epi16(bbbbbbbb, 7);

							outA16+=24;
							sptr += 24;
						}
					}
					else 
					if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							outA16[0] = sptr[0]>>dnshiftto13bit;
							outA16[1] = sptr[width]>>dnshiftto13bit;
							outA16[2] = sptr[width*2]>>dnshiftto13bit;
							sptr++;
							outA16+=3;
						}
					}
					else
					{
						for(; x<totalpixel8; x+=8)
						{
							__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)sptr); sptr+=8;
							rgbrgbrg = _mm_srli_epi16(rgbrgbrg, dnshiftto13bit);
							_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
						}

						for(; x<totalpixel; x++)
						{
							*outA16++ = *sptr++>>dnshiftto13bit;
						}
					}
					output += pitch;
				}
			}
			break;

		case COLOR_FORMAT_RG64:
			if(whitepoint < 16)// assume white point is (1<13-1) && decoder->frame.white_point
			{
				int totalpixel = width;
				short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (short *)outA8;

					x=0;
					if(decoder->frame.white_point == whitepoint)
					{
						for(; x<totalpixel; x++)
						{
							*outA16++ = *signed_sptr++;
							*outA16++ = *signed_sptr++;
							*outA16++ = *signed_sptr++;
							*outA16++ = (1<<decoder->frame.white_point)-1;
						}
					}
					else
					{
						int shift = whitepoint - decoder->frame.white_point;

						for(; x<totalpixel; x++)
						{
							*outA16++ = *sptr++>>shift;
							*outA16++ = *sptr++>>shift;
							*outA16++ = *sptr++>>shift;
							*outA16++ = (1<<decoder->frame.white_point)-1;
						}
					}

					output += pitch;
				}
			}
			else
			if(saturate && upshiftto16bit)
			{
				int totalpixel = width * 4;
				int totalpixel8 = totalpixel & 0xfff8;
				unsigned short *outA16;
				for(lines=0; lines<height; lines++)
				{
					__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-((1<<(15-(upshiftto16bit-1)))-1));

					outA8 = output;
					outA16 = (unsigned short *)outA8;

					x=0;
					for(; x<totalpixel8; x+=8)
					{
						__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)sptr); sptr+=8;

						//limit 0 to white point
						rgbrgbrg = _mm_adds_epi16(rgbrgbrg, overflowprotectRGB_epi16);
						rgbrgbrg = _mm_subs_epu16(rgbrgbrg, overflowprotectRGB_epi16);

						rgbrgbrg = _mm_slli_epi16(rgbrgbrg, upshiftto16bit);		// 0 to 65535
						_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
					}

					for(; x<totalpixel; x++)
					{
						int rgb = *sptr++<<upshiftto16bit;
						if(rgb>65535) rgb=65535; if(rgb<0) rgb=0;
						 *outA16++ = rgb;
					}
					output += pitch;
				}
			}
			else
			{
				int totalpixel = width * 4;
				int totalpixel8 = totalpixel & 0xfff8;
				unsigned short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (unsigned short *)outA8;

					x=0;
					for(; x<totalpixel8; x+=8)
					{
						__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)sptr); sptr+=8;
						rgbrgbrg = _mm_slli_epi16(rgbrgbrg, upshiftto16bit);
						_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
					}

					for(; x<totalpixel; x++)
					{
						*outA16++ = *sptr++<<upshiftto16bit;
						if(whitepoint < 16)// assume white point is (1<13-1) && decoder->frame.white_point
						{
							int totalpixel = width * 3;
							int totalpixel8 = totalpixel & 0xfff8;
							short *outA16;
							for(lines=0; lines<height; lines++)
							{
								outA8 = output;
								outA16 = (short *)outA8;

								x=0;
								if(decoder->frame.white_point == whitepoint)
								{
									for(; x<totalpixel8; x+=8)
									{
										__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)signed_sptr); signed_sptr+=8;
										_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
									}

									for(; x<totalpixel; x++)
									{
										*outA16++ = *signed_sptr++;
									}
								}
								else
								{
									int shift = whitepoint - decoder->frame.white_point;
									for(; x<totalpixel8; x+=8)
									{
										__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)sptr); sptr+=8;
										rgbrgbrg = _mm_srli_epi16(rgbrgbrg, shift);
										_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
									}

									for(; x<totalpixel; x++)
									{
										*outA16++ = *sptr++>>shift;
									}
								}

								output += pitch;
							}
						}
						else
						if(saturate && upshiftto16bit)
						{
							int totalpixel = width * 3;
							int totalpixel8 = totalpixel & 0xfff8;
							unsigned short *outA16;
							for(lines=0; lines<height; lines++)
							{
								__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-((1<<(15-(upshiftto16bit-1)))-1));

								outA8 = output;
								outA16 = (unsigned short *)outA8;

								x=0;
								for(; x<totalpixel8; x+=8)
								{
									__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)sptr); sptr+=8;

									//limit 0 to white point
									rgbrgbrg = _mm_adds_epi16(rgbrgbrg, overflowprotectRGB_epi16);
									rgbrgbrg = _mm_subs_epu16(rgbrgbrg, overflowprotectRGB_epi16);

									rgbrgbrg = _mm_slli_epi16(rgbrgbrg, upshiftto16bit);		// 0 to 65535
									_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
								}

								for(; x<totalpixel; x++)
								{
									int rgb = *sptr++<<upshiftto16bit;
									if(rgb>65535) rgb=65535; if(rgb<0) rgb=0;
									 *outA16++ = rgb;
								}
								output += pitch;
							}
						}
						else
						{
							int totalpixel = width * 3;
							int totalpixel8 = totalpixel & 0xfff8;
							unsigned short *outA16;
							for(lines=0; lines<height; lines++)
							{
								outA8 = output;
								outA16 = (unsigned short *)outA8;

								x=0;
								for(; x<totalpixel8; x+=8)
								{
									__m128i rgbrgbrg = _mm_loadu_si128((__m128i *)sptr); sptr+=8;
									rgbrgbrg = _mm_slli_epi16(rgbrgbrg, upshiftto16bit);
									_mm_storeu_si128((__m128i *)outA16, rgbrgbrg); outA16+=8;
								}

								for(; x<totalpixel; x++)
								{
									*outA16++ = *sptr++<<upshiftto16bit;
								}
								output += pitch;
							}
						}
						break;
					}
					output += pitch;
				}
			}
			break;


		case COLOR_FORMAT_AB10:
		case COLOR_FORMAT_AR10:
		case COLOR_FORMAT_RG30:
			if(saturate)
			{
				uint32_t *outA32;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA32 = (uint32_t *)outA8;

					if(format == COLOR_FORMAT_AR10)
					{
						if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
						{
							for(x=0; x<width; x+=8)
							{
								int xx;
								for(xx=0;xx<8; xx++)
								{
									int r,g,b;
									r = signed_sptr[0]>>dnshiftto10bit;
									g = signed_sptr[8]>>dnshiftto10bit;
									b = signed_sptr[16]>>dnshiftto10bit;
									signed_sptr++;

									if(r>1023) r=1023; if(r<0) r=0;
									if(g>1023) g=1023; if(g<0) g=0;
									if(b>1023) b=1023; if(b<0) b=0;

									*outA32++ = (r<<20)|(g<<10)|(b);
								}
								signed_sptr += 16;
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{
								int r = signed_sptr[0]>>dnshiftto10bit;
								int g = signed_sptr[1]>>dnshiftto10bit;
								int b = signed_sptr[2]>>dnshiftto10bit;
								signed_sptr+=3;

								if(r>1023) r=1023; if(r<0) r=0;
								if(g>1023) g=1023; if(g<0) g=0;
								if(b>1023) b=1023; if(b<0) b=0;

								*outA32++ = (r<<20)|(g<<10)|(b);
							}
						}
					}
					else
					{
						if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
						{
							for(x=0; x<width; x+=8)
							{
								int xx;
								for(xx=0;xx<8; xx++)
								{
									int r,g,b;
									r = signed_sptr[0]>>dnshiftto10bit;
									g = signed_sptr[8]>>dnshiftto10bit;
									b = signed_sptr[16]>>dnshiftto10bit;
									signed_sptr++;

									if(r>1023) r=1023; if(r<0) r=0;
									if(g>1023) g=1023; if(g<0) g=0;
									if(b>1023) b=1023; if(b<0) b=0;

									*outA32++ = r|(g<<10)|(b<<20);
								}
								signed_sptr += 16;
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{
								int r = signed_sptr[0]>>dnshiftto10bit;
								int g = signed_sptr[1]>>dnshiftto10bit;
								int b = signed_sptr[2]>>dnshiftto10bit;
								signed_sptr+=3;

								if(r>1023) r=1023; if(r<0) r=0;
								if(g>1023) g=1023; if(g<0) g=0;
								if(b>1023) b=1023; if(b<0) b=0;

								*outA32++ = r|(g<<10)|(b<<20);
							}
						}
					}
					output += pitch;
				}
			}
			else
			{
				uint32_t *outA32;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA32 = (uint32_t *)outA8;


					if(format == COLOR_FORMAT_AR10)
					{
						if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
						{
							for(x=0; x<width; x+=8)
							{
								int xx;
								for(xx=0;xx<8; xx++)
								{
									int r,g,b;
									r = sptr[0]>>dnshiftto10bit;
									g = sptr[8]>>dnshiftto10bit;
									b = sptr[16]>>dnshiftto10bit;
									sptr++;

									*outA32++ = (r<<20)|(g<<10)|(b);
								}
								sptr += 16;
							}
						}
						else if(flags & ACTIVEMETADATA_PLANAR)
						{
							for(x=0; x<width; x++)
							{
								int r,g,b;
								r = sptr[0]>>dnshiftto10bit;
								g = sptr[width]>>dnshiftto10bit;
								b = sptr[width*2]>>dnshiftto10bit;
								sptr++;

								*outA32++ = (r<<20)|(g<<10)|(b);
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{
								int r = sptr[0]>>dnshiftto10bit;
								int g = sptr[1]>>dnshiftto10bit;
								int b = sptr[2]>>dnshiftto10bit;
								sptr+=3;

								*outA32++ = (r<<20)|(g<<10)|(b);
							}
						}
					}
                    else
					{
						if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
						{
							for(x=0; x<width; x+=8)
							{
								int xx;
								for(xx=0;xx<8; xx++)
								{
									int r,g,b;
									r = sptr[0]>>dnshiftto10bit;
									g = sptr[8]>>dnshiftto10bit;
									b = sptr[16]>>dnshiftto10bit;
									sptr++;

									*outA32++ = r|(g<<10)|(b<<20);
								}
								sptr += 16;
							}
						}
						else if(flags & ACTIVEMETADATA_PLANAR)
						{
							for(x=0; x<width; x++)
							{
								int r,g,b;
								r = sptr[0]>>dnshiftto10bit;
								g = sptr[width]>>dnshiftto10bit;
								b = sptr[width*2]>>dnshiftto10bit;
								sptr++;

								*outA32++ = r|(g<<10)|(b<<20);
							}
						}
						else
						{
							for(x=0; x<width; x++)
							{
								int r = sptr[0]>>dnshiftto10bit;
								int g = sptr[1]>>dnshiftto10bit;
								int b = sptr[2]>>dnshiftto10bit;
								sptr+=3;

								*outA32++ = r|(g<<10)|(b<<20);
							}
						}
					}
					output += pitch;
				}
			}
			break;

		case COLOR_FORMAT_R210:
			if(saturate)
			{
				uint32_t *outA32;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA32 = (uint32_t *)outA8;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								int r,g,b;
								r = signed_sptr[0]>>dnshiftto10bit;
								g = signed_sptr[8]>>dnshiftto10bit;
								b = signed_sptr[16]>>dnshiftto10bit;
								signed_sptr++;

								if(r>1023) r=1023; if(r<0) r=0;
								if(g>1023) g=1023; if(g<0) g=0;
								if(b>1023) b=1023; if(b<0) b=0;

								*outA32++ = _bswap((r<<20)|(g<<10)|(b));
							}
							signed_sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							int r,g,b;
							r = signed_sptr[0]>>dnshiftto10bit;
							g = signed_sptr[width]>>dnshiftto10bit;
							b = signed_sptr[width*2]>>dnshiftto10bit;
							signed_sptr++;

							if(r>1023) r=1023; if(r<0) r=0;
							if(g>1023) g=1023; if(g<0) g=0;
							if(b>1023) b=1023; if(b<0) b=0;

							*outA32++ = _bswap((r<<20)|(g<<10)|(b));
						}
					}
					else
					{
						for(x=0; x<width; x++)
						{
							int r = signed_sptr[0]>>dnshiftto10bit;
							int g = signed_sptr[1]>>dnshiftto10bit;
							int b = signed_sptr[2]>>dnshiftto10bit;

							if(r>1023) r=1023; if(r<0) r=0;
							if(g>1023) g=1023; if(g<0) g=0;
							if(b>1023) b=1023; if(b<0) b=0;

							*outA32++ = _bswap((r<<20)|(g<<10)|(b));
							signed_sptr+=3;
						}
					}
					output += pitch;
				}
			}
			else
			{
				uint32_t *outA32;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA32 = (uint32_t *)outA8;

					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								int r,g,b;
								r = sptr[0]>>dnshiftto10bit;
								g = sptr[8]>>dnshiftto10bit;
								b = sptr[16]>>dnshiftto10bit;
								sptr++;

								*outA32++ = _bswap((r<<20)|(g<<10)|(b));
							}
							sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							int r,g,b;
							r = sptr[0]>>dnshiftto10bit;
							g = sptr[width]>>dnshiftto10bit;
							b = sptr[width*2]>>dnshiftto10bit;
							sptr++;

							*outA32++ = _bswap((r<<20)|(g<<10)|(b));
						}
					}
					else
					{
						for(x=0; x<width; x++)
						{
							int r = sptr[0]>>dnshiftto10bit;
							int g = sptr[1]>>dnshiftto10bit;
							int b = sptr[2]>>dnshiftto10bit;
							sptr +=3;

							*outA32++ = _bswap((r<<20)|(g<<10)|(b));
						}
					}
					output += pitch;
				}
			}
			break;


		case COLOR_FORMAT_DPX0:
			if(saturate)
			{
				uint32_t *outA32;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA32 = (uint32_t *)outA8;

					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								int r,g,b;
								r = signed_sptr[0]>>dnshiftto10bit;
								g = signed_sptr[8]>>dnshiftto10bit;
								b = signed_sptr[16]>>dnshiftto10bit;
								signed_sptr++;

								if(r>1023) r=1023; if(r<0) r=0;
								if(g>1023) g=1023; if(g<0) g=0;
								if(b>1023) b=1023; if(b<0) b=0;

								*outA32++ = _bswap((r<<22)|(g<<12)|(b<<2));
							}
							signed_sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							int r,g,b;
							r = signed_sptr[0]>>dnshiftto10bit;
							g = signed_sptr[width]>>dnshiftto10bit;
							b = signed_sptr[width*2]>>dnshiftto10bit;
							signed_sptr++;

							if(r>1023) r=1023; if(r<0) r=0;
							if(g>1023) g=1023; if(g<0) g=0;
							if(b>1023) b=1023; if(b<0) b=0;

							*outA32++ = _bswap((r<<22)|(g<<12)|(b<<2));
						}
					}
					else
					{
						for(x=0; x<width; x++)
						{
							int r = signed_sptr[0]>>dnshiftto10bit;
							int g = signed_sptr[1]>>dnshiftto10bit;
							int b = signed_sptr[2]>>dnshiftto10bit;

							if(r>1023) r=1023; if(r<0) r=0;
							if(g>1023) g=1023; if(g<0) g=0;
							if(b>1023) b=1023; if(b<0) b=0;

							*outA32++ = _bswap((r<<22)|(g<<12)|(b<<2));
							signed_sptr+=3;
						}
					}
					output += pitch;
				}
			}
			else
			{
				uint32_t *outA32;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA32 = (uint32_t *)outA8;

					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								int r,g,b;
								r = sptr[0]>>dnshiftto10bit;
								g = sptr[8]>>dnshiftto10bit;
								b = sptr[16]>>dnshiftto10bit;
								sptr++;

								*outA32++ = _bswap((r<<22)|(g<<12)|(b<<2));
							}
							sptr += 16;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							int r,g,b;
							r = sptr[0]>>dnshiftto10bit;
							g = sptr[width]>>dnshiftto10bit;
							b = sptr[width*2]>>dnshiftto10bit;
							sptr++;

							*outA32++ = _bswap((r<<22)|(g<<12)|(b<<2));
						}
					}
					else
					{
						for(x=0; x<width; x++)
						{
							int r = sptr[0]>>dnshiftto10bit;
							int g = sptr[1]>>dnshiftto10bit;
							int b = sptr[2]>>dnshiftto10bit;

							*outA32++ = _bswap((r<<22)|(g<<12)|(b<<2));
							sptr+=3;
						}
					}
					output += pitch;
				}
			}
			break;


		case COLOR_FORMAT_V210:
		case COLOR_FORMAT_YU64:
		case COLOR_FORMAT_YR16:
			{
				// TODO: Cleanup possibility 
				//	for lines=0; lines<height; lines++
				//		if
				//			colorformatdone
				//				-centre weight conversion to planar 422 buffer
				//			true
				//				-convert line to planar 422 buffer
				//		ConvertYUVStripPlanarToV210() V210, YU64, YR16
				//int lines,y, y2, u, v, r, g, b, r2, g2, b2;

				if(colorformatdone)
				{
					if(flags & ACTIVEMETADATA_PLANAR)
					{
						PIXEL *plane_array[3];
						int plane_pitch[3];
						int colwidth = width & ~15;
						ROI newroi;
						int lastU0, lastV0;

						for(lines=0; lines<height; lines++)
						{
							__m128i *srcU = (__m128i *)&sptr[width];
							__m128i *srcV = (__m128i *)&sptr[width*2];
							__m128i *dstV = (__m128i *)&sptr[width];
							__m128i *dstU = (__m128i *)&sptr[width*2];
							const __m128i mask_epi32 = _mm_set1_epi32(0xffff);

							plane_array[0] = (PIXEL *)&sptr[0];
							plane_array[1] = (PIXEL *)&sptr[width];
							plane_array[2] = (PIXEL *)&sptr[width*2];

							plane_pitch[0] = width * 2 * 2;
							plane_pitch[1] = width * 2 * 2;
							plane_pitch[2] = width * 2 * 2;

							newroi.width = width;
							newroi.height = 1;

							// 4:4:4 to 4:2:2 // U = (U1+2.U2+U3)/4 (correct centre weighting)
							for(x=0;x<colwidth;x+=16)
							{
								__m128i u1_output_epi16;
								__m128i u2_output_epi16;
								__m128i v1_output_epi16;
								__m128i v2_output_epi16;
								__m128i double1_epi16;
								__m128i double2_epi16;
								__m128i left1_epi16;
								__m128i left2_epi16;
								__m128i right1_epi16;
								__m128i right2_epi16;

								u1_output_epi16 = _mm_load_si128(srcU++);
								u2_output_epi16 = _mm_load_si128(srcU++);
								v1_output_epi16 = _mm_load_si128(srcV++);
								v2_output_epi16 = _mm_load_si128(srcV++);


								if(x == 0)
								{
									lastU0 = _mm_extract_epi16(u1_output_epi16, 0);
									lastV0 = _mm_extract_epi16(v1_output_epi16, 0);
								}

								double1_epi16 = _mm_adds_epu16(u1_output_epi16, u1_output_epi16);
								double2_epi16 = _mm_adds_epu16(u2_output_epi16, u2_output_epi16);
								left1_epi16 = _mm_slli_si128(u1_output_epi16, 2);
								left2_epi16 = _mm_slli_si128(u2_output_epi16, 2);
								left1_epi16 = _mm_insert_epi16(left1_epi16, lastU0, 0);
								left2_epi16 = _mm_insert_epi16(left2_epi16, _mm_extract_epi16(u1_output_epi16, 7), 0);
								right1_epi16 = _mm_srli_si128(u1_output_epi16, 2);
								right2_epi16 = _mm_srli_si128(u2_output_epi16, 2);
								lastU0 = _mm_extract_epi16(u2_output_epi16, 7);

								u1_output_epi16 = _mm_adds_epu16(double1_epi16, left1_epi16);
								u1_output_epi16 = _mm_adds_epu16(u1_output_epi16, right1_epi16);
								u1_output_epi16 = _mm_srli_epi16(u1_output_epi16, 2);
								u2_output_epi16 = _mm_adds_epu16(double2_epi16, left2_epi16);
								u2_output_epi16 = _mm_adds_epu16(u2_output_epi16, right2_epi16);
								u2_output_epi16 = _mm_srli_epi16(u2_output_epi16, 2);

								u1_output_epi16 = _mm_and_si128(u1_output_epi16, mask_epi32);
								u2_output_epi16 = _mm_and_si128(u2_output_epi16, mask_epi32);

								double1_epi16 = _mm_adds_epu16(v1_output_epi16, v1_output_epi16);
								double2_epi16 = _mm_adds_epu16(v2_output_epi16, v2_output_epi16);
								left1_epi16 = _mm_slli_si128(v1_output_epi16, 2);
								left2_epi16 = _mm_slli_si128(v2_output_epi16, 2);
								left1_epi16 = _mm_insert_epi16(left1_epi16, lastV0, 0);
								left2_epi16 = _mm_insert_epi16(left2_epi16, _mm_extract_epi16(v1_output_epi16, 7), 0);
								right1_epi16 = _mm_srli_si128(v1_output_epi16, 2);
								right2_epi16 = _mm_srli_si128(v2_output_epi16, 2);
								lastV0 = _mm_extract_epi16(v2_output_epi16, 7);

								v1_output_epi16 = _mm_adds_epu16(double1_epi16, left1_epi16);
								v1_output_epi16 = _mm_adds_epu16(v1_output_epi16, right1_epi16);
								v1_output_epi16 = _mm_srli_epi16(v1_output_epi16, 2);
								v2_output_epi16 = _mm_adds_epu16(double2_epi16, left2_epi16);
								v2_output_epi16 = _mm_adds_epu16(v2_output_epi16, right2_epi16);
								v2_output_epi16 = _mm_srli_epi16(v2_output_epi16, 2);

								v1_output_epi16 = _mm_and_si128(v1_output_epi16, mask_epi32);
								v2_output_epi16 = _mm_and_si128(v2_output_epi16, mask_epi32);

								u1_output_epi16 = _mm_packs_epi32 (u1_output_epi16, u2_output_epi16);
								v1_output_epi16 = _mm_packs_epi32 (v1_output_epi16, v2_output_epi16);

								_mm_store_si128(dstU++, u1_output_epi16);
								_mm_store_si128(dstV++, v1_output_epi16);
							}


							//TODO support YU64 as well, so we could YU64 this way
							ConvertYUVStripPlanarToV210(plane_array, plane_pitch, newroi, output,
													pitch, width, format, colorspace, whitepoint);

							sptr += width*3;
							output += pitch;
						}

					}
					else
					{
						assert(0);
					}
				}
				else //RGB to YUV required
				{
					//int lines,y, y2, u, v, r, g, b, r2, g2, b2;
					__m128i rrrrrrrr = _mm_set1_epi16(0);
					__m128i gggggggg = _mm_set1_epi16(0);
					__m128i bbbbbbbb = _mm_set1_epi16(0);
					__m128i yyyyyyyy;
					__m128i yyyyyyy2;
					__m128i uuuuuuuu;
					__m128i vvvvvvvv;
					__m128i tttttttt;
					
					__m128i overflowprotectYUV_epi16 = _mm_set1_epi16(0x7fff-0x3ff); //10-bit
					__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-0x1fff);
					const __m128i mask_epi32 = _mm_set1_epi32(0xffff);
					PIXEL16U *YU64start;
					PIXEL16U *YU64;
					__m128i *sptr_m128i = (__m128i*)sptr;
									
					__m128i *sptrR_m128i = (__m128i*)sptr;
					__m128i *sptrG_m128i = (__m128i*)(sptr+width);
					__m128i *sptrB_m128i = (__m128i*)(sptr+width*2);


					for(lines=0; lines<height; lines++)
					{
						//int colwidth = width & ~15;
						YU64start = sptr;
						YU64 = sptr;

						{
							int lastU0;
							int lastV0;
							PIXEL16U *output16U = (PIXEL16U *)output;
							uint32_t *v210_output_ptr = (uint32_t *)output;
							__m128i *ptrYUYV = (__m128i *)output16U;
							__m128i *ptrY = (__m128i *)output16U;
							__m128i *ptrV = (__m128i *)&output16U[width];
							__m128i *ptrU = (__m128i *)&output16U[width*3/2];
							unsigned short Y[32],U[16],V[16];
							int width16 = (width >> 4) << 4;

							if(cg2vs)
							{
								ConvertCGRGBtoVSRGB((PIXEL *)sptr, width, whitepoint, flags);
							}

							for(x=0; x<width16; x+=16)
							{
								__m128i u1_output_epi16;
								__m128i u2_output_epi16;
								__m128i v1_output_epi16;
								__m128i v2_output_epi16;

								if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
								{
									rrrrrrrr = _mm_load_si128(sptr_m128i++);
									gggggggg = _mm_load_si128(sptr_m128i++);
									bbbbbbbb = _mm_load_si128(sptr_m128i++);
								}
								else if(flags & ACTIVEMETADATA_PLANAR)
								{
									rrrrrrrr = _mm_load_si128(sptrR_m128i++);
									gggggggg = _mm_load_si128(sptrG_m128i++);
									bbbbbbbb = _mm_load_si128(sptrB_m128i++);
								}
								else
								{
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[0], 0);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[1], 0);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[2], 0);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[3], 1);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[4], 1);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[5], 1);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[6], 2);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[7], 2);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[8], 2);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[9], 3);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[10], 3);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[11], 3);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[12], 4);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[13], 4);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[14], 4);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[15], 5);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[16], 5);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[17], 5);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[18], 6);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[19], 6);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[20], 6);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[21], 7);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[22], 7);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[23], 7);

									sptr += 24;
								}


								if(dnshiftto13bit < 0)
								{
									rrrrrrrr = _mm_slli_epi16(rrrrrrrr, -dnshiftto13bit);		//13-bit
									gggggggg = _mm_slli_epi16(gggggggg, -dnshiftto13bit);
									bbbbbbbb = _mm_slli_epi16(bbbbbbbb, -dnshiftto13bit);
								}
								else if(whitepoint == 16)
								{
									rrrrrrrr = _mm_srli_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
									gggggggg = _mm_srli_epi16(gggggggg, dnshiftto13bit);
									bbbbbbbb = _mm_srli_epi16(bbbbbbbb, dnshiftto13bit);
								}
								else
								{
									rrrrrrrr = _mm_srai_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
									gggggggg = _mm_srai_epi16(gggggggg, dnshiftto13bit);
									bbbbbbbb = _mm_srai_epi16(bbbbbbbb, dnshiftto13bit);
								}

								if(saturate)
								{
									rrrrrrrr = _mm_adds_epi16(rrrrrrrr, overflowprotectRGB_epi16);
									rrrrrrrr = _mm_subs_epu16(rrrrrrrr, overflowprotectRGB_epi16);

									gggggggg = _mm_adds_epi16(gggggggg, overflowprotectRGB_epi16);
									gggggggg = _mm_subs_epu16(gggggggg, overflowprotectRGB_epi16);

									bbbbbbbb = _mm_adds_epi16(bbbbbbbb, overflowprotectRGB_epi16);
									bbbbbbbb = _mm_subs_epu16(bbbbbbbb, overflowprotectRGB_epi16);
								}

								yyyyyyyy = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(y_rmult)); //15 bit
								tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(y_gmult));
								yyyyyyyy = _mm_adds_epi16(yyyyyyyy, tttttttt);
								tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(y_bmult));
								yyyyyyyy = _mm_adds_epi16(yyyyyyyy, tttttttt);
								yyyyyyyy = _mm_srai_epi16(yyyyyyyy, 2); //12 to 10-bit
								yyyyyyyy = _mm_adds_epi16(yyyyyyyy, _mm_set1_epi16(yoffset*4)); //16 = 64 in 10-bit

								uuuuuuuu = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(u_rmult)); //15 bit
								tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(u_gmult));
								uuuuuuuu = _mm_adds_epi16(uuuuuuuu, tttttttt);
								tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(u_bmult));
								uuuuuuuu = _mm_adds_epi16(uuuuuuuu, tttttttt);
								uuuuuuuu = _mm_srai_epi16(uuuuuuuu, 2); //12 to 10-bit
								uuuuuuuu = _mm_adds_epi16(uuuuuuuu, _mm_set1_epi16(512));//128 = 512 in 10-bit

								vvvvvvvv = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(v_rmult)); //15 bit
								tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(v_gmult));
								vvvvvvvv = _mm_adds_epi16(vvvvvvvv, tttttttt);
								tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(v_bmult));
								vvvvvvvv = _mm_adds_epi16(vvvvvvvv, tttttttt);
								vvvvvvvv = _mm_srai_epi16(vvvvvvvv, 2);//12 to 10-bit
								vvvvvvvv = _mm_adds_epi16(vvvvvvvv, _mm_set1_epi16(512));//128 = 512 in 10-bit

								u1_output_epi16 = uuuuuuuu;
								v1_output_epi16 = vvvvvvvv;



								if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
								{
									rrrrrrrr = _mm_load_si128(sptr_m128i++);
									gggggggg = _mm_load_si128(sptr_m128i++);
									bbbbbbbb = _mm_load_si128(sptr_m128i++);
								}
								else if(flags & ACTIVEMETADATA_PLANAR)
								{
									rrrrrrrr = _mm_load_si128(sptrR_m128i++);
									gggggggg = _mm_load_si128(sptrG_m128i++);
									bbbbbbbb = _mm_load_si128(sptrB_m128i++);
								}
								else
								{
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[0], 0);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[1], 0);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[2], 0);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[3], 1);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[4], 1);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[5], 1);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[6], 2);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[7], 2);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[8], 2);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[9], 3);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[10], 3);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[11], 3);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[12], 4);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[13], 4);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[14], 4);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[15], 5);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[16], 5);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[17], 5);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[18], 6);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[19], 6);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[20], 6);
									rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[21], 7);
									gggggggg = _mm_insert_epi16(gggggggg, sptr[22], 7);
									bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[23], 7);

									sptr += 24;
								}


								if(dnshiftto13bit < 0)
								{
									rrrrrrrr = _mm_slli_epi16(rrrrrrrr, -dnshiftto13bit);		//13-bit
									gggggggg = _mm_slli_epi16(gggggggg, -dnshiftto13bit);
									bbbbbbbb = _mm_slli_epi16(bbbbbbbb, -dnshiftto13bit);
								}
								else if(whitepoint == 16)
								{
									rrrrrrrr = _mm_srli_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
									gggggggg = _mm_srli_epi16(gggggggg, dnshiftto13bit);
									bbbbbbbb = _mm_srli_epi16(bbbbbbbb, dnshiftto13bit);
								}
								else
								{
									rrrrrrrr = _mm_srai_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
									gggggggg = _mm_srai_epi16(gggggggg, dnshiftto13bit);
									bbbbbbbb = _mm_srai_epi16(bbbbbbbb, dnshiftto13bit);
								}


								if(saturate)
								{
									rrrrrrrr = _mm_adds_epi16(rrrrrrrr, overflowprotectRGB_epi16);
									rrrrrrrr = _mm_subs_epu16(rrrrrrrr, overflowprotectRGB_epi16);

									gggggggg = _mm_adds_epi16(gggggggg, overflowprotectRGB_epi16);
									gggggggg = _mm_subs_epu16(gggggggg, overflowprotectRGB_epi16);

									bbbbbbbb = _mm_adds_epi16(bbbbbbbb, overflowprotectRGB_epi16);
									bbbbbbbb = _mm_subs_epu16(bbbbbbbb, overflowprotectRGB_epi16);
								}

								yyyyyyy2 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(y_rmult)); //15 bit
								tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(y_gmult));
								yyyyyyy2 = _mm_adds_epi16(yyyyyyy2, tttttttt);
								tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(y_bmult));
								yyyyyyy2 = _mm_adds_epi16(yyyyyyy2, tttttttt);
								yyyyyyy2 = _mm_srai_epi16(yyyyyyy2, 2); //12 to 10-bit
								yyyyyyy2 = _mm_adds_epi16(yyyyyyy2, _mm_set1_epi16(yoffset*4)); //16 = 64 in 10-bit

								uuuuuuuu = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(u_rmult)); //15 bit
								tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(u_gmult));
								uuuuuuuu = _mm_adds_epi16(uuuuuuuu, tttttttt);
								tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(u_bmult));
								uuuuuuuu = _mm_adds_epi16(uuuuuuuu, tttttttt);
								uuuuuuuu = _mm_srai_epi16(uuuuuuuu, 2); //12 to 10-bit
								uuuuuuuu = _mm_adds_epi16(uuuuuuuu, _mm_set1_epi16(512));//128 = 512 in 10-bit

								vvvvvvvv = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(v_rmult)); //15 bit
								tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(v_gmult));
								vvvvvvvv = _mm_adds_epi16(vvvvvvvv, tttttttt);
								tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(v_bmult));
								vvvvvvvv = _mm_adds_epi16(vvvvvvvv, tttttttt);
								vvvvvvvv = _mm_srai_epi16(vvvvvvvv, 2);//12 to 10-bit
								vvvvvvvv = _mm_adds_epi16(vvvvvvvv, _mm_set1_epi16(512));//128 = 512 in 10-bit

								u2_output_epi16 = uuuuuuuu;
								v2_output_epi16 = vvvvvvvv;

								//4:4:4 to 4:2:2
								{
									__m128i double1_epi16;
									__m128i double2_epi16;
									__m128i left1_epi16;
									__m128i left2_epi16;
									__m128i right1_epi16;
									__m128i right2_epi16;


									if(x == 0)
									{
										lastU0 = _mm_extract_epi16(u1_output_epi16, 0);
										lastV0 = _mm_extract_epi16(v1_output_epi16, 0);
									}

									double1_epi16 = _mm_adds_epu16(u1_output_epi16, u1_output_epi16);
									double2_epi16 = _mm_adds_epu16(u2_output_epi16, u2_output_epi16);
									left1_epi16 = _mm_slli_si128(u1_output_epi16, 2);
									left2_epi16 = _mm_slli_si128(u2_output_epi16, 2);
									left1_epi16 = _mm_insert_epi16(left1_epi16, lastU0, 0);
									left2_epi16 = _mm_insert_epi16(left2_epi16, _mm_extract_epi16(u1_output_epi16, 7), 0);
									right1_epi16 = _mm_srli_si128(u1_output_epi16, 2);
									right2_epi16 = _mm_srli_si128(u2_output_epi16, 2);
									lastU0 = _mm_extract_epi16(u2_output_epi16, 7);

									u1_output_epi16 = _mm_adds_epu16(double1_epi16, left1_epi16);
									u1_output_epi16 = _mm_adds_epu16(u1_output_epi16, right1_epi16);
									u1_output_epi16 = _mm_srli_epi16(u1_output_epi16, 2);
									u2_output_epi16 = _mm_adds_epu16(double2_epi16, left2_epi16);
									u2_output_epi16 = _mm_adds_epu16(u2_output_epi16, right2_epi16);
									u2_output_epi16 = _mm_srli_epi16(u2_output_epi16, 2);

									u1_output_epi16 = _mm_and_si128(u1_output_epi16, mask_epi32);
									u2_output_epi16 = _mm_and_si128(u2_output_epi16, mask_epi32);

									double1_epi16 = _mm_adds_epu16(v1_output_epi16, v1_output_epi16);
									double2_epi16 = _mm_adds_epu16(v2_output_epi16, v2_output_epi16);
									left1_epi16 = _mm_slli_si128(v1_output_epi16, 2);
									left2_epi16 = _mm_slli_si128(v2_output_epi16, 2);
									left1_epi16 = _mm_insert_epi16(left1_epi16, lastV0, 0);
									left2_epi16 = _mm_insert_epi16(left2_epi16, _mm_extract_epi16(v1_output_epi16, 7), 0);
									right1_epi16 = _mm_srli_si128(v1_output_epi16, 2);
									right2_epi16 = _mm_srli_si128(v2_output_epi16, 2);
									lastV0 = _mm_extract_epi16(v2_output_epi16, 7);

									v1_output_epi16 = _mm_adds_epu16(double1_epi16, left1_epi16);
									v1_output_epi16 = _mm_adds_epu16(v1_output_epi16, right1_epi16);
									v1_output_epi16 = _mm_srli_epi16(v1_output_epi16, 2);
									v2_output_epi16 = _mm_adds_epu16(double2_epi16, left2_epi16);
									v2_output_epi16 = _mm_adds_epu16(v2_output_epi16, right2_epi16);
									v2_output_epi16 = _mm_srli_epi16(v2_output_epi16, 2);

									v1_output_epi16 = _mm_and_si128(v1_output_epi16, mask_epi32);
									v2_output_epi16 = _mm_and_si128(v2_output_epi16, mask_epi32);

									uuuuuuuu = _mm_packs_epi32 (u1_output_epi16, u2_output_epi16);
									vvvvvvvv = _mm_packs_epi32 (v1_output_epi16, v2_output_epi16);

								}
								//_mm_store_si128(YU64_m128i++, yyyyyyyy);
								//_mm_store_si128(YU64_m128i++, yyyyyyy2);
								//_mm_store_si128(YU64_m128i++, u1_output_epi16);
								//_mm_store_si128(YU64_m128i++, v1_output_epi16);

								// limit to 10-bit
								{
									yyyyyyyy = _mm_adds_epi16(yyyyyyyy, overflowprotectYUV_epi16);
									yyyyyyyy = _mm_subs_epu16(yyyyyyyy, overflowprotectYUV_epi16);

									uuuuuuuu = _mm_adds_epi16(uuuuuuuu, overflowprotectYUV_epi16);
									uuuuuuuu = _mm_subs_epu16(uuuuuuuu, overflowprotectYUV_epi16);

									vvvvvvvv = _mm_adds_epi16(vvvvvvvv, overflowprotectYUV_epi16);
									vvvvvvvv = _mm_subs_epu16(vvvvvvvv, overflowprotectYUV_epi16);
								}

								if(format == COLOR_FORMAT_YR16)
								{
									yyyyyyyy = _mm_slli_epi16(yyyyyyyy, 6);
									yyyyyyy2 = _mm_slli_epi16(yyyyyyy2, 6);
									uuuuuuuu = _mm_slli_epi16(uuuuuuuu, 6);
									vvvvvvvv = _mm_slli_epi16(vvvvvvvv, 6);
									_mm_store_si128(ptrY++, yyyyyyyy);
									_mm_store_si128(ptrY++, yyyyyyy2);
									_mm_store_si128(ptrU++, uuuuuuuu);
									_mm_store_si128(ptrV++, vvvvvvvv);
								}
								else
								{
									uint32_t yuv;

									if(format == COLOR_FORMAT_V210)
									{
										switch(x % 12)
										{
										case 0:
											_mm_storeu_si128((__m128i *)&Y[0], yyyyyyyy);
											_mm_storeu_si128((__m128i *)&U[0], uuuuuuuu);
											_mm_storeu_si128((__m128i *)&V[0], vvvvvvvv);
											_mm_storeu_si128((__m128i *)&Y[8], yyyyyyy2);

											// Assemble and store the first word of packed values
											yuv = (V[0] << V210_VALUE3_SHIFT) | (Y[0] << V210_VALUE2_SHIFT) | (U[0] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the second word of packed values
											yuv = (Y[2] << V210_VALUE3_SHIFT) | (U[1] << V210_VALUE2_SHIFT) | (Y[1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the third word of packed values
											yuv = (U[2] << V210_VALUE3_SHIFT) | (Y[3] << V210_VALUE2_SHIFT) | (V[1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the fourth word of packed values
											yuv = (Y[5] << V210_VALUE3_SHIFT) | (V[2] << V210_VALUE2_SHIFT) | (Y[4] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;


											// Assemble and store the first word of packed values
											yuv = (V[3+0] << V210_VALUE3_SHIFT) | (Y[6+0] << V210_VALUE2_SHIFT) | (U[3+0] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the second word of packed values
											yuv = (Y[6+2] << V210_VALUE3_SHIFT) | (U[3+1] << V210_VALUE2_SHIFT) | (Y[6+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the third word of packed values
											yuv = (U[3+2] << V210_VALUE3_SHIFT) | (Y[6+3] << V210_VALUE2_SHIFT) | (V[3+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the fourth word of packed values
											yuv = (Y[6+5] << V210_VALUE3_SHIFT) | (V[3+2] << V210_VALUE2_SHIFT) | (Y[6+4] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											Y[0] = Y[12];
											Y[1] = Y[13];
											Y[2] = Y[14];
											Y[3] = Y[15];

											U[0] = U[6];
											U[1] = U[7];

											V[0] = V[6];
											V[1] = V[7];
											break;


										case 4:
											_mm_storeu_si128((__m128i *)&Y[4], yyyyyyyy);
											_mm_storeu_si128((__m128i *)&U[2], uuuuuuuu);
											_mm_storeu_si128((__m128i *)&V[2], vvvvvvvv);
											_mm_storeu_si128((__m128i *)&Y[12], yyyyyyy2);

											// Assemble and store the first word of packed values
											yuv = (V[0] << V210_VALUE3_SHIFT) | (Y[0] << V210_VALUE2_SHIFT) | (U[0] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the second word of packed values
											yuv = (Y[2] << V210_VALUE3_SHIFT) | (U[1] << V210_VALUE2_SHIFT) | (Y[1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the third word of packed values
											yuv = (U[2] << V210_VALUE3_SHIFT) | (Y[3] << V210_VALUE2_SHIFT) | (V[1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the fourth word of packed values
											yuv = (Y[5] << V210_VALUE3_SHIFT) | (V[2] << V210_VALUE2_SHIFT) | (Y[4] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;


											// Assemble and store the first word of packed values
											yuv = (V[3+0] << V210_VALUE3_SHIFT) | (Y[6+0] << V210_VALUE2_SHIFT) | (U[3+0] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the second word of packed values
											yuv = (Y[6+2] << V210_VALUE3_SHIFT) | (U[3+1] << V210_VALUE2_SHIFT) | (Y[6+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the third word of packed values
											yuv = (U[3+2] << V210_VALUE3_SHIFT) | (Y[6+3] << V210_VALUE2_SHIFT) | (V[3+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the fourth word of packed values
											yuv = (Y[6+5] << V210_VALUE3_SHIFT) | (V[3+2] << V210_VALUE2_SHIFT) | (Y[6+4] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;


											// Assemble and store the first word of packed values
											yuv = (V[6+0] << V210_VALUE3_SHIFT) | (Y[12+0] << V210_VALUE2_SHIFT) | (U[6+0] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the second word of packed values
											yuv = (Y[12+2] << V210_VALUE3_SHIFT) | (U[6+1] << V210_VALUE2_SHIFT) | (Y[12+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the third word of packed values
											yuv = (U[6+2] << V210_VALUE3_SHIFT) | (Y[12+3] << V210_VALUE2_SHIFT) | (V[6+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the fourth word of packed values
											yuv = (Y[12+5] << V210_VALUE3_SHIFT) | (V[6+2] << V210_VALUE2_SHIFT) | (Y[12+4] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;


											Y[0] = Y[18];
											Y[1] = Y[19];

											U[0] = U[9];

											V[0] = V[9];
											break;


										case 8:
											_mm_storeu_si128((__m128i *)&Y[2], yyyyyyyy);
											_mm_storeu_si128((__m128i *)&U[1], uuuuuuuu);
											_mm_storeu_si128((__m128i *)&V[1], vvvvvvvv);
											_mm_storeu_si128((__m128i *)&Y[10], yyyyyyy2);

											// Assemble and store the first word of packed values
											yuv = (V[0] << V210_VALUE3_SHIFT) | (Y[0] << V210_VALUE2_SHIFT) | (U[0] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the second word of packed values
											yuv = (Y[2] << V210_VALUE3_SHIFT) | (U[1] << V210_VALUE2_SHIFT) | (Y[1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the third word of packed values
											yuv = (U[2] << V210_VALUE3_SHIFT) | (Y[3] << V210_VALUE2_SHIFT) | (V[1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the fourth word of packed values
											yuv = (Y[5] << V210_VALUE3_SHIFT) | (V[2] << V210_VALUE2_SHIFT) | (Y[4] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;


											// Assemble and store the first word of packed values
											yuv = (V[3+0] << V210_VALUE3_SHIFT) | (Y[6+0] << V210_VALUE2_SHIFT) | (U[3+0] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the second word of packed values
											yuv = (Y[6+2] << V210_VALUE3_SHIFT) | (U[3+1] << V210_VALUE2_SHIFT) | (Y[6+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the third word of packed values
											yuv = (U[3+2] << V210_VALUE3_SHIFT) | (Y[6+3] << V210_VALUE2_SHIFT) | (V[3+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the fourth word of packed values
											yuv = (Y[6+5] << V210_VALUE3_SHIFT) | (V[3+2] << V210_VALUE2_SHIFT) | (Y[6+4] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;


											// Assemble and store the first word of packed values
											yuv = (V[6+0] << V210_VALUE3_SHIFT) | (Y[12+0] << V210_VALUE2_SHIFT) | (U[6+0] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the second word of packed values
											yuv = (Y[12+2] << V210_VALUE3_SHIFT) | (U[6+1] << V210_VALUE2_SHIFT) | (Y[12+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the third word of packed values
											yuv = (U[6+2] << V210_VALUE3_SHIFT) | (Y[12+3] << V210_VALUE2_SHIFT) | (V[6+1] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the fourth word of packed values
											yuv = (Y[12+5] << V210_VALUE3_SHIFT) | (V[6+2] << V210_VALUE2_SHIFT) | (Y[12+4] << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											break;
										}
									}
									else if(format == COLOR_FORMAT_YU64) 
									{
										__m128i uvuvuvuv, yuyvyuyv;

										yyyyyyyy = _mm_slli_epi16(yyyyyyyy, 6);
										yyyyyyy2 = _mm_slli_epi16(yyyyyyy2, 6);
										uuuuuuuu = _mm_slli_epi16(uuuuuuuu, 6);
										vvvvvvvv = _mm_slli_epi16(vvvvvvvv, 6);

										uvuvuvuv = _mm_unpacklo_epi16(vvvvvvvv, uuuuuuuu);
										yuyvyuyv = _mm_unpacklo_epi16(yyyyyyyy, uvuvuvuv);
										_mm_store_si128(ptrYUYV++, yuyvyuyv);

										yuyvyuyv = _mm_unpackhi_epi16(yyyyyyyy, uvuvuvuv);
										_mm_store_si128(ptrYUYV++, yuyvyuyv);

										uvuvuvuv = _mm_unpackhi_epi16(vvvvvvvv, uuuuuuuu);
										yuyvyuyv = _mm_unpacklo_epi16(yyyyyyy2, uvuvuvuv);
										_mm_store_si128(ptrYUYV++, yuyvyuyv);

										yuyvyuyv = _mm_unpackhi_epi16(yyyyyyy2, uvuvuvuv);
										_mm_store_si128(ptrYUYV++, yuyvyuyv);
									}
								}
							}

							if(x<width)
							{
								unsigned long *yu64 = (unsigned long *)ptrYUYV;
								unsigned long *yr16Y = (unsigned long *)ptrY;
								unsigned long *yr16U = (unsigned long *)ptrU;
								unsigned long *yr16V = (unsigned long *)ptrV;
								

								for(;x<width;x+=4)
								{
									if(format == COLOR_FORMAT_YR16)
									{
										//TODO not fill with Black, very low priority
										*(yr16Y++) = (16<<16)|16;
										*(yr16Y++) = (16<<16)|16;
										*(yr16U++) = (128<<16)|16;
										*(yr16V++) = (128<<16)|16;
									}
									else
									{
										uint32_t yuv;

										// TODO not fill with Black, low priority

										if(format == COLOR_FORMAT_V210)
										{
											// Assemble and store the first word of packed values
											yuv = (512 << V210_VALUE3_SHIFT) | (64 << V210_VALUE2_SHIFT) | (512 << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the second word of packed values
											yuv = (64 << V210_VALUE3_SHIFT) | (512 << V210_VALUE2_SHIFT) | (64 << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

											// Assemble and store the third word of packed values
											yuv = (512 << V210_VALUE3_SHIFT) | (64 << V210_VALUE2_SHIFT) | (512 << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;
									
											yuv = (64 << V210_VALUE3_SHIFT) | (512 << V210_VALUE2_SHIFT) | (64 << V210_VALUE1_SHIFT);
											*(v210_output_ptr++) = yuv;

										}
										else if(format == COLOR_FORMAT_YU64) 
										{
										
											// TODO not fill with Black, low priority
											yuv = (128<<24)|(16<<8);
											*(yu64++) = yuv;
											*(yu64++) = yuv;
											*(yu64++) = yuv;
											*(yu64++) = yuv;
										}
									}
								}
							}
						}

					//	if(format == COLOR_FORMAT_V210)
					//		ConvertYUV16sRowToV210(YU64start, output, width);
					//	else if(format == COLOR_FORMAT_YU64)
					//		ConvertYUV16sRowToYU64(YU64start, output, width);

						output += pitch;
					}
				}
			}
			break;

		case COLOR_FORMAT_YVYU:
		case COLOR_FORMAT_UYVY:
		case COLOR_FORMAT_YUYV:
			{
				//int lines,y, y2, u, v, r, g, b, r2, g2, b2;

				if(colorformatdone)
				{
					__m128i yyyyyyyy;
					__m128i uuuuuuuu;
					__m128i vvvvvvvv;
					__m128i tttttttt;
					__m128i ditheryy;
					__m128i ditheruu;
					__m128i dithervv;
					__m128i overflowprotectYUV_epi16 = _mm_set1_epi16(0x7fff-0xff);

					for(lines=linenum; lines<linenum+height; lines++)
					{
						outA8 = output;
						if(lines & 1)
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

						for(x=0; x<width; x+=8)
						{
							if(flags & ACTIVEMETADATA_PLANAR)
							{
								yyyyyyyy = _mm_loadu_si128((__m128i *)&sptr[0]);
								uuuuuuuu = _mm_loadu_si128((__m128i *)&sptr[width]);
								vvvvvvvv = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								sptr+=8;
							}
							else
							{
								yyyyyyyy = _mm_insert_epi16(yyyyyyyy, sptr[0], 0);
								uuuuuuuu = _mm_insert_epi16(uuuuuuuu, sptr[1], 0);
								vvvvvvvv = _mm_insert_epi16(vvvvvvvv, sptr[2], 0);
								yyyyyyyy = _mm_insert_epi16(yyyyyyyy, sptr[3], 1);
								uuuuuuuu = _mm_insert_epi16(uuuuuuuu, sptr[4], 1);
								vvvvvvvv = _mm_insert_epi16(vvvvvvvv, sptr[5], 1);
								yyyyyyyy = _mm_insert_epi16(yyyyyyyy, sptr[6], 2);
								uuuuuuuu = _mm_insert_epi16(uuuuuuuu, sptr[7], 2);
								vvvvvvvv = _mm_insert_epi16(vvvvvvvv, sptr[8], 2);
								yyyyyyyy = _mm_insert_epi16(yyyyyyyy, sptr[9], 3);
								uuuuuuuu = _mm_insert_epi16(uuuuuuuu, sptr[10], 3);
								vvvvvvvv = _mm_insert_epi16(vvvvvvvv, sptr[11], 3);
								yyyyyyyy = _mm_insert_epi16(yyyyyyyy, sptr[12], 4);
								uuuuuuuu = _mm_insert_epi16(uuuuuuuu, sptr[13], 4);
								vvvvvvvv = _mm_insert_epi16(vvvvvvvv, sptr[14], 4);
								yyyyyyyy = _mm_insert_epi16(yyyyyyyy, sptr[15], 5);
								uuuuuuuu = _mm_insert_epi16(uuuuuuuu, sptr[16], 5);
								vvvvvvvv = _mm_insert_epi16(vvvvvvvv, sptr[17], 5);
								yyyyyyyy = _mm_insert_epi16(yyyyyyyy, sptr[18], 6);
								uuuuuuuu = _mm_insert_epi16(uuuuuuuu, sptr[19], 6);
								vvvvvvvv = _mm_insert_epi16(vvvvvvvv, sptr[20], 6);
								yyyyyyyy = _mm_insert_epi16(yyyyyyyy, sptr[21], 7);
								uuuuuuuu = _mm_insert_epi16(uuuuuuuu, sptr[22], 7);
								vvvvvvvv = _mm_insert_epi16(vvvvvvvv, sptr[23], 7);

								sptr += 24;
							}

							yyyyyyyy = _mm_srai_epi16(yyyyyyyy, 1);
							uuuuuuuu = _mm_srai_epi16(uuuuuuuu, 1);
							vvvvvvvv = _mm_srai_epi16(vvvvvvvv, 1);

							yyyyyyyy = _mm_adds_epi16(yyyyyyyy, ditheryy);
							yyyyyyyy = _mm_srai_epi16(yyyyyyyy, 4);

							tttttttt = _mm_slli_si128(uuuuuuuu, 2);
							uuuuuuuu = _mm_adds_epi16(uuuuuuuu, tttttttt);
							uuuuuuuu = _mm_adds_epi16(uuuuuuuu, ditheruu);
							uuuuuuuu = _mm_srai_epi16(uuuuuuuu, 5);

							tttttttt = _mm_slli_si128(vvvvvvvv, 2);
							vvvvvvvv = _mm_adds_epi16(vvvvvvvv, tttttttt);
							vvvvvvvv = _mm_adds_epi16(vvvvvvvv, dithervv);
							vvvvvvvv = _mm_srai_epi16(vvvvvvvv, 5);

							{
								yyyyyyyy = _mm_adds_epi16(yyyyyyyy, overflowprotectYUV_epi16);
								yyyyyyyy = _mm_subs_epu16(yyyyyyyy, overflowprotectYUV_epi16);

								uuuuuuuu = _mm_adds_epi16(uuuuuuuu, overflowprotectYUV_epi16);
								uuuuuuuu = _mm_subs_epu16(uuuuuuuu, overflowprotectYUV_epi16);

								vvvvvvvv = _mm_adds_epi16(vvvvvvvv, overflowprotectYUV_epi16);
								vvvvvvvv = _mm_subs_epu16(vvvvvvvv, overflowprotectYUV_epi16);
							}

							if (format == COLOR_FORMAT_YUYV) {
								outA8[0] = _mm_extract_epi16(yyyyyyyy, 0);
								outA8[1] = _mm_extract_epi16(uuuuuuuu, 1);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 1);
								outA8[3] = _mm_extract_epi16(vvvvvvvv, 1);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 2);
								outA8[1] = _mm_extract_epi16(uuuuuuuu, 3);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 3);
								outA8[3] = _mm_extract_epi16(vvvvvvvv, 3);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 4);
								outA8[1] = _mm_extract_epi16(uuuuuuuu, 5);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 5);
								outA8[3] = _mm_extract_epi16(vvvvvvvv, 5);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 6);
								outA8[1] = _mm_extract_epi16(uuuuuuuu, 7);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 7);
								outA8[3] = _mm_extract_epi16(vvvvvvvv, 7);
								outA8+=4;
							} else if (format == COLOR_FORMAT_UYVY) {
								outA8[0] = _mm_extract_epi16(uuuuuuuu, 1);
								outA8[1] = _mm_extract_epi16(yyyyyyyy, 0);
								outA8[2] = _mm_extract_epi16(vvvvvvvv, 1);
								outA8[3] = _mm_extract_epi16(yyyyyyyy, 1);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(uuuuuuuu, 3);
								outA8[1] = _mm_extract_epi16(yyyyyyyy, 2);
								outA8[2] = _mm_extract_epi16(vvvvvvvv, 3);
								outA8[3] = _mm_extract_epi16(yyyyyyyy, 3);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(uuuuuuuu, 5);
								outA8[1] = _mm_extract_epi16(yyyyyyyy, 4);
								outA8[2] = _mm_extract_epi16(vvvvvvvv, 5);
								outA8[3] = _mm_extract_epi16(yyyyyyyy, 5);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(uuuuuuuu, 7);
								outA8[1] = _mm_extract_epi16(yyyyyyyy, 6);
								outA8[2] = _mm_extract_epi16(vvvvvvvv, 7);
								outA8[3] = _mm_extract_epi16(yyyyyyyy, 7);
								outA8+=4;
							} else if (format == COLOR_FORMAT_YVYU) {
								outA8[0] = _mm_extract_epi16(yyyyyyyy, 0);
								outA8[1] = _mm_extract_epi16(vvvvvvvv, 1);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 1);
								outA8[3] = _mm_extract_epi16(uuuuuuuu, 1);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 2);
								outA8[1] = _mm_extract_epi16(vvvvvvvv, 3);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 3);
								outA8[3] = _mm_extract_epi16(uuuuuuuu, 3);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 4);
								outA8[1] = _mm_extract_epi16(vvvvvvvv, 5);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 5);
								outA8[3] = _mm_extract_epi16(uuuuuuuu, 5);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 6);
								outA8[1] = _mm_extract_epi16(vvvvvvvv, 7);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 7);
								outA8[3] = _mm_extract_epi16(uuuuuuuu, 7);
								outA8+=4;
							}
						}
						if(flags & ACTIVEMETADATA_PLANAR)
						{
							sptr += width*2;
						}
						output += pitch;
					}
				}
				else
				{
					//int lines,y, y2, u, v, r, g, b, r2, g2, b2;
					__m128i rrrrrrrr = _mm_set1_epi16(0);
					__m128i gggggggg = _mm_set1_epi16(0);
					__m128i bbbbbbbb = _mm_set1_epi16(0);
					__m128i yyyyyyyy;
					__m128i uuuuuuuu;
					__m128i vvvvvvvv;
					__m128i tttttttt;
					__m128i ditheryy;
					__m128i ditheruu;
					__m128i dithervv;

					__m128i overflowprotectYUV_epi16 = _mm_set1_epi16(0x7fff-0xff);
					__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-0x1fff);

					for(lines=linenum; lines<linenum+height; lines++)
					{
						outA8 = output;
						if(lines & 1)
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
						if(cg2vs)
						{
							ConvertCGRGBtoVSRGB((PIXEL *)sptr, width, whitepoint, flags);
						}

						for(x=0; x<width; x+=8)
						{
							if(flags & ACTIVEMETADATA_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[width]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								sptr+=8;
							}
							else if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[8]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[16]);
								sptr+=24;
							}
							else
							{
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[0], 0);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[1], 0);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[2], 0);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[3], 1);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[4], 1);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[5], 1);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[6], 2);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[7], 2);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[8], 2);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[9], 3);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[10], 3);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[11], 3);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[12], 4);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[13], 4);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[14], 4);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[15], 5);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[16], 5);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[17], 5);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[18], 6);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[19], 6);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[20], 6);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[21], 7);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[22], 7);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[23], 7);

								sptr += 24;
							}

							if(dnshiftto13bit < 0)
							{
								rrrrrrrr = _mm_slli_epi16(rrrrrrrr, -dnshiftto13bit);		//13-bit
								gggggggg = _mm_slli_epi16(gggggggg, -dnshiftto13bit);
								bbbbbbbb = _mm_slli_epi16(bbbbbbbb, -dnshiftto13bit);
							}
							else if(whitepoint == 16)
							{
								rrrrrrrr = _mm_srli_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srli_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srli_epi16(bbbbbbbb, dnshiftto13bit);
							}
							else
							{
								rrrrrrrr = _mm_srai_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srai_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srai_epi16(bbbbbbbb, dnshiftto13bit);
							}

							if(saturate)
							{
								rrrrrrrr = _mm_adds_epi16(rrrrrrrr, overflowprotectRGB_epi16);
								rrrrrrrr = _mm_subs_epu16(rrrrrrrr, overflowprotectRGB_epi16);

								gggggggg = _mm_adds_epi16(gggggggg, overflowprotectRGB_epi16);
								gggggggg = _mm_subs_epu16(gggggggg, overflowprotectRGB_epi16);

								bbbbbbbb = _mm_adds_epi16(bbbbbbbb, overflowprotectRGB_epi16);
								bbbbbbbb = _mm_subs_epu16(bbbbbbbb, overflowprotectRGB_epi16);
							}

							yyyyyyyy = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(y_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(y_gmult));
							yyyyyyyy = _mm_adds_epi16(yyyyyyyy, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(y_bmult));
							yyyyyyyy = _mm_adds_epi16(yyyyyyyy, tttttttt);
							yyyyyyyy = _mm_adds_epi16(yyyyyyyy, ditheryy);
							yyyyyyyy = _mm_srai_epi16(yyyyyyyy, 4);
							yyyyyyyy = _mm_adds_epi16(yyyyyyyy, _mm_set1_epi16(yoffset));

							uuuuuuuu = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(u_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(u_gmult));
							uuuuuuuu = _mm_adds_epi16(uuuuuuuu, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(u_bmult));
							uuuuuuuu = _mm_adds_epi16(uuuuuuuu, tttttttt);
							tttttttt = _mm_slli_si128(uuuuuuuu, 2);      //DAN why are there two shifts (R3D2DPX doesn't need this.)
							uuuuuuuu = _mm_adds_epi16(uuuuuuuu, tttttttt);
							uuuuuuuu = _mm_adds_epi16(uuuuuuuu, ditheruu);
							uuuuuuuu = _mm_srai_epi16(uuuuuuuu, 5);
							uuuuuuuu = _mm_adds_epi16(uuuuuuuu, _mm_set1_epi16(128));

							vvvvvvvv = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(v_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(v_gmult));
							vvvvvvvv = _mm_adds_epi16(vvvvvvvv, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(v_bmult));
							vvvvvvvv = _mm_adds_epi16(vvvvvvvv, tttttttt);
							tttttttt = _mm_slli_si128(vvvvvvvv, 2);    //DAN why are there two shifts (R3D2DPX doesn't need this.)
							vvvvvvvv = _mm_adds_epi16(vvvvvvvv, tttttttt);
							vvvvvvvv = _mm_adds_epi16(vvvvvvvv, dithervv);
							vvvvvvvv = _mm_srai_epi16(vvvvvvvv, 5);
							vvvvvvvv = _mm_adds_epi16(vvvvvvvv, _mm_set1_epi16(128));

			
							{
								yyyyyyyy = _mm_adds_epi16(yyyyyyyy, overflowprotectYUV_epi16);
								yyyyyyyy = _mm_subs_epu16(yyyyyyyy, overflowprotectYUV_epi16);

								uuuuuuuu = _mm_adds_epi16(uuuuuuuu, overflowprotectYUV_epi16);
								uuuuuuuu = _mm_subs_epu16(uuuuuuuu, overflowprotectYUV_epi16);

								vvvvvvvv = _mm_adds_epi16(vvvvvvvv, overflowprotectYUV_epi16);
								vvvvvvvv = _mm_subs_epu16(vvvvvvvv, overflowprotectYUV_epi16);
							}


							if (format == COLOR_FORMAT_YUYV) {
								outA8[0] = _mm_extract_epi16(yyyyyyyy, 0);
								outA8[1] = _mm_extract_epi16(uuuuuuuu, 1);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 1);
								outA8[3] = _mm_extract_epi16(vvvvvvvv, 1);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 2);
								outA8[1] = _mm_extract_epi16(uuuuuuuu, 3);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 3);
								outA8[3] = _mm_extract_epi16(vvvvvvvv, 3);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 4);
								outA8[1] = _mm_extract_epi16(uuuuuuuu, 5);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 5);
								outA8[3] = _mm_extract_epi16(vvvvvvvv, 5);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 6);
								outA8[1] = _mm_extract_epi16(uuuuuuuu, 7);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 7);
								outA8[3] = _mm_extract_epi16(vvvvvvvv, 7);
								outA8+=4;
							} else if (format == COLOR_FORMAT_UYVY) {
								outA8[0] = _mm_extract_epi16(uuuuuuuu, 1);
								outA8[1] = _mm_extract_epi16(yyyyyyyy, 0);
								outA8[2] = _mm_extract_epi16(vvvvvvvv, 1);
								outA8[3] = _mm_extract_epi16(yyyyyyyy, 1);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(uuuuuuuu, 3);
								outA8[1] = _mm_extract_epi16(yyyyyyyy, 2);
								outA8[2] = _mm_extract_epi16(vvvvvvvv, 3);
								outA8[3] = _mm_extract_epi16(yyyyyyyy, 3);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(uuuuuuuu, 5);
								outA8[1] = _mm_extract_epi16(yyyyyyyy, 4);
								outA8[2] = _mm_extract_epi16(vvvvvvvv, 5);
								outA8[3] = _mm_extract_epi16(yyyyyyyy, 5);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(uuuuuuuu, 7);
								outA8[1] = _mm_extract_epi16(yyyyyyyy, 6);
								outA8[2] = _mm_extract_epi16(vvvvvvvv, 7);
								outA8[3] = _mm_extract_epi16(yyyyyyyy, 7);
								outA8+=4;
							} else if (format == COLOR_FORMAT_YVYU) {
								outA8[0] = _mm_extract_epi16(yyyyyyyy, 0);
								outA8[1] = _mm_extract_epi16(vvvvvvvv, 1);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 1);
								outA8[3] = _mm_extract_epi16(uuuuuuuu, 1);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 2);
								outA8[1] = _mm_extract_epi16(vvvvvvvv, 3);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 3);
								outA8[3] = _mm_extract_epi16(uuuuuuuu, 3);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 4);
								outA8[1] = _mm_extract_epi16(vvvvvvvv, 5);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 5);
								outA8[3] = _mm_extract_epi16(uuuuuuuu, 5);
								outA8+=4;

								outA8[0] = _mm_extract_epi16(yyyyyyyy, 6);
								outA8[1] = _mm_extract_epi16(vvvvvvvv, 7);
								outA8[2] = _mm_extract_epi16(yyyyyyyy, 7);
								outA8[3] = _mm_extract_epi16(uuuuuuuu, 7);
								outA8+=4;
							}
						}

						if(flags & ACTIVEMETADATA_PLANAR)
						{
							sptr += width*2;
						}
						output += pitch;
					}
				}
			}
			break;

		case COLOR_FORMAT_R408:
		case COLOR_FORMAT_V408:
			{
				//int lines,y, y2, u, v, r, g, b, r2, g2, b2;

				if(colorformatdone)
				{
					__m128i yyyyyyyy1;
					__m128i uuuuuuuu1;
					__m128i vvvvvvvv1;
					__m128i yyyyyyyy2;
					__m128i uuuuuuuu2;
					__m128i vvvvvvvv2;
					__m128i a_epi8 =  _mm_set1_epi8(0xff);
					__m128i offsetR408_epi8 =  _mm_set1_epi8(16);
					__m128i y_epi8;
					__m128i u_epi8;
					__m128i v_epi8;
					//__m128i tttttttt;
					__m128i ditheryy =  _mm_set1_epi16(0);
					__m128i ditheruu =  _mm_set1_epi16(0);
					__m128i dithervv =  _mm_set1_epi16(0);


					for(lines=linenum; lines<linenum+height; lines++)
					{
						__m128i *out_epi8 = (__m128i *)output;
						outA8 = output;

						if(lines & 1)
						{
							ditheryy = _mm_set_epi16( 2, 30,  6, 26, 10, 22, 14, 18); // 5 bits of dither
							ditheruu = _mm_set_epi16( 2, 30,  6, 26, 10, 22, 14, 18);
							dithervv = _mm_set_epi16(18, 14, 22, 10, 26,  6, 30,  2);
						}
						else
						{
							ditheryy = _mm_set_epi16(18, 14, 22, 10, 26,  6, 30,  2);
							ditheruu = _mm_set_epi16(18, 14, 22, 10, 26,  6, 30,  2);
							dithervv = _mm_set_epi16( 2, 30,  6, 26, 10, 22, 14, 18);
						}

						for(x=0; x<width; x+=16)
						{
							if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
							{
								yyyyyyyy1 = _mm_loadu_si128((__m128i *)&sptr[0]);
								uuuuuuuu1 = _mm_loadu_si128((__m128i *)&sptr[8]);
								vvvvvvvv1 = _mm_loadu_si128((__m128i *)&sptr[16]);
								yyyyyyyy2 = _mm_loadu_si128((__m128i *)&sptr[24]);
								uuuuuuuu2 = _mm_loadu_si128((__m128i *)&sptr[32]);
								vvvvvvvv2 = _mm_loadu_si128((__m128i *)&sptr[40]);
								sptr+=48;
							}
							else if(flags & ACTIVEMETADATA_PLANAR)
							{
								yyyyyyyy1 = _mm_loadu_si128((__m128i *)&sptr[0]);
								uuuuuuuu1 = _mm_loadu_si128((__m128i *)&sptr[width]);
								vvvvvvvv1 = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								sptr+=8;
								yyyyyyyy2 = _mm_loadu_si128((__m128i *)&sptr[0]);
								uuuuuuuu2 = _mm_loadu_si128((__m128i *)&sptr[width]);
								vvvvvvvv2 = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								sptr+=8;
							}
							else
							{
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[0],  0);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[1],  0);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[2],  0);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[3],  1);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[4],  1);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[5],  1);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[6],  2);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[7],  2);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[8],  2);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[9],  3);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[10], 3);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[11], 3);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[12], 4);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[13], 4);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[14], 4);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[15], 5);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[16], 5);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[17], 5);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[18], 6);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[19], 6);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[20], 6);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[21], 7);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[22], 7);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[23], 7);
								sptr+=24;


								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[0], 0);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[1], 0);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[2], 0);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[3], 1);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[4], 1);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[5], 1);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[6], 2);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[7], 2);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[8], 2);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[9], 3);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[10],3);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[11],3);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[12],4);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[13],4);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[14],4);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[15],5);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[16],5);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[17],5);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[18],6);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[19],6);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[20],6);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[21],7);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[22],7);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[23],7);
								sptr+=24;
							}

							yyyyyyyy1 = _mm_srli_epi16(yyyyyyyy1, dnshiftto13bit);
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, ditheryy);
							yyyyyyyy1 = _mm_srai_epi16(yyyyyyyy1, 5);
							uuuuuuuu1 = _mm_srli_epi16(uuuuuuuu1, dnshiftto13bit);
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, ditheruu);
							uuuuuuuu1 = _mm_srai_epi16(uuuuuuuu1, 5);
							vvvvvvvv1 = _mm_srli_epi16(vvvvvvvv1, dnshiftto13bit);
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, dithervv);
							vvvvvvvv1 = _mm_srai_epi16(vvvvvvvv1, 5);

							yyyyyyyy2 = _mm_srli_epi16(yyyyyyyy2, dnshiftto13bit);
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, ditheryy);
							yyyyyyyy2 = _mm_srai_epi16(yyyyyyyy2, 5);
							uuuuuuuu2 = _mm_srli_epi16(uuuuuuuu2, dnshiftto13bit);
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, ditheruu);
							uuuuuuuu2 = _mm_srai_epi16(uuuuuuuu2, 5);
							vvvvvvvv2 = _mm_srli_epi16(vvvvvvvv2, dnshiftto13bit);
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, dithervv);
							vvvvvvvv2 = _mm_srai_epi16(vvvvvvvv2, 5);

							y_epi8 = _mm_packus_epi16(yyyyyyyy1, yyyyyyyy2); //pack to 8-bit
							u_epi8 = _mm_packus_epi16(uuuuuuuu1, uuuuuuuu2); //pack to 8-bit
							v_epi8 = _mm_packus_epi16(vvvvvvvv1, vvvvvvvv2); //pack to 8-bit

							if(format == COLOR_FORMAT_V408) // UYVA
							{
								__m128i UY,VA,UYVA;

								UY = _mm_unpacklo_epi8(u_epi8, y_epi8);
								VA = _mm_unpacklo_epi8(v_epi8, a_epi8);
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UYVA = _mm_unpackhi_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UY = _mm_unpackhi_epi8(u_epi8, y_epi8);
								VA = _mm_unpackhi_epi8(v_epi8, a_epi8);
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UYVA = _mm_unpackhi_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);
							}
							else //r408 AYUV
							{
								__m128i AY,UV,AYUV;

								y_epi8 = _mm_subs_epu8(y_epi8, offsetR408_epi8);

								AY = _mm_unpacklo_epi8(a_epi8, y_epi8);
								UV = _mm_unpacklo_epi8(u_epi8, v_epi8);
								AYUV = _mm_unpacklo_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AYUV = _mm_unpackhi_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AY = _mm_unpackhi_epi8(a_epi8, y_epi8);
								UV = _mm_unpackhi_epi8(u_epi8, v_epi8);
								AYUV = _mm_unpacklo_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AYUV = _mm_unpackhi_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);
							}
						}
						if(flags & ACTIVEMETADATA_PLANAR)
						{
							sptr += width*2;
						}
						output += pitch;
					}
				}
				else
				{
					//int lines,y, y2, u, v, r, g, b, r2, g2, b2;
					__m128i rrrrrrrr = _mm_set1_epi16(0);
					__m128i gggggggg = _mm_set1_epi16(0);
					__m128i bbbbbbbb = _mm_set1_epi16(0);
					__m128i yyyyyyyy1;
					__m128i uuuuuuuu1;
					__m128i vvvvvvvv1;
					__m128i yyyyyyyy2;
					__m128i uuuuuuuu2;
					__m128i vvvvvvvv2;
					__m128i a_epi8 =  _mm_set1_epi8(0xff);
					__m128i offsetR408_epi8 =  _mm_set1_epi8(16);
					__m128i y_epi8;
					__m128i u_epi8;
					__m128i v_epi8;
					__m128i tttttttt;
					__m128i ditheryy =  _mm_set1_epi16(0);
					__m128i ditheruu =  _mm_set1_epi16(0);
					__m128i dithervv =  _mm_set1_epi16(0);

					__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-0x1fff);


					for(lines=linenum; lines<linenum+height; lines++)
					{
						__m128i *out_epi8 = (__m128i *)output;\
						int width16 = (width >> 4) << 4;
						outA8 = output;

						if(cg2vs)
						{
							ConvertCGRGBtoVSRGB((PIXEL *)sptr, width, whitepoint, flags);
						}

						if(lines & 1)
						{
							ditheryy = _mm_set_epi16( 1, 15,  3, 13,  5, 11,  7,  9); // 5 bits of dither
							ditheruu = _mm_set_epi16( 1, 15,  3, 13,  5, 11,  7,  9);
							dithervv = _mm_set_epi16( 9,  7, 11,  5, 13,  3, 15,  1);
						}
						else
						{
							ditheryy = _mm_set_epi16( 9,  7, 11,  5, 13,  3, 15,  1);
							ditheruu = _mm_set_epi16( 9,  7, 11,  5, 13,  3, 15,  1);
							dithervv = _mm_set_epi16( 1, 15,  3, 13,  5, 11,  7,  9);
						}

						for(x=0; x<width16; x+=16)
						{
							if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[8]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[16]);
								sptr+=24;
							}
							else if(flags & ACTIVEMETADATA_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[width]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								sptr+=8;
							}
							else
							{
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[0],  0);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[1],  0);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[2],  0);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[3],  1);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[4],  1);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[5],  1);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[6],  2);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[7],  2);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[8],  2);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[9],  3);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[10], 3);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[11], 3);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[12], 4);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[13], 4);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[14], 4);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[15], 5);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[16], 5);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[17], 5);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[18], 6);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[19], 6);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[20], 6);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[21], 7);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[22], 7);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[23], 7);
								sptr+=24;
							}

							if(dnshiftto13bit < 0)
							{
								rrrrrrrr = _mm_slli_epi16(rrrrrrrr, -dnshiftto13bit);		//13-bit
								gggggggg = _mm_slli_epi16(gggggggg, -dnshiftto13bit);
								bbbbbbbb = _mm_slli_epi16(bbbbbbbb, -dnshiftto13bit);
							}
							else if(whitepoint == 16)
							{
								rrrrrrrr = _mm_srli_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srli_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srli_epi16(bbbbbbbb, dnshiftto13bit);
							}
							else
							{
								rrrrrrrr = _mm_srai_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srai_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srai_epi16(bbbbbbbb, dnshiftto13bit);
							}

							if(saturate)
							{
								rrrrrrrr = _mm_adds_epi16(rrrrrrrr, overflowprotectRGB_epi16);
								rrrrrrrr = _mm_subs_epu16(rrrrrrrr, overflowprotectRGB_epi16);

								gggggggg = _mm_adds_epi16(gggggggg, overflowprotectRGB_epi16);
								gggggggg = _mm_subs_epu16(gggggggg, overflowprotectRGB_epi16);

								bbbbbbbb = _mm_adds_epi16(bbbbbbbb, overflowprotectRGB_epi16);
								bbbbbbbb = _mm_subs_epu16(bbbbbbbb, overflowprotectRGB_epi16);
							}

							yyyyyyyy1 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(y_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(y_gmult));
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(y_bmult));
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, tttttttt);
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, ditheryy);
							yyyyyyyy1 = _mm_srai_epi16(yyyyyyyy1, 4);
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, _mm_set1_epi16(yoffset));

							uuuuuuuu1 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(u_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(u_gmult));
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(u_bmult));
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, tttttttt);
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, ditheruu);
							uuuuuuuu1 = _mm_srai_epi16(uuuuuuuu1, 4);
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, _mm_set1_epi16(128));

							vvvvvvvv1 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(v_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(v_gmult));
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(v_bmult));
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, tttttttt);
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, dithervv);
							vvvvvvvv1 = _mm_srai_epi16(vvvvvvvv1, 4);
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, _mm_set1_epi16(128));


							if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[8]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[16]);
								sptr+=24;
							}
							else if(flags & ACTIVEMETADATA_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[width]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								sptr+=8;
							}
							else
							{
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[0],  0);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[1],  0);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[2],  0);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[3],  1);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[4],  1);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[5],  1);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[6],  2);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[7],  2);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[8],  2);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[9],  3);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[10], 3);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[11], 3);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[12], 4);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[13], 4);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[14], 4);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[15], 5);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[16], 5);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[17], 5);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[18], 6);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[19], 6);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[20], 6);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[21], 7);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[22], 7);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[23], 7);
								sptr+=24;
							}

							if(dnshiftto13bit < 0)
							{
								rrrrrrrr = _mm_slli_epi16(rrrrrrrr, -dnshiftto13bit);		//13-bit
								gggggggg = _mm_slli_epi16(gggggggg, -dnshiftto13bit);
								bbbbbbbb = _mm_slli_epi16(bbbbbbbb, -dnshiftto13bit);
							}
							else if(whitepoint == 16)
							{
								rrrrrrrr = _mm_srli_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srli_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srli_epi16(bbbbbbbb, dnshiftto13bit);
							}
							else
							{
								rrrrrrrr = _mm_srai_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srai_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srai_epi16(bbbbbbbb, dnshiftto13bit);
							}

							if(saturate)
							{
								rrrrrrrr = _mm_adds_epi16(rrrrrrrr, overflowprotectRGB_epi16);
								rrrrrrrr = _mm_subs_epu16(rrrrrrrr, overflowprotectRGB_epi16);

								gggggggg = _mm_adds_epi16(gggggggg, overflowprotectRGB_epi16);
								gggggggg = _mm_subs_epu16(gggggggg, overflowprotectRGB_epi16);

								bbbbbbbb = _mm_adds_epi16(bbbbbbbb, overflowprotectRGB_epi16);
								bbbbbbbb = _mm_subs_epu16(bbbbbbbb, overflowprotectRGB_epi16);
							}

							yyyyyyyy2 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(y_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(y_gmult));
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(y_bmult));
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, tttttttt);
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, ditheryy);
							yyyyyyyy2 = _mm_srai_epi16(yyyyyyyy2, 4);
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, _mm_set1_epi16(yoffset));

							uuuuuuuu2 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(u_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(u_gmult));
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(u_bmult));
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, tttttttt);
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, ditheruu);
							uuuuuuuu2 = _mm_srai_epi16(uuuuuuuu2, 4);
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, _mm_set1_epi16(128));

							vvvvvvvv2 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(v_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(v_gmult));
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(v_bmult));
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, tttttttt);
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, dithervv);
							vvvvvvvv2 = _mm_srai_epi16(vvvvvvvv2, 4);
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, _mm_set1_epi16(128));



							y_epi8 = _mm_packus_epi16(yyyyyyyy1, yyyyyyyy2); //pack to 8-bit
							u_epi8 = _mm_packus_epi16(uuuuuuuu1, uuuuuuuu2); //pack to 8-bit
							v_epi8 = _mm_packus_epi16(vvvvvvvv1, vvvvvvvv2); //pack to 8-bit

							if(format == COLOR_FORMAT_V408) // UYVA
							{
								__m128i UY,VA,UYVA;

								UY = _mm_unpacklo_epi8(u_epi8, y_epi8);
								VA = _mm_unpacklo_epi8(v_epi8, a_epi8);
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UYVA = _mm_unpackhi_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UY = _mm_unpackhi_epi8(u_epi8, y_epi8);
								VA = _mm_unpackhi_epi8(v_epi8, a_epi8);
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UYVA = _mm_unpackhi_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);
							}
							else //r408 AYUV
							{
								__m128i AY,UV,AYUV;

								y_epi8 = _mm_subs_epu8(y_epi8, offsetR408_epi8);

								AY = _mm_unpacklo_epi8(a_epi8, y_epi8);
								UV = _mm_unpacklo_epi8(u_epi8, v_epi8);
								AYUV = _mm_unpacklo_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AYUV = _mm_unpackhi_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AY = _mm_unpackhi_epi8(a_epi8, y_epi8);
								UV = _mm_unpackhi_epi8(u_epi8, v_epi8);
								AYUV = _mm_unpacklo_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AYUV = _mm_unpackhi_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);
							}
						}

						for(; x<width; x+=4)
						{
							//TODO not fill with black.
							if(format == COLOR_FORMAT_V408) // UYVA
							{
								__m128i UY,VA,UYVA;


								UY = _mm_unpacklo_epi8(_mm_set1_epi8(128), _mm_set1_epi8(16));
								VA = _mm_unpacklo_epi8(_mm_set1_epi8(128), _mm_set1_epi8(255));
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

							}
							else //r408 AYUV
							{
								__m128i UY,VA,UYVA;

								UY = _mm_unpacklo_epi8(_mm_set1_epi8(128), _mm_set1_epi8(0));
								VA = _mm_unpacklo_epi8(_mm_set1_epi8(128), _mm_set1_epi8(255));
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);
							}
						}

						if(flags & ACTIVEMETADATA_PLANAR)
						{
							sptr += width*2;
						}
						output += pitch;
					}
				}
			}
			break;

		// Currently only supporting ROW16U YUV 4:2:2 sources

		case COLOR_FORMAT_CbYCrY_10bit_2_8:
			if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
				assert(0); // only RGB output should use ACTIVEMETADATA_SRC_8PIXEL_PLANAR
		
			if(upshiftto16bit)
					UpShift16(src, width*3, upshiftto16bit, 1);

			if(!(flags & ACTIVEMETADATA_COLORFORMATDONE))
			{
	
				if(flags & ACTIVEMETADATA_PLANAR)
					PlanarRGB16toPlanarYUV16(src, src, width, colorspace);
				else
					ChunkyRGB16toChunkyYUV16(src, src, width, colorspace); 
			}

			ConvertYUV16ToCbYCrY_10bit_2_8(decoder, width, height, linenum, src,
											output, pitch, format, whitepoint, flags);
			break;

		case COLOR_FORMAT_CbYCrY_16bit_2_14:
			if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
				assert(0); // only RGB output should use ACTIVEMETADATA_SRC_8PIXEL_PLANAR
		
			if(upshiftto16bit)
					UpShift16(src, width*3, upshiftto16bit, 1);

			if(!(flags & ACTIVEMETADATA_COLORFORMATDONE))
			{
	
				if(flags & ACTIVEMETADATA_PLANAR)
					PlanarRGB16toPlanarYUV16(src, src, width, colorspace);
				else
					ChunkyRGB16toChunkyYUV16(src, src, width, colorspace); 
			}

			ConvertYUV16ToCbYCrY_16bit_2_14(decoder, width, height, linenum, src,
											 output, pitch, format, whitepoint, flags);
			break;

		case COLOR_FORMAT_CbYCrY_16bit_10_6:
			if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
				assert(0); // only RGB output should use ACTIVEMETADATA_SRC_8PIXEL_PLANAR
		
			if(upshiftto16bit)
					UpShift16(src, width*3, upshiftto16bit, 1);

			if(!(flags & ACTIVEMETADATA_COLORFORMATDONE))
			{
	
				if(flags & ACTIVEMETADATA_PLANAR)
					PlanarRGB16toPlanarYUV16(src, src, width, colorspace);
				else
					ChunkyRGB16toChunkyYUV16(src, src, width, colorspace); 
			}

			ConvertYUV16ToCbYCrY_16bit_10_6(decoder, width, height, linenum, src,
											 output, pitch, format, whitepoint, flags);
			break;

		case COLOR_FORMAT_CbYCrY_8bit:
			if (flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR) {
				// only RGB output should use ACTIVEMETADATA_SRC_8PIXEL_PLANAR
				assert(0);
			}
			
			// Need to convert more than one row?
			for (row = 0; row < height; row++)
			{
				unsigned short *src2 = &src[row * width * 3];

				if (upshiftto16bit) {
					UpShift16(src2, width*3, upshiftto16bit, 1);
				}

				if (!(flags & ACTIVEMETADATA_COLORFORMATDONE))
				{
					// Perform inplace conversion to YUV

					if(flags & ACTIVEMETADATA_PLANAR)
					{
						// Input is unpacked pixels
						PlanarRGB16toPlanarYUV16(src2, src2, width, colorspace);
					}
					else
					{
						// Input is packed pixels
						ChunkyRGB16toChunkyYUV16(src2, src2, width, colorspace);
					}
				}
			}

			ConvertYUV16ToCbYCrY_8bit(decoder, width, height, linenum, src,
									  output, pitch, format, whitepoint, flags,
									  rgb2yuv_i, yoffset);
			break;

		case COLOR_FORMAT_CbYCrY_16bit:	
			if (flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR) {
				// only RGB output should use ACTIVEMETADATA_SRC_8PIXEL_PLANAR
				assert(0);
			}
			
			// Need to convert more than one row?
			for (row = 0; row < height; row++)
			{
				unsigned short *src2 = &src[row * width * 3];

				if (upshiftto16bit) {
					UpShift16(src2, width*3, upshiftto16bit, 1);
				}

				if (!(flags & ACTIVEMETADATA_COLORFORMATDONE))
				{
					if (flags & ACTIVEMETADATA_PLANAR)
					{
						// Input is unpacked pixels
						PlanarRGB16toPlanarYUV16(src2, src2, width, colorspace);
					}
					else
					{
						// Input is packed pixels
						ChunkyRGB16toChunkyYUV16(src2, src2, width, colorspace);
					}
				}
			}

			ConvertYUV16ToCbYCrY_16bit(decoder, width, height, linenum, src,
										output, pitch, format, whitepoint, flags);
			break;

		case COLOR_FORMAT_NV12:
			if (flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR) {
				// only RGB output should use ACTIVEMETADATA_SRC_8PIXEL_PLANAR
				assert(0);
			}
			
			// Need to convert more than one row?
			for (row = 0; row < height; row++)
			{
				unsigned short *src2 = &src[row * width * 3];

				if (upshiftto16bit) {
					UpShift16(src2, width*3, upshiftto16bit, 1);
				}

				if (!(flags & ACTIVEMETADATA_COLORFORMATDONE))
				{
					// Perform inplace conversion to YUV

					if(flags & ACTIVEMETADATA_PLANAR)
					{
						// Input is unpacked pixels
						PlanarRGB16toPlanarYUV16(src2, src2, width, colorspace);
					}
					else
					{
						// Input is packed pixels
						ChunkyRGB16toChunkyYUV16(src2, src2, width, colorspace);
					}
				}
			}

			ConvertYUV16ToNV12(decoder, width, height, linenum, src,
							   output, pitch, format, whitepoint, flags);
			break;

		case COLOR_FORMAT_YV12:
			if (flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR) {
				// only RGB output should use ACTIVEMETADATA_SRC_8PIXEL_PLANAR
				assert(0);
			}
			
			// Need to convert more than one row?
			for (row = 0; row < height; row++)
			{
				unsigned short *src2 = &src[row * width * 3];

				if (upshiftto16bit) {
					UpShift16(src2, width*3, upshiftto16bit, 1);
				}

				if (!(flags & ACTIVEMETADATA_COLORFORMATDONE))
				{
					// Perform inplace conversion to YUV

					if(flags & ACTIVEMETADATA_PLANAR)
					{
						// Input is unpacked pixels
						PlanarRGB16toPlanarYUV16(src2, src2, width, colorspace);
					}
					else
					{
						// Input is packed pixels
						ChunkyRGB16toChunkyYUV16(src2, src2, width, colorspace);
					}
				}
			}

			ConvertYUV16ToYV12(decoder, width, height, linenum, src,
							   output, pitch, format, whitepoint, flags);
			break;

		default:
			assert(0);
			break;
	}
}


/* ---- FastBlendWP13_sse2 ---- */
void FastBlendWP13_sse2(short *Aptr, short *Bptr, short *output, int bytes)
{
	int i=0;

	for(i=0; i<bytes; i+=16)
	{
		__m128i A_epi16 = _mm_load_si128((__m128i *)Aptr);
		__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
		__m128i mix_epi16;

		Aptr+=8;
		Bptr+=8;

		A_epi16 = _mm_srai_epi16(A_epi16,1);
		B_epi16 = _mm_srai_epi16(B_epi16,1);

		mix_epi16 = _mm_adds_epi16(A_epi16, B_epi16);

		_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
	}

	for(;i<bytes;i+=2)
	{
		*output++ = (*Aptr++ + *Bptr++)>>1; //R
	}
}


/* ---- FastBlurV_sse2 ---- */
void FastBlurV_sse2(unsigned short *Aptr, unsigned short *Bptr, unsigned short *Cptr,
			   unsigned short *output, int pixels)
{
	int i=0;

	for(i=0; i<pixels*3; i+=8)
	{
		__m128i A_epi16 = _mm_load_si128((__m128i *)Aptr);
		__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
		__m128i C_epi16 = _mm_load_si128((__m128i *)Cptr);
		__m128i mix_epi16;

		Aptr+=8;
		Bptr+=8;
		Cptr+=8;

		A_epi16 = _mm_srli_epi16(A_epi16,2);
		B_epi16 = _mm_srli_epi16(B_epi16,2);
		C_epi16 = _mm_srli_epi16(C_epi16,2);

		mix_epi16 = _mm_adds_epu16(B_epi16, B_epi16);
		mix_epi16 = _mm_adds_epu16(mix_epi16, A_epi16);
		mix_epi16 = _mm_adds_epu16(mix_epi16, C_epi16);

		_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
	}

	for(;i<pixels;i++)
	{
		*output++ = (*Aptr++ + (*Bptr++)*2 + *Cptr++)>>2; //R
		*output++ = (*Aptr++ + (*Bptr++)*2 + *Cptr++)>>2; //G
		*output++ = (*Aptr++ + (*Bptr++)*2 + *Cptr++)>>2; //B
//		*output++ = ((*Bptr++)); //R
//		*output++ = ((*Bptr++)); //G
//		*output++ = ((*Bptr++)); //B
	}
}


/* ---- FastSharpeningBlurV_sse2 ---- */
void FastSharpeningBlurV_sse2(unsigned short *Aptr,
						 unsigned short *Bptr,
						 unsigned short *Cptr,
						 unsigned short *Dptr,
						 unsigned short *Eptr,
						 unsigned short *output, int pixels, int sharpness)
{
	int i=0,shift=2,B,C,preshift=0,shiftsse2,prescale=3;
	__m128i Bset;
	__m128i Cset;


	switch(sharpness)
	{
	default:
	case 3: //highest sharpen
		shift = 2; 	B = 1; 	C = 4;
		break;
	case 2: //nice sharpen
		shift = 3;	B = 2;	C = 6; prescale = 4;
		break;
	case 1: //small sharpen -1, 4, 10, 4, -1 = -0.5, 2, 5, 2, -0.5
		shift = 4;	B = 4;	C = 10; preshift = 1; prescale = 4;
		break;
	case 5: //highest sharpen
		shift = 1; 	B = 0;  C = 4;
		break;
	case 4: //highest sharpen
		shift = 1; 	B = 1;  C = 2;
		break;
	}

	shiftsse2 = shift - prescale;
	Bset = _mm_set1_epi16(B);
	Cset = _mm_set1_epi16(C);
	if(preshift)
	{
		Bset = _mm_srai_epi16(Bset, preshift);
		Cset = _mm_srai_epi16(Cset, preshift);
		shiftsse2 -= preshift;
	}

/*	for(i=0;i<pixels;i++)
	{
		*output++ = SATURATE((-(*Aptr++) + (*Bptr++)*B + (*Cptr++)*C + (*Dptr++)*B -(*Eptr++))>>shift); //R
		*output++ = SATURATE((-(*Aptr++) + (*Bptr++)*B + (*Cptr++)*C + (*Dptr++)*B -(*Eptr++))>>shift); //G
		*output++ = SATURATE((-(*Aptr++) + (*Bptr++)*B + (*Cptr++)*C + (*Dptr++)*B -(*Eptr++))>>shift); //B
	}
*/
	for(i=0; i<pixels*3; i+=8)
	{
		__m128i mix_epi16;
		__m128i tmp_epi16;
		__m128i A_epi16 = _mm_load_si128((__m128i *)Aptr);
		__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
		__m128i C_epi16 = _mm_load_si128((__m128i *)Cptr);
		__m128i D_epi16 = _mm_load_si128((__m128i *)Dptr);
		__m128i E_epi16 = _mm_load_si128((__m128i *)Eptr);

		Aptr+=8;
		Bptr+=8;
		Cptr+=8;
		Dptr+=8;
		Eptr+=8;

		A_epi16 = _mm_srli_epi16(A_epi16,prescale);
		B_epi16 = _mm_srli_epi16(B_epi16,prescale);
		C_epi16 = _mm_srli_epi16(C_epi16,prescale);
		D_epi16 = _mm_srli_epi16(D_epi16,prescale);
		E_epi16 = _mm_srli_epi16(E_epi16,prescale);



		if(preshift)
		{
			A_epi16 = _mm_srai_epi16(A_epi16, preshift);
			E_epi16 = _mm_srai_epi16(E_epi16, preshift);
		}

		mix_epi16 = _mm_mullo_epi16(C_epi16, Cset);
		mix_epi16 = _mm_subs_epu16(mix_epi16, A_epi16);
		mix_epi16 = _mm_subs_epu16(mix_epi16, E_epi16);
		tmp_epi16 = _mm_mullo_epi16(B_epi16, Bset);
		mix_epi16 = _mm_adds_epu16(mix_epi16, tmp_epi16);
		tmp_epi16 = _mm_mullo_epi16(D_epi16, Bset);
		mix_epi16 = _mm_adds_epu16(mix_epi16, tmp_epi16);

		mix_epi16 = _mm_adds_epu16(mix_epi16, _mm_set1_epi16(0x8000));
		mix_epi16 = _mm_subs_epu16(mix_epi16, _mm_set1_epi16(0x8000));
		mix_epi16 = _mm_slli_epi16(mix_epi16, -shiftsse2);


		_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
	}
}


/* ---- NoDemosaicRAW_sse2 ---- */
void NoDemosaicRAW_sse2(DECODER *decoder, FRAME_INFO *info, int thread_index, uint8_t *output, int pitch, uint8_t *scratch, int scratchsize)
{
	//int bayer_format = decoder->cfhddata.bayer_format;
	THREAD_ERROR error;
	uint8_t *scratchptr = scratch;
	//int scratchremain = scratchsize;


	for (;;)
	{
		int work_index;
		//int work_index1;
		//int work_index2;
		//int work_index3;
		//int work_index4;
		//int row;

		// Wait for one row from each channel to process
		error = PoolThreadWaitForWork(&decoder->worker_thread.pool, &work_index, thread_index);

		// Is there another row to process?
		if (error == THREAD_ERROR_OKAY)
		{
			//int bayer_format = decoder->cfhddata.bayer_format;
			//unsigned char *outA8, *outB8;
			//unsigned short *lineStartA16, *lineStartB16;
			//unsigned short *lineA16, *lineB16;
			uint8_t *line = (uint8_t *)output;
			PIXEL *bayer_line = (PIXEL *)decoder->RawBayer16;
			PIXEL *bayerptr;
			int bayer_pitch = info->width*4;
			int x,y;
			//int job = 0;
			//int rgbpitch16 = (info->width)*3;
			unsigned short *sptr;
			unsigned short *scanline;
			unsigned short *scanline2;
			scanline = (unsigned short *)scratchptr;
			scanline2 = scanline;
			scanline2 += scratchsize/(sizeof(short)*2);

			// job level 0
			y = work_index;
			bayer_line = (PIXEL *)decoder->RawBayer16;
			bayer_line += bayer_pitch * y;

			line += y * pitch;

			{
				PIXEL16U *G,*RG,*BG,*GD;
				int r,g,b,rg,bg;
				//int y1,y2,u,v;
				//int r1,g1,b1;
				//int i;

				__m128i gggggggg,ggggggg2,rgrgrgrg,bgbgbgbg;
				__m128i rrrrrrrr,bbbbbbbb;
				__m128i mid8192 = _mm_set1_epi16(8192);
				//__m128i mid16384 = _mm_set1_epi16(16384);
				//__m128i mid32768 = _mm_set1_epi16(32768);

				__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-0x3fff);
				int sse2width = info->width & 0xfff8;

				bayerptr = bayer_line;
				G = (PIXEL16U *)bayerptr;
				RG = G + bayer_pitch/4;
				BG = RG + bayer_pitch/4;
				GD = BG + bayer_pitch/4;

				sptr = scanline;



				x = 0;
				for(; x<sse2width; x+=8) //TODO SSE version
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


					sptr[0]  = _mm_extract_epi16(rrrrrrrr, 0);
					sptr[1]  = _mm_extract_epi16(gggggggg, 0);
					sptr[2]  = _mm_extract_epi16(bbbbbbbb, 0);
					sptr[3]  = _mm_extract_epi16(rrrrrrrr, 1);
					sptr[4]  = _mm_extract_epi16(gggggggg, 1);
					sptr[5]  = _mm_extract_epi16(bbbbbbbb, 1);
					sptr[6]  = _mm_extract_epi16(rrrrrrrr, 2);
					sptr[7]  = _mm_extract_epi16(gggggggg, 2);
					sptr[8]  = _mm_extract_epi16(bbbbbbbb, 2);
					sptr[9]  = _mm_extract_epi16(rrrrrrrr, 3);
					sptr[10] = _mm_extract_epi16(gggggggg, 3);
					sptr[11] = _mm_extract_epi16(bbbbbbbb, 3);
					sptr[12] = _mm_extract_epi16(rrrrrrrr, 4);
					sptr[13] = _mm_extract_epi16(gggggggg, 4);
					sptr[14] = _mm_extract_epi16(bbbbbbbb, 4);
					sptr[15] = _mm_extract_epi16(rrrrrrrr, 5);
					sptr[16] = _mm_extract_epi16(gggggggg, 5);
					sptr[17] = _mm_extract_epi16(bbbbbbbb, 5);
					sptr[18] = _mm_extract_epi16(rrrrrrrr, 6);
					sptr[19] = _mm_extract_epi16(gggggggg, 6);
					sptr[20] = _mm_extract_epi16(bbbbbbbb, 6);
					sptr[21] = _mm_extract_epi16(rrrrrrrr, 7);
					sptr[22] = _mm_extract_epi16(gggggggg, 7);
					sptr[23] = _mm_extract_epi16(bbbbbbbb, 7);
					sptr+=24;
				}

				for(; x<info->width; x++) //TODO SSE version
				{
					g = (*G++);
					rg = (*RG++);
					bg = (*BG++);

					r = ((rg - 32768)<<1) + g;
					b = ((bg - 32768)<<1) + g;

					if(r < 0) r = 0;  if(r > 0xffff) r = 0xffff;
					if(g < 0) g = 0;  if(g > 0xffff) g = 0xffff;
					if(b < 0) b = 0;  if(b > 0xffff) b = 0xffff;

					sptr[0] = r;
					sptr[1] = g;
					sptr[2] = b;
					sptr+=3;
				}

				if(decoder->frame.generate_look)
				{
					DrawBlankLUT(sptr,info->width,y,1);
				}

				{
					int flags = 0;
					int whitebitdepth = 16;

					sptr = scanline;
					if(decoder->apply_color_active_metadata)
						sptr = ApplyActiveMetaData(decoder, info->width, 1, y,
							(uint32_t *)scanline, (uint32_t *)scanline2,
							info->format, &whitebitdepth, &flags);

					ConvertLinesToOutput(decoder, info->width, 1, y, sptr, line, pitch,
							info->format, whitebitdepth, flags);
				}
			}
		}
		else
		{
			// No more work to do
			return;
		}
	}
}


/* ---- Row16uHalf2OutputFormat_sse2 ---- */
void Row16uHalf2OutputFormat_sse2(DECODER *decoder, FRAME_INFO *info, int thread_index, uint8_t *output, int pitch, int frame, uint8_t *scratch, int scratchsize, int threading)
{
	THREAD_ERROR error = THREAD_ERROR_OKAY;
	int channel;

	unsigned short *scanline,*sptr;
	unsigned short *scanline2;
    char *buffer = (char *)scratch;
	//size_t buffer_size = scratchsize;

	uint8_t *line = output;
	int x,y=0;
	int color_space = decoder->frame.colorspace;

	TRANSFORM **transform_array = decoder->transform;
	IMAGE *wavelet_array[TRANSFORM_MAX_CHANNELS];
	CODEC_STATE *codec = &decoder->codec;
	int num_channels = codec->num_channels;

	for (channel = 0; channel < num_channels; channel++)
	{
		wavelet_array[channel] = transform_array[channel]->wavelet[frame];
	}

	scanline = (unsigned short *)buffer;
	scanline2 = scanline;
	scanline2+= info->width*4;


	for (;;)
	{
		if(threading)
		{
			int work_index;
			// Wait for one row from each channel to process
			error = PoolThreadWaitForWork(&decoder->worker_thread.pool, &work_index, thread_index);
			if (error != THREAD_ERROR_OKAY)
				return; // No more work to do

			y = work_index;
		}

		if(y<info->height)
		{
			uint8_t *newline = line;
			int flags = 0;

			newline += pitch*y;

			//memcpy(scanline, newline, info->width*4);

			switch (decoder->codec.encoded_format)
			{
				
			case ENCODED_FORMAT_RGBA_4444:		// Four plane with alpha
				if(ALPHAOUTPUT(info->format))
				{
					// already 444 RGB
					{
						flags = (ACTIVEMETADATA_PRESATURATED|ACTIVEMETADATA_PLANAR);
						{
							int whitebitdepth = 16;
							unsigned short *sptr;
							unsigned short *src = scanline2;

							short *gptr = wavelet_array[0]->band[0];
							short *rptr = wavelet_array[1]->band[0];
							short *bptr = wavelet_array[2]->band[0];
							short *aptr = wavelet_array[3]->band[0];

							gptr += (wavelet_array[0]->pitch>>1) * y;//(info->height-1-y);
							rptr += (wavelet_array[1]->pitch>>1) * y;//(info->height-1-y);
							bptr += (wavelet_array[2]->pitch>>1) * y;//(info->height-1-y);
							aptr += (wavelet_array[3]->pitch>>1) * y;//(info->height-1-y);

							{
								__m128i *g = (__m128i *)gptr;
								__m128i *r = (__m128i *)rptr;
								__m128i *b = (__m128i *)bptr;
								__m128i *a = (__m128i *)aptr;
								__m128i *d = (__m128i *)src;
								__m128i v;

								__m128i rgb_limit_epi16 = _mm_set1_epi16(0x7fff - 0x3fff);

								for(x=0;x<info->width;x+=8)
								{
									v = _mm_load_si128(g++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_store_si128(d++, v);
								}
								for(x=0;x<info->width;x+=8)
								{
									v = _mm_load_si128(r++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_store_si128(d++, v);
								}
								for(x=0;x<info->width;x+=8)
								{
									v = _mm_load_si128(b++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_store_si128(d++, v);
								}
								for(x=0;x<info->width;x+=8)
								{
									v = _mm_load_si128(a++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_store_si128(d++, v);
								}
							}
							if(decoder->apply_color_active_metadata)
							{
								sptr = ApplyActiveMetaData4444(decoder, info->width, 1, y,
										(uint32_t *)src, (uint32_t *)scanline,
										info->format, &whitebitdepth, &flags);
							}
							else
							{
								if(decoder->RGBFilterBufferPhase == 1) //GRB
								{
									ConvertPlanarGRBAToPlanarRGBA((PIXEL *)scanline, (PIXEL *)src, info->width);
								}
								else
								{
									memcpy(scanline, src, info->width*4*2);
								}
								sptr = scanline;
							}

							Convert4444LinesToOutput(decoder, info->width, 1, y, sptr,
								newline, pitch, info->format, whitebitdepth, flags);
						}
					}
					break;
				}
			case ENCODED_FORMAT_RGB_444:		// Three planes of RGB 4:4:4
				{
					// already 444 RGB
					{
						flags = (ACTIVEMETADATA_PRESATURATED|ACTIVEMETADATA_PLANAR);
						{
							int whitebitdepth = 16;
							unsigned short *sptr;
							unsigned short *src = scanline2;

							short *gptr = wavelet_array[0]->band[0];
							short *rptr = wavelet_array[1]->band[0];
							short *bptr = wavelet_array[2]->band[0];

							gptr += (wavelet_array[0]->pitch>>1) * y;//(info->height-1-y);
							rptr += (wavelet_array[1]->pitch>>1) * y;//(info->height-1-y);
							bptr += (wavelet_array[2]->pitch>>1) * y;//(info->height-1-y);

							{
								__m128i *g = (__m128i *)gptr;
								__m128i *r = (__m128i *)rptr;
								__m128i *b = (__m128i *)bptr;
								__m128i *d = (__m128i *)src;
								__m128i v;

								__m128i rgb_limit_epi16 = _mm_set1_epi16(0x7fff - 0x3fff);

								for(x=0;x<info->width;x+=8)
								{
									v = _mm_load_si128(g++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_store_si128(d++, v);
								}
								for(x=0;x<info->width;x+=8)
								{
									v = _mm_load_si128(r++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_store_si128(d++, v);
								}
								for(x=0;x<info->width;x+=8)
								{
									v = _mm_load_si128(b++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_store_si128(d++, v);
								}
							}
							if(decoder->apply_color_active_metadata)
							{
								sptr = ApplyActiveMetaData(decoder, info->width, 1, y,
									(uint32_t *)src, (uint32_t *)scanline,
									info->format, &whitebitdepth, &flags);
							}
							else
							{
								if(decoder->RGBFilterBufferPhase == 1) //GRB
								{
									ConvertPlanarGRBToPlanarRGB((PIXEL *)scanline, (PIXEL *)src, info->width);
									sptr = scanline;
								}
								else
								{
									sptr = src;
								}
							}

							ConvertLinesToOutput(decoder, info->width, 1, y, sptr,
								newline, pitch, info->format, whitebitdepth, flags);
						}
					}
				}
				break;

			case ENCODED_FORMAT_YUV_422:		// Original encoding scheme for YUV 4:2:2
				{
					uint8_t *planar_output[3];
					int planar_pitch[3];
					short *yptr = wavelet_array[0]->band[0];
					short *uptr = wavelet_array[1]->band[0];
					short *vptr = wavelet_array[2]->band[0];
					unsigned short *src = scanline2;
					__m128i limit_epi16 = _mm_set1_epi16(0x7fff - 0x0fff);
					int shift = 4;
					int limit = 4095;
					ROI roi;
					roi.width = info->width;
					roi.height = 1;

					if(decoder->codec.precision == 8) // old YUV
					{
						shift = 6;
						limit_epi16 = _mm_set1_epi16(0x7fff - 0x03ff);
						limit = 1023;
					}

					yptr += (wavelet_array[0]->pitch>>1) * y;//(info->height-1-y);
					uptr += (wavelet_array[1]->pitch>>1) * y;//(info->height-1-y);
					vptr += (wavelet_array[2]->pitch>>1) * y;//(info->height-1-y);

					{
						__m128i *g = (__m128i *)yptr;
						__m128i *r = (__m128i *)uptr;
						__m128i *b = (__m128i *)vptr;
						__m128i *d = (__m128i *)src;
						__m128i v;

						int widthY = info->width;
						int widthY8 = info->width & ~7;
						int widthC = info->width/2;
						int widthC8 = widthC & ~7;
						unsigned short *sptr;

						for(x=0;x<widthY8;x+=8)
						{
							v = _mm_load_si128(g++);
							v = _mm_adds_epi16(v, limit_epi16);
							v = _mm_subs_epu16(v, limit_epi16);
							v = _mm_slli_epi16(v, shift);
							_mm_storeu_si128(d++, v);
						}
						yptr = (short *)g;
						sptr = (unsigned short *)d;
						for(;x<widthY;x++)
						{
							int val = *yptr++;
							if(val < 0) val = 0;
							if(val > limit) val = limit;
							val <<= shift;
							*sptr++ = val;
						}
						d = (__m128i *)sptr;
						for(x=0;x<widthC8;x+=8)
						{
							v = _mm_load_si128(r++);
							v = _mm_adds_epi16(v, limit_epi16);
							v = _mm_subs_epu16(v, limit_epi16);
							v = _mm_slli_epi16(v, shift);
							_mm_storeu_si128(d++, v);
						}
						uptr = (short *)r;
						sptr = (unsigned short *)d;
						for(;x<widthC;x++)
						{
							int val = *uptr++;
							if(val < 0) val = 0;
							if(val > limit) val = limit;
							val <<= shift;
							*sptr++ = val;
						}
						d = (__m128i *)sptr;
						for(x=0;x<widthC8;x+=8)
						{
							v = _mm_load_si128(b++);
							v = _mm_adds_epi16(v, limit_epi16);
							v = _mm_subs_epu16(v, limit_epi16);
							v = _mm_slli_epi16(v, shift);
							_mm_storeu_si128(d++, v);
						}
						vptr = (short *)b;
						sptr = (unsigned short *)d;
						for(;x<widthC;x++)
						{
							int val = *vptr++;
							if(val < 0) val = 0;
							if(val > limit) val = limit;
							val <<= shift;
							*sptr++ = val;
						}
					}


					planar_output[0] = (uint8_t *)src;
					planar_output[1] = (uint8_t *)(src + info->width);
					planar_output[2] = (uint8_t *)(src + info->width*3/2);
					planar_pitch[0] = 0;
					planar_pitch[1] = 0;
					planar_pitch[2] = 0;

					if(!decoder->apply_color_active_metadata)
					{
						int whitebitdepth = 16;
						int flags = ACTIVEMETADATA_SRC_8PIXEL_PLANAR;
						ConvertYUVRow16uToBGRA64(planar_output, planar_pitch, roi,
							(unsigned char *)scanline, info->width, pitch,
							COLOR_FORMAT_RGB_8PIXEL_PLANAR, color_space, &whitebitdepth, &flags);

						ConvertLinesToOutput(decoder, info->width, 1, y, scanline,
							newline, pitch, info->format, whitebitdepth, flags);
					}
					else
					{
						//unsigned short *src = scanline2;
						int whitebitdepth = 16;

						{
							int targetformat = COLOR_FORMAT_RGB_8PIXEL_PLANAR;
							int flags = ACTIVEMETADATA_SRC_8PIXEL_PLANAR;
							int colorspace = color_space & (8|3); // VSRGB is done in cube

							if(info->width / 16 * 16 != info->width)
							{
								targetformat = COLOR_FORMAT_WP13;
								whitebitdepth = 13;
								flags = 0;
							}
							ConvertYUVRow16uToBGRA64(planar_output, planar_pitch, roi,
								(unsigned char *)scanline, info->width, pitch,
								targetformat, colorspace, &whitebitdepth, &flags);

							sptr = ApplyActiveMetaData(decoder, info->width, 1, y,
									(uint32_t *)scanline, (uint32_t *)scanline2,
									info->format, &whitebitdepth, &flags);

							if(color_space & COLOR_SPACE_VS_RGB)
							{
								ConvertCGRGBtoVSRGB((PIXEL *)sptr, info->width, whitebitdepth, flags);
							}

							ConvertLinesToOutput(decoder, info->width, 1, y, sptr,
								newline, pitch, info->format, whitebitdepth, flags);
						}
					}
				}
				break;
			}

			y++;
		}
		else
		{
			// No more work to do
			return;
		}
	}
}


/* ---- Row16uQuarter2OutputFormat_sse2 ---- */
void Row16uQuarter2OutputFormat_sse2(DECODER *decoder, FRAME_INFO *info, int thread_index,
	uint8_t *output, int pitch, int frame, uint8_t *scratch, size_t scratchsize, int threading,
	uint8_t *channeldata[TRANSFORM_MAX_CHANNELS], // used in quarter res decodes
	int channelpitch[TRANSFORM_MAX_CHANNELS]) // used in quarter res decodes)
{

	THREAD_ERROR error = THREAD_ERROR_OKAY;
	//int channel;

	unsigned short *scanline;
	unsigned short *sptr;
	unsigned short *scanline2;
	//unsigned short *sptr2;
    char *buffer = (char *)scratch;
	//size_t buffer_size = scratchsize;

	//uint8_t *outyuv;
	uint8_t *line = output;
	int x,y=0;
	int color_space = decoder->frame.colorspace;
	//CODEC_STATE *codec = &decoder->codec;
	//int num_channels = codec->num_channels;

	scanline = (unsigned short *)buffer;
	scanline2 = scanline;
	scanline2+= info->width*4;

	if (channeldata[0] == NULL) {
		decoder->error = CODEC_ERROR_BAD_FRAME;
		return;
	}

	for (;;)
	{
		if(threading)
		{
			int work_index;
			// Wait for one row from each channel to process
			error = PoolThreadWaitForWork(&decoder->worker_thread.pool, &work_index, thread_index);
			if (error != THREAD_ERROR_OKAY)
				return; // No more work to do

			y = work_index;
		}

		if(y<info->height)
		{
			uint8_t *newline = line;
			int flags = 0;

			newline += pitch*y;

			//memcpy(scanline, newline, info->width*4);

			switch (decoder->codec.encoded_format)
			{
			case ENCODED_FORMAT_RGBA_4444:		// Four plane
				if(ALPHAOUTPUT(info->format))
				{
					// already 444 RGB
					if(decoder->use_active_metadata_decoder)
					{
						flags = (ACTIVEMETADATA_PRESATURATED|ACTIVEMETADATA_PLANAR);
						{
							int width8 = (info->width>>3)*8;
							int whitebitdepth = 16;
							unsigned short *sptr;
							unsigned short *src = scanline2;

							short *gptr = (short *)channeldata[0];
							short *rptr = (short *)channeldata[1];
							short *bptr = (short *)channeldata[2];
							short *aptr = (short *)channeldata[3];

							gptr += (channelpitch[0]>>1) * y;//(info->height-1-y);
							rptr += (channelpitch[1]>>1) * y;//(info->height-1-y);
							bptr += (channelpitch[2]>>1) * y;//(info->height-1-y);
							aptr += (channelpitch[3]>>1) * y;//(info->height-1-y);

							decoder->RGBFilterBufferPhase = 0;

							{
								__m128i *g = (__m128i *)gptr;
								__m128i *r = (__m128i *)rptr;
								__m128i *b = (__m128i *)bptr;
								__m128i *a = (__m128i *)aptr;
								__m128i *d = (__m128i *)src;
								__m128i v;

								__m128i rgb_limit_epi16 = _mm_set1_epi16(0x7fff - 0x3fff);

								for(x=0;x<width8;x+=8)
								{
									v = _mm_load_si128(r++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_storeu_si128(d++, v);
								}
								src = (unsigned short *)d;
								gptr = (short *)g;
								for(;x<info->width;x++)
								{
									int val = *gptr++;
									if(val < 0) val = 0;
									if(val > 16383) val = 16383;
									val <<= 2;
									*src++ = val;
								}

								d = (__m128i *)src;
								for(x=0;x<width8;x+=8)
								{
									v = _mm_load_si128(g++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_storeu_si128(d++, v);
								}
								src = (unsigned short *)d;
								rptr = (short *)r;
								for(;x<info->width;x++)
								{
									int val = *rptr++;
									if(val < 0) val = 0;
									if(val > 16383) val = 16383;
									val <<= 2;
									*src++ = val;
								}

								d = (__m128i *)src;
								for(x=0;x<width8;x+=8)
								{
									v = _mm_load_si128(b++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_storeu_si128(d++, v);
								}
								src = (unsigned short *)d;
								bptr = (short *)b;
								for(;x<info->width;x++)
								{
									int val = *bptr++;
									if(val < 0) val = 0;
									if(val > 16383) val = 16383;
									val <<= 2;
									*src++ = val;
								}
								
								d = (__m128i *)src;
								for(x=0;x<width8;x+=8)
								{
									v = _mm_load_si128(a++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_storeu_si128(d++, v);
								}
								src = (unsigned short *)d;
								aptr = (short *)b;
								for(;x<info->width;x++)
								{
									int val = *aptr++;
									if(val < 0) val = 0;
									if(val > 16383) val = 16383;
									val <<= 2;
									*src++ = val;
								}
							}
							src = scanline2;
							if(decoder->apply_color_active_metadata)
								sptr = ApplyActiveMetaData4444(decoder, info->width, 1, y,
									(uint32_t *)src, (uint32_t *)scanline,
									info->format, &whitebitdepth, &flags);
							else
								sptr = src;

							Convert4444LinesToOutput(decoder, info->width, 1, y, sptr,
								newline, pitch, info->format, whitebitdepth, flags);
						}
					}
					else
					{
						flags = (ACTIVEMETADATA_PRESATURATED|ACTIVEMETADATA_PLANAR);
						{
							int whitebitdepth = 16;

							//sptr = ApplyActiveMetaData(decoder, info->width, 1, scanline, scanline2,
							//	info->format, &whitebitdepth, &flags);
							memcpy(scanline, newline, info->width*3*2);

							ConvertLinesToOutput(decoder, info->width, 1, y, scanline,
								newline, pitch, info->format, whitebitdepth, flags);
						}
					}
					break;
				}
			case ENCODED_FORMAT_RGB_444:		// Three planes of RGB 4:4:4
				{
					// already 444 RGB
					{
						flags = (ACTIVEMETADATA_PRESATURATED|ACTIVEMETADATA_PLANAR);
						{
							int width8 = (info->width>>3)*8;
							int whitebitdepth = 16;
							unsigned short *sptr;
							unsigned short *src = scanline2;

							short *gptr = (short *)channeldata[0];
							short *rptr = (short *)channeldata[1];
							short *bptr = (short *)channeldata[2];

							gptr += (channelpitch[0]>>1) * y;//(info->height-1-y);
							rptr += (channelpitch[1]>>1) * y;//(info->height-1-y);
							bptr += (channelpitch[2]>>1) * y;//(info->height-1-y);

							{
								__m128i *g = (__m128i *)gptr;
								__m128i *r = (__m128i *)rptr;
								__m128i *b = (__m128i *)bptr;
								__m128i *d = (__m128i *)src;
								__m128i v;

								__m128i rgb_limit_epi16 = _mm_set1_epi16(0x7fff - 0x3fff);

								for(x=0;x<width8;x+=8)
								{
									v = _mm_load_si128(g++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_storeu_si128(d++, v);
								}
								src = (unsigned short *)d;
								gptr = (short *)g;
								for(;x<info->width;x++)
								{
									int val = *gptr++;
									if(val < 0) val = 0;
									if(val > 16383) val = 16383;
									val <<= 2;
									*src++ = val;
								}

								d = (__m128i *)src;
								for(x=0;x<width8;x+=8)
								{
									v = _mm_load_si128(r++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_storeu_si128(d++, v);
								}
								src = (unsigned short *)d;
								rptr = (short *)r;
								for(;x<info->width;x++)
								{
									int val = *rptr++;
									if(val < 0) val = 0;
									if(val > 16383) val = 16383;
									val <<= 2;
									*src++ = val;
								}

								d = (__m128i *)src;
								for(x=0;x<width8;x+=8)
								{
									v = _mm_load_si128(b++);
									v = _mm_adds_epi16(v, rgb_limit_epi16);
									v = _mm_subs_epu16(v, rgb_limit_epi16);
									v = _mm_slli_epi16(v, 2);
									_mm_storeu_si128(d++, v);
								}
								src = (unsigned short *)d;
								bptr = (short *)b;
								for(;x<info->width;x++)
								{
									int val = *bptr++;
									if(val < 0) val = 0;
									if(val > 16383) val = 16383;
									val <<= 2;
									*src++ = val;
								}
							}
							src = scanline2;
							if(decoder->apply_color_active_metadata)
							{
								sptr = ApplyActiveMetaData(decoder, info->width, 1, y,
									(uint32_t *)src, (uint32_t *)scanline,
									info->format, &whitebitdepth, &flags);
							}
							else
							{
								if(decoder->RGBFilterBufferPhase == 1) //GRB
								{
									ConvertPlanarGRBToPlanarRGB((PIXEL *)scanline, (PIXEL *)src, info->width);
									sptr = scanline;
								}
								else
								{
									sptr = src;
								}
							}

							ConvertLinesToOutput(decoder, info->width, 1, y, sptr,
								newline, pitch, info->format, whitebitdepth, flags);
						}
					}
				}
				break;

			case ENCODED_FORMAT_YUV_422:		// Original encoding scheme for YUV 4:2:2
				{
					int whitebitdepth = 16;
					uint8_t *planar_output[3];
					int planar_pitch[3];
					ROI roi;
					roi.width = info->width;
					roi.height = 1;



						/*	short *gptr = (short *)channeldata[0];
							short *rptr = (short *)channeldata[1];
							short *bptr = (short *)channeldata[2];

							gptr += (channelpitch[0]>>0) * y;//(info->height-1-y);
							rptr += (channelpitch[1]>>0) * y;//(info->height-1-y);
							bptr += (channelpitch[2]>>0) * y;//(info->height-1-y);
*/
					planar_output[0] = channeldata[0] + (channelpitch[0]) * y;
					planar_output[1] = channeldata[1] + (channelpitch[1]) * y;
					planar_output[2] = channeldata[2] + (channelpitch[2]) * y;
					planar_pitch[0] = 0;
					planar_pitch[1] = 0;
					planar_pitch[2] = 0;


					{
						unsigned short *src = scanline2;
						unsigned short *chns[3];
						int colorspace = color_space; 

						{
							__m128i *Y = (__m128i *)planar_output[0];
							__m128i *U = (__m128i *)planar_output[1];
							__m128i *V = (__m128i *)planar_output[2];
							__m128i *d = (__m128i *)src;
							__m128i v;

							short *yptr, *uptr, *vptr;

							__m128i rgb_limit_epi16 = _mm_set1_epi16(0x7fff - 0x0fff);
							int shift = 4;
							int limit = 4095;

							int widthY = info->width;
							int widthY8 = info->width & ~7;
							int widthC = info->width/2;
							int widthC8 = widthC & ~7;
							chns[0] = (unsigned short *)d;
							for(x=0;x<widthY8;x+=8)
							{
								v = _mm_load_si128(Y++);
								v = _mm_adds_epi16(v, rgb_limit_epi16);
								v = _mm_subs_epu16(v, rgb_limit_epi16);
								v = _mm_slli_epi16(v, 4);
								_mm_storeu_si128(d++, v);
							}
							yptr = (short *)Y;
							sptr = (unsigned short *)d;
							for(;x<widthY;x++)
							{
								int val = *yptr++;
								if(val < 0) val = 0;
								if(val > limit) val = limit;
								val <<= shift;
								*sptr++ = val;
							}
							chns[1] = sptr;
							d = (__m128i *)sptr;
							for(x=0;x<widthC8;x+=8)
							{
								//v = _mm_load_si128(U++);
								v = _mm_loadu_si128(U++);
								v = _mm_adds_epi16(v, rgb_limit_epi16);
								v = _mm_subs_epu16(v, rgb_limit_epi16);
								v = _mm_slli_epi16(v, 4);
								_mm_storeu_si128(d++, v);
							}
							uptr = (short *)U;
							sptr = (unsigned short *)d;
							for(;x<widthC;x++)
							{
								int val = *uptr++;
								if(val < 0) val = 0;
								if(val > limit) val = limit;
								val <<= shift;
								*sptr++ = val;
							}
							chns[2] = sptr;
							d = (__m128i *)sptr;
							for(x=0;x<widthC8;x+=8)
							{
								//v = _mm_load_si128(V++);
								v = _mm_loadu_si128(V++);
								v = _mm_adds_epi16(v, rgb_limit_epi16);
								v = _mm_subs_epu16(v, rgb_limit_epi16);
								v = _mm_slli_epi16(v, 4);
								_mm_storeu_si128(d++, v);
							}
							vptr = (short *)V;
							sptr = (unsigned short *)d;
							for(;x<widthC;x++)
							{
								int val = *vptr++;
								if(val < 0) val = 0;
								if(val > limit) val = limit;
								val <<= shift;
								*sptr++ = val;
							}
						}

						//planar_output[0] = (uint8_t*)src;
						//planar_output[1] = planar_output[0] + info->width*2;
						//planar_output[2] = planar_output[1] + info->width;

						planar_output[0] = (uint8_t*)chns[0];
						planar_output[1] = (uint8_t*)chns[1];
						planar_output[2] = (uint8_t*)chns[2];

						{
							int targetformat = COLOR_FORMAT_RGB_8PIXEL_PLANAR;
							int flags = ACTIVEMETADATA_SRC_8PIXEL_PLANAR;
						
							if(decoder->apply_color_active_metadata)
								colorspace = color_space & (8|3); // VSRGB is done in cube

							if(info->width / 16 * 16 != info->width)
							{
								targetformat = COLOR_FORMAT_WP13;
								whitebitdepth = 13;
								flags = 0;
							}
							ConvertYUVRow16uToBGRA64(planar_output, planar_pitch, roi,
								(unsigned char *)scanline, info->width, pitch,
								targetformat, colorspace, &whitebitdepth, &flags);
						
							//flags = (ACTIVEMETADATA_PRESATURATED|ACTIVEMETADATA_SRC_8PIXEL_PLANAR);	
							sptr = scanline;
							if(decoder->apply_color_active_metadata)
								sptr = ApplyActiveMetaData(decoder, info->width, 1, y,
										(uint32_t *)scanline, (uint32_t *)scanline2,
										info->format, &whitebitdepth, &flags);

							if(decoder->apply_color_active_metadata && color_space & COLOR_SPACE_VS_RGB)
							{
								ConvertCGRGBtoVSRGB((PIXEL *)sptr, info->width, whitebitdepth, flags);
							}

							ConvertLinesToOutput(decoder, info->width, 1, y, sptr,
								newline, pitch, info->format, whitebitdepth, flags);
						}
					}
				}
				break;
			}

			if(!threading)
				y++;
		}
		else
		{
			// No more work to do
			return;
		}
	}
}


/* ---- InvertHorizontalStrip16sBayerThruLUT_sse2 ---- */
void InvertHorizontalStrip16sBayerThruLUT_sse2(HorizontalFilterParams)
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
	unsigned short *sptr;
	unsigned short *sptr2;
	unsigned short *sptraligned;
	//unsigned short scanline[8192*3];
	//unsigned short scanline2[8192*3];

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
	//float scale;

	uint8_t *scratch = NULL;
	size_t scratchsize = 0;
	uint8_t *scanline;
	uint8_t *scanline2;
	//ROI output_strip = roi;

	scratch = decoder->threads_buffer[thread_index];
	scratchsize = decoder->threads_buffer_size;
	scanline = scratch;
	scanline2 = (uint8_t *)((uintptr_t)scratch + ((scratchsize & 0xffffffe0)/2));
	
	sptraligned = (unsigned short *)ALIGNED_PTR(scanline);
	sptr = sptraligned;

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
		__m128i gg_low1_epi16;		// Lowpass coefficients
		__m128i gg_low2_epi16;
		__m128i bg_low1_epi16;
		__m128i bg_low2_epi16;
		__m128i rg_low1_epi16;
		__m128i rg_low2_epi16;

		__m128i gg_high1_epi16;		// Highpass coefficients
		__m128i gg_high2_epi16;
		__m128i bg_high1_epi16;
		__m128i bg_high2_epi16;
		__m128i rg_high1_epi16;
		__m128i rg_high2_epi16;

		// The fast loop merges values from different phases to allow aligned stores
		__m128i *outptr = (__m128i *)&output[0];
		__m128i *scanlineptr = (__m128i *)sptr;

		//const __m128i mask_epi32 = _mm_set1_epi32(0xffff);
		const __m128i value128_epi16 = _mm_set1_epi16((1<<precision)/2);

		__m128i limiterRGB = _mm_set1_epi16(0x7fff - ((1<<precision)-1));
	//	__m128i limiter = _mm_set1_epi16(0x7fff - 0x3fff);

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

		sptr2 = sptr;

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
		//even >>= descale_shift;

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
		//odd >>= descale_shift;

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
		//even >>= descale_shift;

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
		//odd >>= descale_shift;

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
		//even >>= descale_shift;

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
		//odd >>= descale_shift;

		// Save the value for use in the fast loop
		rg_odd_value = odd;


		// Preload the first eight lowpass luma coefficients
		gg_low1_epi16 = _mm_load_si128((__m128i *)&gg_lowpass_ptr[0]);

		// Preload the first eight highpass luma coefficients
		gg_high1_epi16 = _mm_load_si128((__m128i *)&gg_highpass_ptr[0]);

		// Preload the first eight lowpass u chroma coefficients
		bg_low1_epi16 = _mm_load_si128((__m128i *)&bg_lowpass_ptr[0]);

		// Preload the first eight highpass u chroma coefficients
		bg_high1_epi16 = _mm_load_si128((__m128i *)&bg_highpass_ptr[0]);

		// Preload the first eight lowpass v chroma coefficients
		rg_low1_epi16 = _mm_load_si128((__m128i *)&rg_lowpass_ptr[0]);

		// Preload the first eight highpass v chroma coefficients
 		rg_high1_epi16 = _mm_load_si128((__m128i *)&rg_highpass_ptr[0]);


		// The reconstruction filters use pixels starting at the first column
		for (; column < post_column; column += column_step)
		{
			__m128i g1_output_epi16;
			__m128i g2_output_epi16;
			__m128i r1_output_epi16;
			__m128i r2_output_epi16;
			__m128i b1_output_epi16;
			__m128i b2_output_epi16;

			__m128i gg1_output_epi16;
			__m128i gg2_output_epi16;
			__m128i rg1_output_epi16;
			__m128i rg2_output_epi16;
			__m128i bg1_output_epi16;
			__m128i bg2_output_epi16;

			//__m128i y1_output_epi16;
			//__m128i y2_output_epi16;
			//__m128i u1_output_epi16;
			//__m128i u2_output_epi16;
			//__m128i v1_output_epi16;
			//__m128i v2_output_epi16;

			//__m128i urg_epi16;
			//__m128i yuv1_epi16;
			//__m128i yuv2_epi16;
			//__m128i yuv1_epi8;
			//__m128i yuv2_epi8;
			//__m128i yuv3_epi8;
			//__m128i yuv4_epi8;

			__m128i even_epi16;		// Result of convolution with even filter
			__m128i odd_epi16;		// Result of convolution with odd filter
			__m128i temp_epi16;
			//__m128i temp_epi32;
			//__m128i tempB_epi32;
			//__m128i rgb_epi32;
			__m128i zero_epi128;

			__m128i out_epi16;		// Reconstructed data
			//__m128i mask_epi16;
			//__m128i lsb_epi16;
			//__m128i sign_epi16;
			//__m128i high_epi16;

			__m128i low1_epi16;
			__m128i low2_epi16;
			__m128i high1_epi16;
			__m128i high2_epi16;

			//DAN031304 -- correct inverse filter
			__m128i half_epi16 = _mm_set1_epi16(4);
			__m128i offset_epi16 = _mm_set1_epi16(2048);

			uint32_t temp;		// Temporary register for last two values


			/***** Compute the first eight luma output values *****/

			// Preload the second eight lowpass coefficients
			gg_low2_epi16 = _mm_load_si128((__m128i *)&gg_lowpass_ptr[column + 8]);

			// Preload the second eight highpass coefficients
			gg_high2_epi16 = _mm_load_si128((__m128i *)&gg_highpass_ptr[column + 8]);

			// Move the current set of coefficients to working registers
			low1_epi16 = gg_low1_epi16;
			high1_epi16 = gg_high1_epi16;

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift the highpass correction by one column
			high1_epi16 = _mm_srli_si128(high1_epi16, 1*2);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);


			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, gg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, gg_odd_value, 1);

			// Save the eight luma values for packing later
			gg1_output_epi16 = out_epi16;

			// Save the remaining two output values
			gg_even_value = (short)temp;
			gg_odd_value = (short)(temp >> 16);


			/***** Compute the second eight luma output values *****/

			// Move the next set of coefficients to working registers
			low2_epi16 = gg_low2_epi16;
			high2_epi16 = gg_high2_epi16;

			// Shift in the new pixels for the next stage of the loop
			low1_epi16 = _mm_srli_si128(low1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(low2_epi16, 4*2);
			low1_epi16 = _mm_or_si128(low1_epi16, temp_epi16);

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift in the next four highpass coefficients
			high1_epi16 = _mm_srli_si128(high1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(high2_epi16, 3*2);
			high1_epi16 = _mm_or_si128(high1_epi16, temp_epi16);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, gg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, gg_odd_value, 1);

			// Save the eight luma values for packing later
			gg2_output_epi16 = out_epi16;

			// Save the remaining two output values
			gg_even_value = (short)temp;
			gg_odd_value = (short)(temp >> 16);

			// The second eight lowpass coefficients are used later in the loop
			gg_low1_epi16 = gg_low2_epi16;

			// The second eight highpass coefficients are used later in the loop
			gg_high1_epi16 = gg_high2_epi16;


			/***** Compute the first eight u chroma output values *****/

			// Preload the second eight lowpass coefficients
			bg_low2_epi16 = _mm_load_si128((__m128i *)&bg_lowpass_ptr[column + 8]);

			// Preload the second eight highpass coefficients
			bg_high2_epi16 = _mm_load_si128((__m128i *)&bg_highpass_ptr[column + 8]);

			// Move the current set of coefficients to working registers
			low1_epi16 = bg_low1_epi16;
			high1_epi16 = bg_high1_epi16;

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift the highpass correction by one column
			high1_epi16 = _mm_srli_si128(high1_epi16, 1*2);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, bg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, bg_odd_value, 1);

			// Save the eight u chroma values for packing later
			bg1_output_epi16 = out_epi16;

			// Save the remaining two output values
			bg_even_value = (short)temp;
			bg_odd_value = (short)(temp >> 16);


			/***** Compute the second eight u chroma output values *****/

			// Move the next set of coefficients to working registers
			low2_epi16 = bg_low2_epi16;
			high2_epi16 = bg_high2_epi16;

			// Shift in the new pixels for the next stage of the loop
			low1_epi16 = _mm_srli_si128(low1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(low2_epi16, 4*2);
			low1_epi16 = _mm_or_si128(low1_epi16, temp_epi16);

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift in the next four highpass coefficients
			high1_epi16 = _mm_srli_si128(high1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(high2_epi16, 3*2);
			high1_epi16 = _mm_or_si128(high1_epi16, temp_epi16);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, bg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, bg_odd_value, 1);

			// Save the eight u chroma values for packing later
			bg2_output_epi16 = out_epi16;

			// Save the remaining two output values
			bg_even_value = (short)temp;
			bg_odd_value = (short)(temp >> 16);

			// The second eight lowpass coefficients are the current values in the next iteration
			bg_low1_epi16 = bg_low2_epi16;

			// The second eight highpass coefficients are the current values in the next iteration
			bg_high1_epi16 = bg_high2_epi16;



			/***** Compute the first eight v chroma output values *****/

			// Preload the second eight lowpass coefficients
			rg_low2_epi16 = _mm_load_si128((__m128i *)&rg_lowpass_ptr[column + 8]);

			// Preload the second eight highpass coefficients
			rg_high2_epi16 = _mm_load_si128((__m128i *)&rg_highpass_ptr[column + 8]);

			// Move the current set of coefficients to working registers
			low1_epi16 = rg_low1_epi16;
			high1_epi16 = rg_high1_epi16;

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift the highpass correction by one column
			high1_epi16 = _mm_srli_si128(high1_epi16, 1*2);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, rg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, rg_odd_value, 1);

			// Save the eight u chroma values for packing later
			rg1_output_epi16 = out_epi16;

			// Save the remaining two output values
			rg_even_value = (short)temp;
			rg_odd_value = (short)(temp >> 16);


			/***** Compute the second eight v chroma output values *****/

			// Move the next set of coefficients to working registers
			low2_epi16 = rg_low2_epi16;
			high2_epi16 = rg_high2_epi16;

			// Shift in the new pixels for the next stage of the loop
			low1_epi16 = _mm_srli_si128(low1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(low2_epi16, 4*2);
			low1_epi16 = _mm_or_si128(low1_epi16, temp_epi16);

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift in the next four highpass coefficients
			high1_epi16 = _mm_srli_si128(high1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(high2_epi16, 3*2);
			high1_epi16 = _mm_or_si128(high1_epi16, temp_epi16);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, rg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, rg_odd_value, 1);

			// Save the eight u chroma values for packing later
			rg2_output_epi16 = out_epi16;

			// Save the remaining two output values
			rg_even_value = (short)temp;
			rg_odd_value = (short)(temp >> 16);

			// The second eight lowpass coefficients are the current values in the next iteration
			rg_low1_epi16 = rg_low2_epi16;

			// The second eight highpass coefficients are the current values in the next iteration
			rg_high1_epi16 = rg_high2_epi16;












			//r_output_epi16  = ((rg_output_epi16 - 32768)<<1)+gg_output_epi16
			//r_output_epi16  = ((rg_output_epi16>>3 - 32768>>3))+gg_output_epi16>>4


			g1_output_epi16 = gg1_output_epi16;

			r1_output_epi16 = rg1_output_epi16;//_mm_srli_epi16(rg1_output_epi16,2);
			r1_output_epi16 = _mm_subs_epi16(r1_output_epi16, value128_epi16);
			r1_output_epi16 = _mm_slli_epi16(r1_output_epi16,1);
			r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, g1_output_epi16);

			b1_output_epi16 = bg1_output_epi16;//_mm_srli_epi16(bg1_output_epi16,2);
			b1_output_epi16 = _mm_subs_epi16(b1_output_epi16, value128_epi16);
			b1_output_epi16 = _mm_slli_epi16(b1_output_epi16,1);
			b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, g1_output_epi16);


			 r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, limiterRGB);
			 r1_output_epi16 = _mm_subs_epu16(r1_output_epi16, limiterRGB);

			 g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, limiterRGB);
			 g1_output_epi16 = _mm_subs_epu16(g1_output_epi16, limiterRGB);

			 b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, limiterRGB);
			 b1_output_epi16 = _mm_subs_epu16(b1_output_epi16, limiterRGB);

			r1_output_epi16 = _mm_slli_epi16(r1_output_epi16,16-precision);
			g1_output_epi16 = _mm_slli_epi16(g1_output_epi16,16-precision);
			b1_output_epi16 = _mm_slli_epi16(b1_output_epi16,16-precision);

 			_mm_store_si128(scanlineptr++, r1_output_epi16);
			_mm_store_si128(scanlineptr++, g1_output_epi16);
			_mm_store_si128(scanlineptr++, b1_output_epi16);


			zero_epi128 = _mm_setzero_si128();


			g2_output_epi16 = gg2_output_epi16;//_mm_srli_epi16(gg2_output_epi16,2);

			r2_output_epi16 = rg2_output_epi16;//_mm_srli_epi16(rg2_output_epi16,2);
			r2_output_epi16 = _mm_subs_epi16(r2_output_epi16, value128_epi16);
			r2_output_epi16 = _mm_slli_epi16(r2_output_epi16,1);
			r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, g2_output_epi16);

			b2_output_epi16 = bg2_output_epi16;//_mm_srli_epi16(bg2_output_epi16,2);
			b2_output_epi16 = _mm_subs_epi16(b2_output_epi16, value128_epi16);
			b2_output_epi16 = _mm_slli_epi16(b2_output_epi16,1);
			b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, g2_output_epi16);



			 r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, limiterRGB);
			 r2_output_epi16 = _mm_subs_epu16(r2_output_epi16, limiterRGB);

			 g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, limiterRGB);
			 g2_output_epi16 = _mm_subs_epu16(g2_output_epi16, limiterRGB);

			 b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, limiterRGB);
			 b2_output_epi16 = _mm_subs_epu16(b2_output_epi16, limiterRGB);

			r2_output_epi16 = _mm_slli_epi16(r2_output_epi16,16-precision);
			g2_output_epi16 = _mm_slli_epi16(g2_output_epi16,16-precision);
			b2_output_epi16 = _mm_slli_epi16(b2_output_epi16,16-precision);

			_mm_store_si128(scanlineptr++, r2_output_epi16);
			_mm_store_si128(scanlineptr++, g2_output_epi16);
			_mm_store_si128(scanlineptr++, b2_output_epi16);

			// Store the first sixteen bytes of output values
		//	_mm_store_si128(outptr++, yuv1_epi8);

					// Store the second sixteen bytes of output values
		//	_mm_store_si128(outptr++, yuv2_epi8);

		}

		// Should have exited the loop with the column equal to the post processing column
	//	assert(column == post_column);

		colptr = (uint8_t *)outptr;

		sptr = (unsigned short *)scanlineptr;

//////////////////////////////////////////// *******************************************************************************************************************
//TODO: Non-SSE code not upgraded for Bayer. *******************************************************************************************************************
//////////////////////////////////////////// *******************************************************************************************************************
#if 0
		/*
		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column += 2)
		{
			int y1_even_value;
			int y2_even_value;
			int y1_odd_value;
			int y2_odd_value;


			// First pair of luma output values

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


			// Pair of u chroma output values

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


			// Second pair of luma output values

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


			// Pair of v chroma output values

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


		// Advance the output pointer to the next row

		output += output_pitch;
		*/
#endif

		// Advance to the next row of coefficients in each channel
		gg_lowpass_ptr += lowpass_pitch[0];
		bg_lowpass_ptr += lowpass_pitch[1];
		rg_lowpass_ptr += lowpass_pitch[2];
		gg_highpass_ptr += highpass_pitch[0];
		bg_highpass_ptr += highpass_pitch[1];
		rg_highpass_ptr += highpass_pitch[2];
	}

	{
		int flags = ACTIVEMETADATA_SRC_8PIXEL_PLANAR;
		int whitebitdepth = 16;
		unsigned char *outA8, *outB8;
		int pitch;

		outA8 = (unsigned char *)output;
		output += output_pitch;
		outB8 = (unsigned char *)output;
		pitch = (int)((intptr_t)outB8 - (intptr_t)outA8);

		//TODO: Get the scanline number
		sptr2 = sptraligned;
		if(decoder->apply_color_active_metadata)
			sptr2 = ApplyActiveMetaData(decoder, width*2, height, -1,
				(uint32_t *)sptraligned, (uint32_t *)scanline2,
				format, &whitebitdepth, &flags);

		ConvertLinesToOutput(decoder, width*2, height, 0, sptr2, outA8, pitch,
			format, whitebitdepth, flags);
	}
}


/* ---- InvertHorizontalStrip16s444ThruLUT_sse2 ---- */
void InvertHorizontalStrip16s444ThruLUT_sse2(HorizontalFilterParams)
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
	unsigned short *sptr;
	unsigned short *sptr2;
	unsigned short *sptraligned;
	//unsigned short scanline[8192*3];
	//unsigned short scanline2[8192*3];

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
	//float scale;

	uint8_t *scratch = NULL;
	size_t scratchsize = 0;
	uint8_t *scanline;
	uint8_t *scanline2;
	//ROI output_strip = roi;

	scratch = (uint8_t *)decoder->threads_buffer[thread_index];
	scratchsize = decoder->threads_buffer_size;
	scanline = scratch;
	scanline2 = (scratch + ((scratchsize & 0xffffffe0)/2));
	
	sptraligned = (unsigned short *)ALIGNED_PTR(scanline);
	sptr = sptraligned;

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
		__m128i gg_low1_epi16;		// Lowpass coefficients
		__m128i gg_low2_epi16;
		__m128i bg_low1_epi16;
		__m128i bg_low2_epi16;
		__m128i rg_low1_epi16;
		__m128i rg_low2_epi16;

		__m128i gg_high1_epi16;		// Highpass coefficients
		__m128i gg_high2_epi16;
		__m128i bg_high1_epi16;
		__m128i bg_high2_epi16;
		__m128i rg_high1_epi16;
		__m128i rg_high2_epi16;

		// The fast loop merges values from different phases to allow aligned stores
		__m128i *outptr = (__m128i *)&output[0];
		__m128i *scanlineptr = (__m128i *)sptr;

		//const __m128i mask_epi32 = _mm_set1_epi32(0xffff);
		//const __m128i value128_epi16 = _mm_set1_epi16((1<<precision)/2);

		__m128i limiterRGB = _mm_set1_epi16(0x7fff - ((1<<precision)-1));
	//	__m128i limiter = _mm_set1_epi16(0x7fff - 0x3fff);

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

		sptr2 = sptr;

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
		//even >>= descale_shift;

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
		//odd >>= descale_shift;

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
		//even >>= descale_shift;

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
		//odd >>= descale_shift;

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
		//even >>= descale_shift;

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
		//odd >>= descale_shift;

		// Save the value for use in the fast loop
		rg_odd_value = odd;


		// Preload the first eight lowpass luma coefficients
		gg_low1_epi16 = _mm_load_si128((__m128i *)&gg_lowpass_ptr[0]);

		// Preload the first eight highpass luma coefficients
		gg_high1_epi16 = _mm_load_si128((__m128i *)&gg_highpass_ptr[0]);

		// Preload the first eight lowpass u chroma coefficients
		bg_low1_epi16 = _mm_load_si128((__m128i *)&bg_lowpass_ptr[0]);

		// Preload the first eight highpass u chroma coefficients
		bg_high1_epi16 = _mm_load_si128((__m128i *)&bg_highpass_ptr[0]);

		// Preload the first eight lowpass v chroma coefficients
		rg_low1_epi16 = _mm_load_si128((__m128i *)&rg_lowpass_ptr[0]);

		// Preload the first eight highpass v chroma coefficients
 		rg_high1_epi16 = _mm_load_si128((__m128i *)&rg_highpass_ptr[0]);


		// The reconstruction filters use pixels starting at the first column
		for (; column < post_column; column += column_step)
		{
			__m128i g1_output_epi16;
			__m128i g2_output_epi16;
			__m128i r1_output_epi16;
			__m128i r2_output_epi16;
			__m128i b1_output_epi16;
			__m128i b2_output_epi16;

			__m128i gg1_output_epi16;
			__m128i gg2_output_epi16;
			__m128i rg1_output_epi16;
			__m128i rg2_output_epi16;
			__m128i bg1_output_epi16;
			__m128i bg2_output_epi16;

			//__m128i y1_output_epi16;
			//__m128i y2_output_epi16;
			//__m128i u1_output_epi16;
			//__m128i u2_output_epi16;
			//__m128i v1_output_epi16;
			//__m128i v2_output_epi16;

			//__m128i urg_epi16;
			//__m128i yuv1_epi16;
			//__m128i yuv2_epi16;
			//__m128i yuv1_epi8;
			//__m128i yuv2_epi8;
			//__m128i yuv3_epi8;
			//__m128i yuv4_epi8;

			__m128i even_epi16;		// Result of convolution with even filter
			__m128i odd_epi16;		// Result of convolution with odd filter
			__m128i temp_epi16;
			//__m128i temp_epi32;
			//__m128i tempB_epi32;
			//__m128i rgb_epi32;
			__m128i zero_epi128;

			__m128i out_epi16;		// Reconstructed data
			//__m128i mask_epi16;
			//__m128i lsb_epi16;
			//__m128i sign_epi16;
			//__m128i high_epi16;

			__m128i low1_epi16;
			__m128i low2_epi16;
			__m128i high1_epi16;
			__m128i high2_epi16;

			//DAN031304 -- correct inverse filter
			__m128i half_epi16 = _mm_set1_epi16(4);
			__m128i offset_epi16 = _mm_set1_epi16(2048);

			uint32_t temp;		// Temporary register for last two values


			/***** Compute the first eight luma output values *****/

			// Preload the second eight lowpass coefficients
			gg_low2_epi16 = _mm_load_si128((__m128i *)&gg_lowpass_ptr[column + 8]);

			// Preload the second eight highpass coefficients
			gg_high2_epi16 = _mm_load_si128((__m128i *)&gg_highpass_ptr[column + 8]);

			// Move the current set of coefficients to working registers
			low1_epi16 = gg_low1_epi16;
			high1_epi16 = gg_high1_epi16;

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift the highpass correction by one column
			high1_epi16 = _mm_srli_si128(high1_epi16, 1*2);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);


			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, gg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, gg_odd_value, 1);

			// Save the eight luma values for packing later
			gg1_output_epi16 = out_epi16;

			// Save the remaining two output values
			gg_even_value = (short)temp;
			gg_odd_value = (short)(temp >> 16);


			/***** Compute the second eight luma output values *****/

			// Move the next set of coefficients to working registers
			low2_epi16 = gg_low2_epi16;
			high2_epi16 = gg_high2_epi16;

			// Shift in the new pixels for the next stage of the loop
			low1_epi16 = _mm_srli_si128(low1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(low2_epi16, 4*2);
			low1_epi16 = _mm_or_si128(low1_epi16, temp_epi16);

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift in the next four highpass coefficients
			high1_epi16 = _mm_srli_si128(high1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(high2_epi16, 3*2);
			high1_epi16 = _mm_or_si128(high1_epi16, temp_epi16);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, gg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, gg_odd_value, 1);

			// Save the eight luma values for packing later
			gg2_output_epi16 = out_epi16;

			// Save the remaining two output values
			gg_even_value = (short)temp;
			gg_odd_value = (short)(temp >> 16);

			// The second eight lowpass coefficients are used later in the loop
			gg_low1_epi16 = gg_low2_epi16;

			// The second eight highpass coefficients are used later in the loop
			gg_high1_epi16 = gg_high2_epi16;


			/***** Compute the first eight u chroma output values *****/

			// Preload the second eight lowpass coefficients
			bg_low2_epi16 = _mm_load_si128((__m128i *)&bg_lowpass_ptr[column + 8]);

			// Preload the second eight highpass coefficients
			bg_high2_epi16 = _mm_load_si128((__m128i *)&bg_highpass_ptr[column + 8]);

			// Move the current set of coefficients to working registers
			low1_epi16 = bg_low1_epi16;
			high1_epi16 = bg_high1_epi16;

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift the highpass correction by one column
			high1_epi16 = _mm_srli_si128(high1_epi16, 1*2);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, bg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, bg_odd_value, 1);

			// Save the eight u chroma values for packing later
			bg1_output_epi16 = out_epi16;

			// Save the remaining two output values
			bg_even_value = (short)temp;
			bg_odd_value = (short)(temp >> 16);


			/***** Compute the second eight u chroma output values *****/

			// Move the next set of coefficients to working registers
			low2_epi16 = bg_low2_epi16;
			high2_epi16 = bg_high2_epi16;

			// Shift in the new pixels for the next stage of the loop
			low1_epi16 = _mm_srli_si128(low1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(low2_epi16, 4*2);
			low1_epi16 = _mm_or_si128(low1_epi16, temp_epi16);

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift in the next four highpass coefficients
			high1_epi16 = _mm_srli_si128(high1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(high2_epi16, 3*2);
			high1_epi16 = _mm_or_si128(high1_epi16, temp_epi16);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, bg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, bg_odd_value, 1);

			// Save the eight u chroma values for packing later
			bg2_output_epi16 = out_epi16;

			// Save the remaining two output values
			bg_even_value = (short)temp;
			bg_odd_value = (short)(temp >> 16);

			// The second eight lowpass coefficients are the current values in the next iteration
			bg_low1_epi16 = bg_low2_epi16;

			// The second eight highpass coefficients are the current values in the next iteration
			bg_high1_epi16 = bg_high2_epi16;



			/***** Compute the first eight v chroma output values *****/

			// Preload the second eight lowpass coefficients
			rg_low2_epi16 = _mm_load_si128((__m128i *)&rg_lowpass_ptr[column + 8]);

			// Preload the second eight highpass coefficients
			rg_high2_epi16 = _mm_load_si128((__m128i *)&rg_highpass_ptr[column + 8]);

			// Move the current set of coefficients to working registers
			low1_epi16 = rg_low1_epi16;
			high1_epi16 = rg_high1_epi16;

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift the highpass correction by one column
			high1_epi16 = _mm_srli_si128(high1_epi16, 1*2);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, rg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, rg_odd_value, 1);

			// Save the eight u chroma values for packing later
			rg1_output_epi16 = out_epi16;

			// Save the remaining two output values
			rg_even_value = (short)temp;
			rg_odd_value = (short)(temp >> 16);


			/***** Compute the second eight v chroma output values *****/

			// Move the next set of coefficients to working registers
			low2_epi16 = rg_low2_epi16;
			high2_epi16 = rg_high2_epi16;

			// Shift in the new pixels for the next stage of the loop
			low1_epi16 = _mm_srli_si128(low1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(low2_epi16, 4*2);
			low1_epi16 = _mm_or_si128(low1_epi16, temp_epi16);

			// Apply the even reconstruction filter to the lowpass band
			even_epi16 = low1_epi16;
			temp_epi16 = _mm_srli_si128(even_epi16, 2*2);
			even_epi16 = _mm_subs_epi16(even_epi16, temp_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, half_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			even_epi16 = _mm_adds_epi16(even_epi16, temp_epi16);

			// Shift in the next four highpass coefficients
			high1_epi16 = _mm_srli_si128(high1_epi16, 4*2);
			temp_epi16 = _mm_slli_si128(high2_epi16, 3*2);
			high1_epi16 = _mm_or_si128(high1_epi16, temp_epi16);

			// Add the highpass correction and divide by two
			even_epi16 = _mm_adds_epi16(even_epi16, offset_epi16);
			even_epi16 = _mm_adds_epi16(even_epi16, high1_epi16);
			even_epi16 = _mm_subs_epu16(even_epi16, offset_epi16);
			even_epi16 = _mm_srai_epi16(even_epi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
			odd_epi16 = _mm_srli_si128(low1_epi16, 2*2);
			temp_epi16 = low1_epi16;
			odd_epi16 = _mm_subs_epi16(odd_epi16, temp_epi16);
			odd_epi16 = _mm_adds_epi16(odd_epi16, half_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 3);
			temp_epi16 = _mm_srli_si128(low1_epi16, 1*2);
			odd_epi16 = _mm_adds_epi16(odd_epi16, temp_epi16);

			// Subtract the highpass correction and divide by two
			odd_epi16 = _mm_adds_epi16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_subs_epi16(odd_epi16, high1_epi16);
			odd_epi16 = _mm_subs_epu16(odd_epi16, offset_epi16);
			odd_epi16 = _mm_srai_epi16(odd_epi16, 1);

			// Interleave the four even and four odd results
			out_epi16 = _mm_unpacklo_epi16(even_epi16, odd_epi16);

			// Reduce the precision to eight bits
			//out_epi16 = _mm_srli_epi16(out_epi16, descale_shift);

			// Combine the new output values with the two values from the previous phase
			out_epi16 = _mm_shuffle_epi32(out_epi16, _MM_SHUFFLE(2, 1, 0, 3));
			temp = _mm_cvtsi128_si32(out_epi16);
			out_epi16 = _mm_insert_epi16(out_epi16, rg_even_value, 0);
			out_epi16 = _mm_insert_epi16(out_epi16, rg_odd_value, 1);

			// Save the eight u chroma values for packing later
			rg2_output_epi16 = out_epi16;

			// Save the remaining two output values
			rg_even_value = (short)temp;
			rg_odd_value = (short)(temp >> 16);

			// The second eight lowpass coefficients are the current values in the next iteration
			rg_low1_epi16 = rg_low2_epi16;

			// The second eight highpass coefficients are the current values in the next iteration
			rg_high1_epi16 = rg_high2_epi16;












			//r_output_epi16  = ((rg_output_epi16 - 32768)<<1)+gg_output_epi16
			//r_output_epi16  = ((rg_output_epi16>>3 - 32768>>3))+gg_output_epi16>>4


			g1_output_epi16 = gg1_output_epi16;

			r1_output_epi16 = rg1_output_epi16;

			b1_output_epi16 = bg1_output_epi16;

			 r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, limiterRGB);
			 r1_output_epi16 = _mm_subs_epu16(r1_output_epi16, limiterRGB);

			 g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, limiterRGB);
			 g1_output_epi16 = _mm_subs_epu16(g1_output_epi16, limiterRGB);

			 b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, limiterRGB);
			 b1_output_epi16 = _mm_subs_epu16(b1_output_epi16, limiterRGB);

			r1_output_epi16 = _mm_slli_epi16(r1_output_epi16,16-precision);
			g1_output_epi16 = _mm_slli_epi16(g1_output_epi16,16-precision);
			b1_output_epi16 = _mm_slli_epi16(b1_output_epi16,16-precision);

			_mm_store_si128(scanlineptr++, r1_output_epi16);
			_mm_store_si128(scanlineptr++, g1_output_epi16);
			_mm_store_si128(scanlineptr++, b1_output_epi16);


			zero_epi128 = _mm_setzero_si128();


			g2_output_epi16 = gg2_output_epi16;

			r2_output_epi16 = rg2_output_epi16;

			b2_output_epi16 = bg2_output_epi16;



			 r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, limiterRGB);
			 r2_output_epi16 = _mm_subs_epu16(r2_output_epi16, limiterRGB);

			 g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, limiterRGB);
			 g2_output_epi16 = _mm_subs_epu16(g2_output_epi16, limiterRGB);

			 b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, limiterRGB);
			 b2_output_epi16 = _mm_subs_epu16(b2_output_epi16, limiterRGB);

			r2_output_epi16 = _mm_slli_epi16(r2_output_epi16,16-precision);
			g2_output_epi16 = _mm_slli_epi16(g2_output_epi16,16-precision);
			b2_output_epi16 = _mm_slli_epi16(b2_output_epi16,16-precision);

			_mm_store_si128(scanlineptr++, r2_output_epi16);
			_mm_store_si128(scanlineptr++, g2_output_epi16);
			_mm_store_si128(scanlineptr++, b2_output_epi16);

		}

		// Should have exited the loop with the column equal to the post processing column
	//	assert(column == post_column);

		colptr = (uint8_t *)outptr;

		sptr = (unsigned short *)scanlineptr;

//////////////////////////////////////////// *******************************************************************************************************************
//TODO: Non-SSE code not upgraded for Bayer. *******************************************************************************************************************
//////////////////////////////////////////// *******************************************************************************************************************
///
		////
		////  Non SSE2 code here
		////

		// Advance to the next row of coefficients in each channel
		gg_lowpass_ptr += lowpass_pitch[0];
		bg_lowpass_ptr += lowpass_pitch[1];
		rg_lowpass_ptr += lowpass_pitch[2];
		gg_highpass_ptr += highpass_pitch[0];
		bg_highpass_ptr += highpass_pitch[1];
		rg_highpass_ptr += highpass_pitch[2];
	}

	{
		int flags = ACTIVEMETADATA_SRC_8PIXEL_PLANAR;
		int whitebitdepth = 16;
		unsigned char *outA8, *outB8;
		int pitch;

		outA8 = (unsigned char *)output;
		output += output_pitch;
		outB8 = (unsigned char *)output;
		pitch = (int)PTR_DIFF(outB8, outA8);

		//TODO: Get the scanline number
		sptr2 = sptraligned;
		if(decoder->apply_color_active_metadata)
			sptr2 = ApplyActiveMetaData(decoder, width*2, height, -1,
				(uint32_t *)sptraligned, (uint32_t *)scanline2,
				format, &whitebitdepth, &flags);

		ConvertLinesToOutput(decoder, width*2, height, 0, sptr2, outA8, pitch,
			format, whitebitdepth, flags);
	}
}


/* ---- Convert4444LinesToOutput_sse2 ---- */
void Convert4444LinesToOutput_sse2(DECODER *decoder, int width, int height, int linenum,
						    unsigned short *src, uint8_t *output, int pitch,
							int format, int whitepoint, int flags)
{
	//
	//	colorformatdone: TRUE = 3D LUT was used for color space conversion.  Only
	//								applies to YUV output formats
	//	planar: TRUE = row planar (YU16 for YUV)
	int x,lines;
	unsigned short *sptr = src;
	short *signed_sptr = (short *)src;
	//int white = (1<<whitepoint)-1;
	int dnshiftto8bit = whitepoint-8;
	//int dnshiftto10bit = whitepoint-10;
	//int upshiftto16bit = 16-whitepoint;
	int dnshiftto13bit = whitepoint-13;
	int saturate = ((whitepoint < 16) && !(flags & ACTIVEMETADATA_PRESATURATED));
	int colorformatdone = (flags & ACTIVEMETADATA_COLORFORMATDONE);
	uint8_t *outA8 = output;
	int colorspace = decoder->frame.colorspace;
	int y_rmult,u_rmult,v_rmult;
	int y_gmult,u_gmult,v_gmult;
	int y_bmult,u_bmult,v_bmult;
	float rgb2yuv[3][4];
	int rgb2yuv_i[3][4];
	int yoffset = 16;
	int cg2vs = 0;
	int mixdown = 0;
	int colorAr;
	int colorAg;
	int colorAb;
	int colorBr;
	int colorBg;
	int colorBb;
	int mixdownRes = 32;

	if(decoder->useAlphaMixDown[0] && decoder->use_local_buffer == 0)
	{
		mixdown = 1;

		colorAr = (decoder->useAlphaMixDown[0]>>24) & 0xff;
		colorAg = (decoder->useAlphaMixDown[0]>>16) & 0xff;
		colorAb = (decoder->useAlphaMixDown[0]>>8) & 0xff;
		colorBr = (decoder->useAlphaMixDown[1]>>24) & 0xff;
		colorBg = (decoder->useAlphaMixDown[1]>>16) & 0xff;
		colorBb = (decoder->useAlphaMixDown[1]>>8) & 0xff;

		switch(decoder->frame.resolution)
		{
		case DECODED_RESOLUTION_FULL:
		case DECODED_RESOLUTION_FULL_DEBAYER:
			mixdownRes = 32;
			break;
		case DECODED_RESOLUTION_HALF:
		case DECODED_RESOLUTION_HALF_NODEBAYER:
		case DECODED_RESOLUTION_HALF_HORIZONTAL_DEBAYER:
		case DECODED_RESOLUTION_HALF_HORIZONTAL:
		case DECODED_RESOLUTION_HALF_VERTICAL:
			mixdownRes = 16;
			break;
		case DECODED_RESOLUTION_QUARTER:
		case DECODED_RESOLUTION_LOWPASS_ONLY:
		case DECODED_RESOLUTION_QUARTER_NODEBAYER_SCALED:
			mixdownRes = 8;
			break;
		}
	}

	if(decoder->frame.alpha_Companded == 0)
	{
		unsigned short *sptr = src;
		short *signed_sptr = (short *)src;
		__m128i limiterRGB12 = _mm_set1_epi16(0x7fff - 0x0fff);

		if(whitepoint==13)
		{
			for(lines=0; lines<height; lines++)
			{
				if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
				{
					for(x=0; x<width; x+=8)
					{
						__m128i a_epi16 = _mm_load_si128((__m128i *)&signed_sptr[24]); //13-bit

						a_epi16 = _mm_srai_epi16(a_epi16, 1);  //12-bit
						a_epi16 = _mm_adds_epi16(a_epi16, limiterRGB12);
						a_epi16 = _mm_subs_epu16(a_epi16, limiterRGB12);
						a_epi16 = _mm_subs_epu16(a_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
						a_epi16 = _mm_slli_epi16(a_epi16, 3);  //15-bit
						a_epi16 = _mm_mulhi_epi16(a_epi16, _mm_set1_epi16(alphacompandGain));
						a_epi16 = _mm_adds_epi16(a_epi16, limiterRGB12); //12-bit limit
						a_epi16 = _mm_subs_epu16(a_epi16, limiterRGB12);
						a_epi16 = _mm_slli_epi16(a_epi16, 1);  //13-bit

						_mm_store_si128((__m128i *)&signed_sptr[24], a_epi16);

/*
						int xx;
						for(xx=0;xx<8; xx++)
						{
							int ai;
							ai = signed_sptr[24]>>1; //12-bit

							ai -= alphacompandDCoffset;
							ai <<= 3; //15-bit
							ai *= alphacompandGain;
							ai >>= 15; //13-bit
							
							if(ai>8191) ai=8191; if(ai<0) ai=0;

							signed_sptr[24] = ai;			
							signed_sptr++;
						}*/

						signed_sptr += 24;
					}
				}
				else if(flags & ACTIVEMETADATA_PLANAR)
				{
					int width8 = (width >> 3) * 8;
					
					if((width*3) & ~15) // non-aligned memory access
						width8 = 0;

					x=0;
					for(; x<width8; x+=8)
					{
						__m128i a_epi16 = _mm_load_si128((__m128i *)&signed_sptr[width*3]); //13-bit
						
						a_epi16 = _mm_srai_epi16(a_epi16, 1);  //12-bit
						a_epi16 = _mm_adds_epi16(a_epi16, limiterRGB12);
						a_epi16 = _mm_subs_epu16(a_epi16, limiterRGB12);
						a_epi16 = _mm_subs_epu16(a_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
						a_epi16 = _mm_slli_epi16(a_epi16, 3);  //15-bit
						a_epi16 = _mm_mulhi_epi16(a_epi16, _mm_set1_epi16(alphacompandGain));
						a_epi16 = _mm_adds_epi16(a_epi16, limiterRGB12); //12-bit limit
						a_epi16 = _mm_subs_epu16(a_epi16, limiterRGB12);
						a_epi16 = _mm_slli_epi16(a_epi16, 1);  //13-bit

						_mm_store_si128((__m128i *)&signed_sptr[width*3], a_epi16);

						signed_sptr+=8;
					}

					for(;x<width; x++)
					{
						int ai;
						ai = signed_sptr[width*3] >> 1; //12-bit
							
						ai -= alphacompandDCoffset;
						ai <<= 3; //15-bit
						ai *= alphacompandGain;
						ai >>= 15; //13-bit
						
						if(ai>8191) ai=8191; if(ai<0) ai=0;

						signed_sptr[width*3] = ai;
						signed_sptr++;
					}
				}
				else
				{
					for(x=0; x<width; x++)
					{
						int ai = signed_sptr[3]>>1; //12-bit

						ai -= alphacompandDCoffset;
						ai <<= 3; //15-bit
						ai *= alphacompandGain;
						ai >>= 15; //13-bit
						
						if(ai>8191) ai=8191; if(ai<0) ai=0;

						signed_sptr[3] = ai;
						signed_sptr+=4;
					}
				}
			}
		}
		else //16-bit unsigned
		{
			for(lines=0; lines<height; lines++)
			{
				if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
				{
					for(x=0; x<width; x+=8)
					{
						__m128i a_epi16 = _mm_load_si128((__m128i *)&sptr[24]); //16-bit

						a_epi16 = _mm_srli_epi16(a_epi16, 4);  //12-bit
						a_epi16 = _mm_subs_epu16(a_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
						a_epi16 = _mm_slli_epi16(a_epi16, 3);  //15-bit
						a_epi16 = _mm_mulhi_epi16(a_epi16, _mm_set1_epi16(alphacompandGain));
						a_epi16 = _mm_adds_epi16(a_epi16, limiterRGB12); //12-bit limit
						a_epi16 = _mm_subs_epu16(a_epi16, limiterRGB12);
						a_epi16 = _mm_slli_epi16(a_epi16, 4);  //16-bit

						_mm_store_si128((__m128i *)&sptr[24], a_epi16);

						/*
						int xx;
						for(xx=0;xx<8; xx++)
						{
							int ai;
							ai = sptr[24]>>1; //12-bit

							ai -= alphacompandDCoffset;
							ai <<= 3; //15-bit
							ai *= alphacompandGain;
							ai >>= 15; //13-bit
							
							if(ai>8191) ai=8191; if(ai<0) ai=0;

							sptr[24] = ai;			
							sptr++;

						}
						*/

						sptr += 24;
					}
				}
				else if(flags & ACTIVEMETADATA_PLANAR)
				{
					int width8 = (width >> 3) * 8;

					if((width*3) & ~15) // non-aligned memory access
						width8 = 0;


					x=0;
					for(; x<width8; x+=8)
					{
						__m128i a_epi16 = _mm_load_si128((__m128i *)&sptr[width*3]); //16-bit
						
						a_epi16 = _mm_srli_epi16(a_epi16, 4);  //12-bit
						a_epi16 = _mm_subs_epu16(a_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
						a_epi16 = _mm_slli_epi16(a_epi16, 3);  //15-bit
						a_epi16 = _mm_mulhi_epi16(a_epi16, _mm_set1_epi16(alphacompandGain));
						a_epi16 = _mm_adds_epi16(a_epi16, limiterRGB12); //12-bit limit
						a_epi16 = _mm_subs_epu16(a_epi16, limiterRGB12);
						a_epi16 = _mm_slli_epi16(a_epi16, 4);  //16-bit

						_mm_store_si128((__m128i *)&sptr[width*3], a_epi16);

						sptr+=8;
					}

					for(;x<width; x++)
					{
						int ai;
						ai = sptr[width*3] >> 4; //12-bit
							
						ai -= alphacompandDCoffset;
						ai <<= 3; //15-bit
						ai *= alphacompandGain;
						ai >>= 12; //16-bit
						
						if(ai>65535) ai=65535; if(ai<0) ai=0;

						sptr[width*3] = ai;
						sptr++;
					}
				}
				else
				{
					for(x=0; x<width; x++)
					{
						int ai = sptr[3]>>4; //12-bit

						ai -= alphacompandDCoffset;
						ai <<= 3; //15-bit
						ai *= alphacompandGain;
						ai >>= 12; //16-bit
						
						if(ai>65535) ai=65535; if(ai<0) ai=0;

						sptr[3] = ai;
						sptr+=4;
					}
				}
			}
		}
	}


	if(!colorformatdone && LUTYUV(format))
	{
		switch(colorspace & COLORSPACE_MASK)
		{
		case COLOR_SPACE_CG_601:
			if(whitepoint == 16 || decoder->broadcastLimit)
			{
				memcpy(rgb2yuv, rgb2yuv601, 12*sizeof(float));
			}
			else
			{
				cg2vs = 1;
				memcpy(rgb2yuv, rgb2yuvVS601, 12*sizeof(float));
			}
			break;
		default: assert(0);
		case COLOR_SPACE_CG_709:			
			if(whitepoint == 16 || decoder->broadcastLimit)
			{
				memcpy(rgb2yuv, rgb2yuv709, 12*sizeof(float));
			}
			else
			{
				cg2vs = 1;
				memcpy(rgb2yuv, rgb2yuvVS709, 12*sizeof(float));
			}
			break;
		case COLOR_SPACE_VS_601:
			memcpy(rgb2yuv, rgb2yuvVS601, 12*sizeof(float));
			break;
		case COLOR_SPACE_VS_709:
			memcpy(rgb2yuv, rgb2yuvVS709, 12*sizeof(float));
			break;
		}
		y_rmult = rgb2yuv_i[0][0] = (int)(rgb2yuv[0][0] * 32768.0f);
		y_gmult = rgb2yuv_i[0][1] = (int)(rgb2yuv[0][1] * 32768.0f);
		y_bmult = rgb2yuv_i[0][2] = (int)(rgb2yuv[0][2] * 32768.0f);
		u_rmult = rgb2yuv_i[1][0] = (int)(rgb2yuv[1][0] * 32768.0f);
		u_gmult = rgb2yuv_i[1][1] = (int)(rgb2yuv[1][1] * 32768.0f);
		u_bmult = rgb2yuv_i[1][2] = (int)(rgb2yuv[1][2] * 32768.0f);
		v_rmult = rgb2yuv_i[2][0] = (int)(rgb2yuv[2][0] * 32768.0f);
		v_gmult = rgb2yuv_i[2][1] = (int)(rgb2yuv[2][1] * 32768.0f);
		v_bmult = rgb2yuv_i[2][2] = (int)(rgb2yuv[2][2] * 32768.0f);

		if(rgb2yuv[0][3] == 0.0)
			yoffset = 0;
	}



	switch(format & 0x7ffffff)
	{
		case COLOR_FORMAT_RGB32:
			if(saturate && whitepoint<16)
			{
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								int ri,gi,bi,ai;
								ri = signed_sptr[0]>>dnshiftto8bit;
								gi = signed_sptr[8]>>dnshiftto8bit;
								bi = signed_sptr[16]>>dnshiftto8bit;
								ai = signed_sptr[24]>>dnshiftto8bit;
								signed_sptr++;

								if(ri>255) ri=255; if(ri<0) ri=0;
								if(gi>255) gi=255; if(gi<0) gi=0;
								if(bi>255) bi=255; if(bi<0) bi=0;
								if(ai>255) ai=255; if(ai<0) ai=0;

								if(mixdown)
								{
									int xx,yy;
									xx = x / mixdownRes;
									yy = linenum / mixdownRes;
									if((xx+yy) & 1)
									{
										ri = (colorAr * (256 - ai) +  ri * ai) >> 8;
										gi = (colorAg * (256 - ai) +  gi * ai) >> 8;
										bi = (colorAb * (256 - ai) +  bi * ai) >> 8;
									}
									else
									{
										ri = (colorBr * (256 - ai) +  ri * ai) >> 8;
										gi = (colorBg * (256 - ai) +  gi * ai) >> 8;
										bi = (colorBb * (256 - ai) +  bi * ai) >> 8;
									}
									ai = 0xff;
								}

								outA8[3] = ai;
								outA8[2] = ri;
								outA8[1] = gi;
								outA8[0] = bi;
								outA8+=4;
							}
							signed_sptr += 24;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							int ri,gi,bi,ai;
							ri = signed_sptr[0]>>dnshiftto8bit;
							gi = signed_sptr[width]>>dnshiftto8bit;
							bi = signed_sptr[width*2]>>dnshiftto8bit;
							ai = signed_sptr[width*3]>>dnshiftto8bit;
							signed_sptr++;

							if(ri>255) ri=255; if(ri<0) ri=0;
							if(gi>255) gi=255; if(gi<0) gi=0;
							if(bi>255) bi=255; if(bi<0) bi=0;
							if(ai>255) ai=255; if(ai<0) ai=0;

							if(mixdown)
							{
								int xx,yy;
								xx = x / mixdownRes;
								yy = linenum / mixdownRes;
								if((xx+yy) & 1)
								{
									ri = (colorAr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorAg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorAb * (256 - ai) +  bi * ai) >> 8;
								}		  
								else	  
								{		  
									ri = (colorBr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorBg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorBb * (256 - ai) +  bi * ai) >> 8;
								}
								ai = 0xff;
							}

							outA8[3] = ai;
							outA8[2] = ri;
							outA8[1] = gi;
							outA8[0] = bi;
							outA8+=4;
						}
					}
					else
					{
						for(x=0; x<width; x++)
						{
							int ri = signed_sptr[0]>>dnshiftto8bit;
							int gi = signed_sptr[1]>>dnshiftto8bit;
							int bi = signed_sptr[2]>>dnshiftto8bit;
							int ai = signed_sptr[3]>>dnshiftto8bit;
							signed_sptr+=4;

							if(ri>255) ri=255; if(ri<0) ri=0;
							if(gi>255) gi=255; if(gi<0) gi=0;
							if(bi>255) bi=255; if(bi<0) bi=0;
							if(ai>255) ai=255; if(ai<0) ai=0;

							if(mixdown)
							{
								int xx,yy;
								xx = x / mixdownRes;
								yy = linenum / mixdownRes;
								if((xx+yy) & 1)
								{
									ri = (colorAr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorAg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorAb * (256 - ai) +  bi * ai) >> 8;
								}		  
								else	  
								{		  
									ri = (colorBr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorBg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorBb * (256 - ai) +  bi * ai) >> 8;
								}
								ai = 0xff;
							}

							outA8[3] = ai;
							outA8[2] = ri;
							outA8[1] = gi;
							outA8[0] = bi;
							outA8+=4;
						}
					}
					output += pitch;
				}
			}
			else
			{
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								int ri,gi,bi,ai;
								ri = sptr[0]>>dnshiftto8bit;
								gi = sptr[8]>>dnshiftto8bit;
								bi = sptr[16]>>dnshiftto8bit;
								ai = sptr[24]>>dnshiftto8bit;
								sptr++;

								if(mixdown)
								{
									int xx,yy;
									xx = x / mixdownRes;
									yy = linenum / mixdownRes;
									if((xx+yy) & 1)
									{
										ri = (colorAr * (256 - ai) +  ri * ai) >> 8;
										gi = (colorAg * (256 - ai) +  gi * ai) >> 8;
										bi = (colorAb * (256 - ai) +  bi * ai) >> 8;
									}		  
									else	  
									{		  
										ri = (colorBr * (256 - ai) +  ri * ai) >> 8;
										gi = (colorBg * (256 - ai) +  gi * ai) >> 8;
										bi = (colorBb * (256 - ai) +  bi * ai) >> 8;
									}
									ai = 0xff;
								}

								outA8[3] = ai;
								outA8[2] = ri;
								outA8[1] = gi;
								outA8[0] = bi;
								outA8+=4;
							}
							sptr += 24;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							int ri,gi,bi,ai;
							ri = sptr[0]>>dnshiftto8bit;
							gi = sptr[width]>>dnshiftto8bit;
							bi = sptr[width*2]>>dnshiftto8bit;
							ai = sptr[width*3]>>dnshiftto8bit;
							sptr++;

							if(mixdown)
							{
								int xx,yy;
								xx = x / mixdownRes;
								yy = linenum / mixdownRes;
								if((xx+yy) & 1)
								{
									ri = (colorAr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorAg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorAb * (256 - ai) +  bi * ai) >> 8;
								}		  
								else	  
								{		  
									ri = (colorBr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorBg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorBb * (256 - ai) +  bi * ai) >> 8;
								}
								ai = 0xff;
							}

							outA8[3] = ai;
							outA8[2] = ri;
							outA8[1] = gi;
							outA8[0] = bi;
							outA8+=4;
						}
					}
					else
					{
						//int rounding = (1<<dnshiftto8bit)>>1;
						for(x=0; x<width; x++)
						{
							int ri,gi,bi,ai;
							ri = (sptr[0]/*+rounding*/)>>dnshiftto8bit;
							gi = (sptr[1]/*+rounding*/)>>dnshiftto8bit;
							bi = (sptr[2]/*+rounding*/)>>dnshiftto8bit;
							ai = (sptr[3]/*+rounding*/)>>dnshiftto8bit;

							if(mixdown)
							{
								int xx,yy;
								xx = x / mixdownRes;
								yy = linenum / mixdownRes;
								if((xx+yy) & 1)
								{
									ri = (colorAr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorAg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorAb * (256 - ai) +  bi * ai) >> 8;
								}		  
								else	  
								{		  
									ri = (colorBr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorBg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorBb * (256 - ai) +  bi * ai) >> 8;
								}
								ai = 0xff;
							}

							outA8[3] = ai;
							outA8[2] = ri;
							outA8[1] = gi;
							outA8[0] = bi;


							outA8+=4;
							sptr+=4;
						}
					}
					output += pitch;
				}
			}
			break;

		case COLOR_FORMAT_W13A: //TODO need own stuff
			if(whitepoint < 16)// assume white point is (1<13-1) && decoder->frame.white_point
			{
				//int totalpixel = width * 4;
				//int totalpixel8 = totalpixel & 0xfff8;
				short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (short *)outA8;

					x=0;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{

						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								outA16[0] = signed_sptr[0];
								outA16[1] = signed_sptr[8];
								outA16[2] = signed_sptr[16];
								outA16[3] = signed_sptr[24];
								signed_sptr++;
								outA16+=4;
							}
							signed_sptr += 24;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							outA16[0] = signed_sptr[0];
							outA16[1] = signed_sptr[width];
							outA16[2] = signed_sptr[width*2];
							outA16[3] = signed_sptr[width*3];
							signed_sptr++;
							outA16+=4;
						}
					}
					else
					{
						for(x=0;x<width; x++)
						{
							outA16[0] = *signed_sptr++;
							outA16[1] = *signed_sptr++;
							outA16[2] = *signed_sptr++;
							outA16[3] = *signed_sptr++;

							outA16+=4;
						}
					}
					output += pitch;
				}
			}
			else //if(whitepoint == 16)
			{
				//int totalpixel = width * 4;
				//int totalpixel8 = totalpixel & 0xfff8;
				short *outA16;
				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (short *)outA8;

					x=0;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{

						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								outA16[0] = sptr[0]>>dnshiftto13bit;
								outA16[1] = sptr[8]>>dnshiftto13bit;
								outA16[2] = sptr[16]>>dnshiftto13bit;
								outA16[3] = sptr[24]>>dnshiftto13bit;
								sptr++;
								outA16+=4;
							}
							sptr += 24;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						for(x=0; x<width; x++)
						{
							outA16[0] = sptr[0]>>dnshiftto13bit;
							outA16[1] = sptr[width]>>dnshiftto13bit;
							outA16[2] = sptr[width*2]>>dnshiftto13bit;
							outA16[3] = sptr[width*3]>>dnshiftto13bit;
							sptr++;
							outA16+=4;
						}
					}
					else
					{
						for(x=0;x<width*4; x+=4)
						{
							outA16[0] = sptr[x+0]>>dnshiftto13bit;
							outA16[1] = sptr[x+1]>>dnshiftto13bit;
							outA16[2] = sptr[x+2]>>dnshiftto13bit;
							outA16[3] = sptr[x+3]>>dnshiftto13bit;

							outA16+=4;
						}
					}
					output += pitch;
				}
			}
			break;

		case COLOR_FORMAT_B64A: //TODO SSe2
		case COLOR_FORMAT_RG64:
			if(whitepoint < 16)// assume white point is (1<13-1) && decoder->frame.white_point
			{
				//int totalpixel = width * 4;
				//int totalpixel8 = totalpixel & 0xfff8;
				unsigned short *outA16;
				int shift = 16 - whitepoint;
				int ri,gi,bi,ai;

				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (unsigned short *)outA8;

					x=0;
					if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
					{
						for(x=0; x<width; x+=8)
						{
							int xx;
							for(xx=0;xx<8; xx++)
							{
								ri = signed_sptr[0]<<shift;
								gi = signed_sptr[8]<<shift;
								bi = signed_sptr[16]<<shift;
								ai = signed_sptr[24]<<shift;
								
								if(mixdown)
								{
									int xx,yy;
									xx = x / mixdownRes;
									yy = linenum / mixdownRes;
									ai>>=8;
									if((xx+yy) & 1)
									{
										ri = (colorAr * (256 - ai) +  ri * ai) >> 8;
										gi = (colorAg * (256 - ai) +  gi * ai) >> 8;
										bi = (colorAb * (256 - ai) +  bi * ai) >> 8;
									}		  
									else	  
									{		  
										ri = (colorBr * (256 - ai) +  ri * ai) >> 8;
										gi = (colorBg * (256 - ai) +  gi * ai) >> 8;
										bi = (colorBb * (256 - ai) +  bi * ai) >> 8;
									}
									ai = 0xffff;
								}

								if(ri > 65535) ri=65535; if(ri<0) ri=0;
								if(gi > 65535) gi=65535; if(gi<0) gi=0;
								if(bi > 65535) bi=65535; if(bi<0) bi=0;
								if(ai > 65535) ai=65535; if(ai<0) ai=0;

								if(COLOR_FORMAT_B64A == format)
								{
									outA16[0] = ai;
									outA16[1] = ri;
									outA16[2] = gi;
									outA16[3] = bi;
								}
								else
								{
									outA16[0] = ri;
									outA16[1] = gi;
									outA16[2] = bi;
									outA16[3] = ai;
								}

								signed_sptr++;
								outA16+=4;
							}
							signed_sptr += 24;
						}
					}
					else if(flags & ACTIVEMETADATA_PLANAR)
					{
						int shift = whitepoint - decoder->frame.white_point;

						for(x=0; x<width; x++)
						{
							ri = signed_sptr[0]<<shift;
							gi = signed_sptr[width]<<shift;
							bi = signed_sptr[width*2]<<shift;
							ai = signed_sptr[width*3]<<shift;

							if(mixdown)
							{
								int xx,yy;
								xx = x / mixdownRes;
								yy = linenum / mixdownRes;
								ai>>=8;
								if((xx+yy) & 1)
								{
									ri = (colorAr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorAg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorAb * (256 - ai) +  bi * ai) >> 8;
								}		  
								else	  
								{		  
									ri = (colorBr * (256 - ai) +  ri * ai) >> 8;
									gi = (colorBg * (256 - ai) +  gi * ai) >> 8;
									bi = (colorBb * (256 - ai) +  bi * ai) >> 8;
								}
								ai = 0xffff;
							}
							
							if(ri > 65535) ri=65535; if(ri<0) ri=0;
							if(gi > 65535) gi=65535; if(gi<0) gi=0;
							if(bi > 65535) bi=65535; if(bi<0) bi=0;
							if(ai > 65535) ai=65535; if(ai<0) ai=0;

							if(COLOR_FORMAT_B64A == format)
							{
								outA16[0] = ai;
								outA16[1] = ri;
								outA16[2] = gi;
								outA16[3] = bi;
							}
							else
							{
								outA16[0] = ri;
								outA16[1] = gi;
								outA16[2] = bi;
								outA16[3] = ai;
							}

							signed_sptr++;
							outA16+=4;
						}
					}
					else
					{
						int shift = 16-whitepoint;

						if(mixdown || COLOR_FORMAT_B64A == format)
						{
							for(x=0; x<width; x++)
							{
								ri = signed_sptr[0]<<shift;
								gi = signed_sptr[1]<<shift;
								bi = signed_sptr[2]<<shift;
								ai = signed_sptr[3]<<shift;

								if(mixdown)
								{
									int xx,yy;
									xx = x / mixdownRes;
									yy = linenum / mixdownRes;
									ai>>=8;

									if((xx+yy) & 1)
									{
										ri = (colorAr * (256 - ai) +  ri * ai) >> 8;
										gi = (colorAg * (256 - ai) +  gi * ai) >> 8;
										bi = (colorAb * (256 - ai) +  bi * ai) >> 8;
									}		  
									else	  
									{		  
										ri = (colorBr * (256 - ai) +  ri * ai) >> 8;
										gi = (colorBg * (256 - ai) +  gi * ai) >> 8;
										bi = (colorBb * (256 - ai) +  bi * ai) >> 8;
									}
									ai = 0xffff;
								}
								
								if(ri > 65535) ri=65535; if(ri<0) ri=0;
								if(gi > 65535) gi=65535; if(gi<0) gi=0;
								if(bi > 65535) bi=65535; if(bi<0) bi=0;
								if(ai > 65535) ai=65535; if(ai<0) ai=0;

								if(COLOR_FORMAT_B64A == format)
								{
									outA16[0] = ai;
									outA16[1] = ri;
									outA16[2] = gi;
									outA16[3] = bi;
								}
								else
								{
									outA16[0] = ri;
									outA16[1] = gi;
									outA16[2] = bi;
									outA16[3] = ai;
								}						
								
								

								signed_sptr+=4;
								outA16+=4;
							}
						}
						else
						{
							__m128i limiterRGB13 = _mm_set1_epi16(0x7fff - 0x1fff);

							for(x=0;x<width; x+=2)
							{
								__m128i rgba_epi16 = _mm_load_si128((__m128i *)signed_sptr); //13-bit signed
							
								rgba_epi16 = _mm_adds_epi16(rgba_epi16, limiterRGB13); //13-bit limit
								rgba_epi16 = _mm_subs_epu16(rgba_epi16, limiterRGB13);
								rgba_epi16 = _mm_slli_epi16(rgba_epi16, 3);  //13-bit

								_mm_store_si128((__m128i *)outA16, rgba_epi16);

								signed_sptr+=8;
								outA16+=8;
							}
						}
					}
					output += pitch;
				}
			}
			else //if(whitepoint == 16)
			{
				//int totalpixel = width * 4;
				//int totalpixel8 = totalpixel & 0xfff8;
				unsigned short *outA16;

				for(lines=0; lines<height; lines++)
				{
					outA8 = output;
					outA16 = (unsigned short *)outA8;

					x=0;
					if(mixdown)
					{
						int ri,gi,bi,ai;

						if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
						{
							for(x=0; x<width; x+=8)
							{								
								int xx;
								for(xx=0;xx<8; xx++)
								{
									ri = sptr[0]>>8;
									gi = sptr[8]>>8;
									bi = sptr[16]>>8;
									ai = sptr[24]>>8;

									{
										int xx,yy;
										xx = x / mixdownRes;
										yy = linenum / mixdownRes;
										if((xx+yy) & 1)
										{
											ri = (colorAr * (256 - ai) +  ri * ai);
											gi = (colorAg * (256 - ai) +  gi * ai);
											bi = (colorAb * (256 - ai) +  bi * ai);
										}		  
										else	  
										{		  
											ri = (colorBr * (256 - ai) +  ri * ai);
											gi = (colorBg * (256 - ai) +  gi * ai);
											bi = (colorBb * (256 - ai) +  bi * ai);
										}
										ai = 0xffff;
									}

									if(COLOR_FORMAT_B64A == format)
									{
										outA16[0] = ai;
										outA16[1] = ri;
										outA16[2] = gi;
										outA16[3] = bi;
									}
									else
									{
										outA16[0] = ri;
										outA16[1] = gi;
										outA16[2] = bi;
										outA16[3] = ai;
									}			
									sptr++;
									outA16+=4;
								}
								sptr += 24;
							}
						}
						else if(flags & ACTIVEMETADATA_PLANAR)
						{
							for(x=0; x<width; x++)
							{
								ri = sptr[0]>>8;
								gi = sptr[width]>>8;
								bi = sptr[width*2]>>8;
								ai = sptr[width*3]>>8;
								{
									int xx,yy;
									xx = x / mixdownRes;
									yy = linenum / mixdownRes;
									if((xx+yy) & 1)
									{
										ri = (colorAr * (256 - ai) +  ri * ai);
										gi = (colorAg * (256 - ai) +  gi * ai);
										bi = (colorAb * (256 - ai) +  bi * ai);
									}		  
									else	  
									{		  
										ri = (colorBr * (256 - ai) +  ri * ai);
										gi = (colorBg * (256 - ai) +  gi * ai);
										bi = (colorBb * (256 - ai) +  bi * ai);
									}
									ai = 0xffff;
								}

								if(COLOR_FORMAT_B64A == format)
								{
									outA16[0] = ai;
									outA16[1] = ri;
									outA16[2] = gi;
									outA16[3] = bi;
								}
								else
								{
									outA16[0] = ri;
									outA16[1] = gi;
									outA16[2] = bi;
									outA16[3] = ai;
								}			
								sptr++;
								outA16+=4;
							}
						}
						else
						{
							for(x=0;x<width; x++)
							{
								ri = sptr[0]>>8;
								gi = sptr[1]>>8;
								bi = sptr[2]>>8;
								ai = sptr[3]>>8;

								{
									int xx,yy;
									xx = x / mixdownRes;
									yy = linenum / mixdownRes;
									if((xx+yy) & 1)
									{
										ri = (colorAr * (256 - ai) +  ri * ai);
										gi = (colorAg * (256 - ai) +  gi * ai);
										bi = (colorAb * (256 - ai) +  bi * ai);
									}		  
									else	  
									{		  
										ri = (colorBr * (256 - ai) +  ri * ai);
										gi = (colorBg * (256 - ai) +  gi * ai);
										bi = (colorBb * (256 - ai) +  bi * ai);
									}
									ai = 0xffff;
								}

								if(COLOR_FORMAT_B64A == format)
								{
									outA16[0] = ai;
									outA16[1] = ri;
									outA16[2] = gi;
									outA16[3] = bi;
								}
								else
								{
									outA16[0] = ri;
									outA16[1] = gi;
									outA16[2] = bi;
									outA16[3] = ai;
								}			

								sptr+=4;
								outA16+=4;
							}
						}
						output += pitch;
					}
					else
					{
						if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
						{
							for(x=0; x<width; x+=8)
							{
								int xx;
								for(xx=0;xx<8; xx++)
								{
									if(COLOR_FORMAT_B64A == format)
									{
										outA16[0] = sptr[24];
										outA16[1] = sptr[0];
										outA16[2] = sptr[8];
										outA16[3] = sptr[16];
									}
									else
									{
										outA16[0] = sptr[0];
										outA16[1] = sptr[8];
										outA16[2] = sptr[16];
										outA16[3] = sptr[24];
									}			
									sptr++;
									outA16+=4;
								}
								sptr += 24;
							}
						}
						else if(flags & ACTIVEMETADATA_PLANAR)
						{
							for(x=0; x<width; x++)
							{
								if(COLOR_FORMAT_B64A == format)
								{
									outA16[0] = sptr[width*3];
									outA16[1] = sptr[0];
									outA16[2] = sptr[width];
									outA16[3] = sptr[width*2];
								}
								else
								{
									outA16[0] = sptr[0];
									outA16[1] = sptr[width];
									outA16[2] = sptr[width*2];
									outA16[3] = sptr[width*3];
								}
								sptr++;
								outA16+=4;
							}
						}
						else
						{
							if(COLOR_FORMAT_B64A == format)
							{
								for(x=0; x<width; x++)
								{
									outA16[0] = sptr[3];
									outA16[1] = sptr[0];
									outA16[2] = sptr[1];
									outA16[3] = sptr[2];
									
									sptr+=4;
									outA16+=4;
								}
							}
							else
							{
								for(x=0;x<width; x+=2)
								{
									__m128i rgba_epi16 = _mm_load_si128((__m128i *)sptr); //13-bit signed
									_mm_store_si128((__m128i *)outA16, rgba_epi16);

									sptr+=8;
									outA16+=8;
								}
							}
						}
						output += pitch;
					}
				}
			}
			break;

		case COLOR_FORMAT_R408:
		case COLOR_FORMAT_V408:
			{
				//int lines,y, y2, u, v, r, g, b, r2, g2, b2;

				if(colorformatdone)
				{
					__m128i yyyyyyyy1;
					__m128i uuuuuuuu1;
					__m128i vvvvvvvv1;
					__m128i aaaaaaaa1;
					__m128i yyyyyyyy2;
					__m128i uuuuuuuu2;
					__m128i vvvvvvvv2;
					__m128i aaaaaaaa2;
					__m128i offsetR408_epi8 =  _mm_set1_epi8(16);
					__m128i y_epi8;
					__m128i u_epi8;
					__m128i v_epi8;
					__m128i a_epi8;
					//__m128i tttttttt;
					__m128i ditheryy =  _mm_set1_epi16(0);
					__m128i ditheruu =  _mm_set1_epi16(0);
					__m128i dithervv =  _mm_set1_epi16(0);


					for(lines=linenum; lines<linenum+height; lines++)
					{
						int width16 = (width>>4)<<4;
						__m128i *out_epi8 = (__m128i *)output;
						outA8 = output;

						if(lines & 1)
						{
							ditheryy = _mm_set_epi16( 2, 30,  6, 26, 10, 22, 14, 18); // 5 bits of dither
							ditheruu = _mm_set_epi16( 2, 30,  6, 26, 10, 22, 14, 18);
							dithervv = _mm_set_epi16(18, 14, 22, 10, 26,  6, 30,  2);
						}
						else
						{
							ditheryy = _mm_set_epi16(18, 14, 22, 10, 26,  6, 30,  2);
							ditheruu = _mm_set_epi16(18, 14, 22, 10, 26,  6, 30,  2);
							dithervv = _mm_set_epi16( 2, 30,  6, 26, 10, 22, 14, 18);
						}

						for(x=0; x<width16; x+=16)
						{
							if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
							{
								yyyyyyyy1 = _mm_loadu_si128((__m128i *)&sptr[0]);
								uuuuuuuu1 = _mm_loadu_si128((__m128i *)&sptr[8]);
								vvvvvvvv1 = _mm_loadu_si128((__m128i *)&sptr[16]);
								aaaaaaaa1 = _mm_loadu_si128((__m128i *)&sptr[24]);
								yyyyyyyy2 = _mm_loadu_si128((__m128i *)&sptr[32]);
								uuuuuuuu2 = _mm_loadu_si128((__m128i *)&sptr[40]);
								vvvvvvvv2 = _mm_loadu_si128((__m128i *)&sptr[48]);
								aaaaaaaa2 = _mm_loadu_si128((__m128i *)&sptr[56]);
								sptr+=64;
							}
							else if(flags & ACTIVEMETADATA_PLANAR)
							{
								yyyyyyyy1 = _mm_loadu_si128((__m128i *)&sptr[0]);
								uuuuuuuu1 = _mm_loadu_si128((__m128i *)&sptr[width]);
								vvvvvvvv1 = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								aaaaaaaa1 = _mm_loadu_si128((__m128i *)&sptr[width*3]);
								sptr+=8;
								yyyyyyyy2 = _mm_loadu_si128((__m128i *)&sptr[0]);
								uuuuuuuu2 = _mm_loadu_si128((__m128i *)&sptr[width]);
								vvvvvvvv2 = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								aaaaaaaa2 = _mm_loadu_si128((__m128i *)&sptr[width*3]);
								sptr+=8;
							}
							else
							{
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[0],  0);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[1],  0);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[2],  0);
								aaaaaaaa1 = _mm_insert_epi16(aaaaaaaa1, sptr[3],  0);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[4],  1);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[5],  1);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[6],  1);
								aaaaaaaa1 = _mm_insert_epi16(aaaaaaaa1, sptr[7],  1);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[8],  2);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[9],  2);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[10], 2);
								aaaaaaaa1 = _mm_insert_epi16(aaaaaaaa1, sptr[11], 2);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[12], 3);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[13], 3);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[14], 3);
								aaaaaaaa1 = _mm_insert_epi16(aaaaaaaa1, sptr[15], 3);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[16], 4);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[17], 4);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[18], 4);
								aaaaaaaa1 = _mm_insert_epi16(aaaaaaaa1, sptr[19], 4);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[20], 5);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[21], 5);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[22], 5);
								aaaaaaaa1 = _mm_insert_epi16(aaaaaaaa1, sptr[23], 5);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[24], 6);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[25], 6);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[26], 6);
								aaaaaaaa1 = _mm_insert_epi16(aaaaaaaa1, sptr[27], 6);
								yyyyyyyy1 = _mm_insert_epi16(yyyyyyyy1, sptr[28], 7);
								uuuuuuuu1 = _mm_insert_epi16(uuuuuuuu1, sptr[29], 7);
								vvvvvvvv1 = _mm_insert_epi16(vvvvvvvv1, sptr[30], 7);
								aaaaaaaa1 = _mm_insert_epi16(aaaaaaaa1, sptr[31], 7);
								sptr+=32;

								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[0],  0);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[1],  0);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[2],  0);
								aaaaaaaa2 = _mm_insert_epi16(aaaaaaaa2, sptr[3],  0);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[4],  1);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[5],  1);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[6],  1);
								aaaaaaaa2 = _mm_insert_epi16(aaaaaaaa2, sptr[7],  1);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[8],  2);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[9],  2);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[10], 2);
								aaaaaaaa2 = _mm_insert_epi16(aaaaaaaa2, sptr[11], 2);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[12], 3);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[13], 3);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[14], 3);
								aaaaaaaa2 = _mm_insert_epi16(aaaaaaaa2, sptr[15], 3);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[16], 4);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[17], 4);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[18], 4);
								aaaaaaaa2 = _mm_insert_epi16(aaaaaaaa2, sptr[19], 4);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[20], 5);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[21], 5);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[22], 5);
								aaaaaaaa2 = _mm_insert_epi16(aaaaaaaa2, sptr[23], 5);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[24], 6);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[25], 6);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[26], 6);
								aaaaaaaa2 = _mm_insert_epi16(aaaaaaaa2, sptr[27], 6);
								yyyyyyyy2 = _mm_insert_epi16(yyyyyyyy2, sptr[28], 7);
								uuuuuuuu2 = _mm_insert_epi16(uuuuuuuu2, sptr[29], 7);
								vvvvvvvv2 = _mm_insert_epi16(vvvvvvvv2, sptr[30], 7);
								aaaaaaaa2 = _mm_insert_epi16(aaaaaaaa2, sptr[31], 7);
								sptr+=32;
							}

							yyyyyyyy1 = _mm_srli_epi16(yyyyyyyy1, dnshiftto13bit);
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, ditheryy);
							yyyyyyyy1 = _mm_srai_epi16(yyyyyyyy1, 5);
							uuuuuuuu1 = _mm_srli_epi16(uuuuuuuu1, dnshiftto13bit);
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, ditheruu);
							uuuuuuuu1 = _mm_srai_epi16(uuuuuuuu1, 5);
							vvvvvvvv1 = _mm_srli_epi16(vvvvvvvv1, dnshiftto13bit);
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, dithervv);
							vvvvvvvv1 = _mm_srai_epi16(vvvvvvvv1, 5);
							aaaaaaaa1 = _mm_srli_epi16(aaaaaaaa1, dnshiftto13bit);
							aaaaaaaa1 = _mm_srai_epi16(aaaaaaaa1, 5);


							yyyyyyyy2 = _mm_srli_epi16(yyyyyyyy2, dnshiftto13bit);
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, ditheryy);
							yyyyyyyy2 = _mm_srai_epi16(yyyyyyyy2, 5);
							uuuuuuuu2 = _mm_srli_epi16(uuuuuuuu2, dnshiftto13bit);
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, ditheruu);
							uuuuuuuu2 = _mm_srai_epi16(uuuuuuuu2, 5);
							vvvvvvvv2 = _mm_srli_epi16(vvvvvvvv2, dnshiftto13bit);
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, dithervv);
							vvvvvvvv2 = _mm_srai_epi16(vvvvvvvv2, 5);
							aaaaaaaa2 = _mm_srli_epi16(aaaaaaaa2, dnshiftto13bit);
							aaaaaaaa2 = _mm_srai_epi16(aaaaaaaa2, 5);

							y_epi8 = _mm_packus_epi16(yyyyyyyy1, yyyyyyyy2); //pack to 8-bit
							u_epi8 = _mm_packus_epi16(uuuuuuuu1, uuuuuuuu2); //pack to 8-bit
							v_epi8 = _mm_packus_epi16(vvvvvvvv1, vvvvvvvv2); //pack to 8-bit
							a_epi8 = _mm_packus_epi16(aaaaaaaa1, aaaaaaaa2); //pack to 8-bit

							if(format == COLOR_FORMAT_V408) // UYVA
							{
								__m128i UY,VA,UYVA;

								UY = _mm_unpacklo_epi8(u_epi8, y_epi8);
								VA = _mm_unpacklo_epi8(v_epi8, a_epi8);
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UYVA = _mm_unpackhi_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UY = _mm_unpackhi_epi8(u_epi8, y_epi8);
								VA = _mm_unpackhi_epi8(v_epi8, a_epi8);
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UYVA = _mm_unpackhi_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);
							}
							else //r408 AYUV
							{
								__m128i AY,UV,AYUV;

								y_epi8 = _mm_subs_epu8(y_epi8, offsetR408_epi8);

								AY = _mm_unpacklo_epi8(a_epi8, y_epi8);
								UV = _mm_unpacklo_epi8(u_epi8, v_epi8);
								AYUV = _mm_unpacklo_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AYUV = _mm_unpackhi_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AY = _mm_unpackhi_epi8(a_epi8, y_epi8);
								UV = _mm_unpackhi_epi8(u_epi8, v_epi8);
								AYUV = _mm_unpacklo_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AYUV = _mm_unpackhi_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);
							}
						}

						//for(; x<width; x++) //TODO
						//{
						//}
						if(flags & ACTIVEMETADATA_PLANAR)
						{
							sptr += width*3;
						}
						output += pitch;
					}
				}
				else
				{
					//int lines,y, y2, u, v, r, g, b, r2, g2, b2;
					__m128i rrrrrrrr = _mm_set1_epi16(0);
					__m128i gggggggg = _mm_set1_epi16(0);
					__m128i bbbbbbbb = _mm_set1_epi16(0);
					__m128i aaaaaaaa = _mm_set1_epi16(0);
					__m128i yyyyyyyy1;
					__m128i uuuuuuuu1;
					__m128i vvvvvvvv1;
					__m128i aaaaaaaa1;
					__m128i yyyyyyyy2;
					__m128i uuuuuuuu2;
					__m128i vvvvvvvv2;
					__m128i aaaaaaaa2;
					__m128i offsetR408_epi8 =  _mm_set1_epi8(16);
					__m128i y_epi8;
					__m128i u_epi8;
					__m128i v_epi8;
					__m128i a_epi8;
					__m128i tttttttt;
					__m128i ditheryy =  _mm_set1_epi16(0);
					__m128i ditheruu =  _mm_set1_epi16(0);
					__m128i dithervv =  _mm_set1_epi16(0);

					__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-0x1fff);


					for(lines=linenum; lines<linenum+height; lines++)
					{
						__m128i *out_epi8 = (__m128i *)output;\
						int width16 = (width >> 4) << 4;
						outA8 = output;

						if(cg2vs)
						{
							ConvertCGRGBAtoVSRGBA((PIXEL *)sptr, width, whitepoint, flags);
						}

						if(lines & 1)
						{
							ditheryy = _mm_set_epi16( 1, 15,  3, 13,  5, 11,  7,  9); // 5 bits of dither
							ditheruu = _mm_set_epi16( 1, 15,  3, 13,  5, 11,  7,  9);
							dithervv = _mm_set_epi16( 9,  7, 11,  5, 13,  3, 15,  1);
						}
						else
						{
							ditheryy = _mm_set_epi16( 9,  7, 11,  5, 13,  3, 15,  1);
							ditheruu = _mm_set_epi16( 9,  7, 11,  5, 13,  3, 15,  1);
							dithervv = _mm_set_epi16( 1, 15,  3, 13,  5, 11,  7,  9);
						}

						for(x=0; x<width16; x+=16)
						{
							
							if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[8]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[16]);
								aaaaaaaa = _mm_loadu_si128((__m128i *)&sptr[24]);
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[32]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[40]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[48]);
								aaaaaaaa = _mm_loadu_si128((__m128i *)&sptr[56]);
								sptr+=64;
							}
							else if(flags & ACTIVEMETADATA_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[width]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								aaaaaaaa = _mm_loadu_si128((__m128i *)&sptr[width*3]);
								sptr+=8;
							}
							else
							{								
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[0],  0);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[1],  0);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[2],  0);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[3],  0);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[4],  1);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[5],  1);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[6],  1);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[7],  1);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[8],  2);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[9],  2);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[10], 2);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[11], 2);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[12], 3);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[13], 3);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[14], 3);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[15], 3);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[16], 4);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[17], 4);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[18], 4);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[19], 4);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[20], 5);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[21], 5);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[22], 5);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[23], 5);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[24], 6);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[25], 6);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[26], 6);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[27], 6);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[28], 7);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[29], 7);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[30], 7);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[31], 7);
								sptr+=32;
							}

							if(dnshiftto13bit < 0)
							{
								rrrrrrrr = _mm_slli_epi16(rrrrrrrr, -dnshiftto13bit);		//13-bit
								gggggggg = _mm_slli_epi16(gggggggg, -dnshiftto13bit);
								bbbbbbbb = _mm_slli_epi16(bbbbbbbb, -dnshiftto13bit);
								aaaaaaaa = _mm_slli_epi16(aaaaaaaa, -dnshiftto13bit);
							}
							else if(whitepoint == 16)
							{
								rrrrrrrr = _mm_srli_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srli_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srli_epi16(bbbbbbbb, dnshiftto13bit);
								aaaaaaaa = _mm_srli_epi16(aaaaaaaa, dnshiftto13bit);
							}
							else
							{
								rrrrrrrr = _mm_srai_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srai_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srai_epi16(bbbbbbbb, dnshiftto13bit);
								aaaaaaaa = _mm_srai_epi16(aaaaaaaa, dnshiftto13bit);
							}

							if(saturate)
							{
								rrrrrrrr = _mm_adds_epi16(rrrrrrrr, overflowprotectRGB_epi16);
								rrrrrrrr = _mm_subs_epu16(rrrrrrrr, overflowprotectRGB_epi16);

								gggggggg = _mm_adds_epi16(gggggggg, overflowprotectRGB_epi16);
								gggggggg = _mm_subs_epu16(gggggggg, overflowprotectRGB_epi16);

								bbbbbbbb = _mm_adds_epi16(bbbbbbbb, overflowprotectRGB_epi16);
								bbbbbbbb = _mm_subs_epu16(bbbbbbbb, overflowprotectRGB_epi16);

								aaaaaaaa = _mm_adds_epi16(aaaaaaaa, overflowprotectRGB_epi16);
								aaaaaaaa = _mm_subs_epu16(aaaaaaaa, overflowprotectRGB_epi16);
							}

							yyyyyyyy1 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(y_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(y_gmult));
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(y_bmult));
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, tttttttt);
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, ditheryy);
							yyyyyyyy1 = _mm_srai_epi16(yyyyyyyy1, 4);
							yyyyyyyy1 = _mm_adds_epi16(yyyyyyyy1, _mm_set1_epi16(yoffset));

							uuuuuuuu1 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(u_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(u_gmult));
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(u_bmult));
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, tttttttt);
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, ditheruu);
							uuuuuuuu1 = _mm_srai_epi16(uuuuuuuu1, 4);
							uuuuuuuu1 = _mm_adds_epi16(uuuuuuuu1, _mm_set1_epi16(128));

							vvvvvvvv1 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(v_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(v_gmult));
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(v_bmult));
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, tttttttt);
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, dithervv);
							vvvvvvvv1 = _mm_srai_epi16(vvvvvvvv1, 4);
							vvvvvvvv1 = _mm_adds_epi16(vvvvvvvv1, _mm_set1_epi16(128));

							aaaaaaaa1 = _mm_srai_epi16(aaaaaaaa, 5); // 8-bit


							if(flags & ACTIVEMETADATA_SRC_8PIXEL_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[8]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[16]);
								aaaaaaaa = _mm_loadu_si128((__m128i *)&sptr[24]);
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[32]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[40]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[48]);
								aaaaaaaa = _mm_loadu_si128((__m128i *)&sptr[56]);
								sptr+=64;
							}
							else if(flags & ACTIVEMETADATA_PLANAR)
							{
								rrrrrrrr = _mm_loadu_si128((__m128i *)&sptr[0]);
								gggggggg = _mm_loadu_si128((__m128i *)&sptr[width]);
								bbbbbbbb = _mm_loadu_si128((__m128i *)&sptr[width*2]);
								aaaaaaaa = _mm_loadu_si128((__m128i *)&sptr[width*3]);
								sptr+=8;
							}
							else
							{
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[0],  0);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[1],  0);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[2],  0);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[3],  0);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[4],  1);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[5],  1);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[6],  1);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[7],  1);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[8],  2);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[9],  2);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[10], 2);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[11], 2);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[12], 3);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[13], 3);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[14], 3);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[15], 3);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[16], 4);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[17], 4);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[18], 4);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[19], 4);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[20], 5);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[21], 5);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[22], 5);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[23], 5);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[24], 6);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[25], 6);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[26], 6);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[27], 6);
								rrrrrrrr = _mm_insert_epi16(rrrrrrrr, sptr[28], 7);
								gggggggg = _mm_insert_epi16(gggggggg, sptr[29], 7);
								bbbbbbbb = _mm_insert_epi16(bbbbbbbb, sptr[30], 7);
								aaaaaaaa = _mm_insert_epi16(aaaaaaaa, sptr[31], 7);
								sptr+=32;
							}

							if(dnshiftto13bit < 0)
							{
								rrrrrrrr = _mm_slli_epi16(rrrrrrrr, -dnshiftto13bit);		//13-bit
								gggggggg = _mm_slli_epi16(gggggggg, -dnshiftto13bit);
								bbbbbbbb = _mm_slli_epi16(bbbbbbbb, -dnshiftto13bit);
								aaaaaaaa = _mm_slli_epi16(aaaaaaaa, -dnshiftto13bit);
							}
							else if(whitepoint == 16)
							{
								rrrrrrrr = _mm_srli_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srli_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srli_epi16(bbbbbbbb, dnshiftto13bit);
								aaaaaaaa = _mm_srli_epi16(aaaaaaaa, dnshiftto13bit);
							}
							else
							{
								rrrrrrrr = _mm_srai_epi16(rrrrrrrr, dnshiftto13bit);		//13-bit
								gggggggg = _mm_srai_epi16(gggggggg, dnshiftto13bit);
								bbbbbbbb = _mm_srai_epi16(bbbbbbbb, dnshiftto13bit);
								aaaaaaaa = _mm_srai_epi16(aaaaaaaa, dnshiftto13bit);
							}

							if(saturate)
							{
								rrrrrrrr = _mm_adds_epi16(rrrrrrrr, overflowprotectRGB_epi16);
								rrrrrrrr = _mm_subs_epu16(rrrrrrrr, overflowprotectRGB_epi16);

								gggggggg = _mm_adds_epi16(gggggggg, overflowprotectRGB_epi16);
								gggggggg = _mm_subs_epu16(gggggggg, overflowprotectRGB_epi16);

								bbbbbbbb = _mm_adds_epi16(bbbbbbbb, overflowprotectRGB_epi16);
								bbbbbbbb = _mm_subs_epu16(bbbbbbbb, overflowprotectRGB_epi16);

								aaaaaaaa = _mm_adds_epi16(aaaaaaaa, overflowprotectRGB_epi16);
								aaaaaaaa = _mm_subs_epu16(aaaaaaaa, overflowprotectRGB_epi16);
							}

							yyyyyyyy2 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(y_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(y_gmult));
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(y_bmult));
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, tttttttt);
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, ditheryy);
							yyyyyyyy2 = _mm_srai_epi16(yyyyyyyy2, 4);
							yyyyyyyy2 = _mm_adds_epi16(yyyyyyyy2, _mm_set1_epi16(yoffset));

							uuuuuuuu2 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(u_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(u_gmult));
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(u_bmult));
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, tttttttt);
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, ditheruu);
							uuuuuuuu2 = _mm_srai_epi16(uuuuuuuu2, 4);
							uuuuuuuu2 = _mm_adds_epi16(uuuuuuuu2, _mm_set1_epi16(128));

							vvvvvvvv2 = _mm_mulhi_epi16(rrrrrrrr, _mm_set1_epi16(v_rmult)); //15 bit
							tttttttt = _mm_mulhi_epi16(gggggggg, _mm_set1_epi16(v_gmult));
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, tttttttt);
							tttttttt = _mm_mulhi_epi16(bbbbbbbb, _mm_set1_epi16(v_bmult));
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, tttttttt);
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, dithervv);
							vvvvvvvv2 = _mm_srai_epi16(vvvvvvvv2, 4);
							vvvvvvvv2 = _mm_adds_epi16(vvvvvvvv2, _mm_set1_epi16(128));
							
							aaaaaaaa2 = _mm_srai_epi16(aaaaaaaa, 5); // 8-bit



							y_epi8 = _mm_packus_epi16(yyyyyyyy1, yyyyyyyy2); //pack to 8-bit
							u_epi8 = _mm_packus_epi16(uuuuuuuu1, uuuuuuuu2); //pack to 8-bit
							v_epi8 = _mm_packus_epi16(vvvvvvvv1, vvvvvvvv2); //pack to 8-bit
							a_epi8 = _mm_packus_epi16(aaaaaaaa1, aaaaaaaa2); //pack to 8-bit

							if(format == COLOR_FORMAT_V408) // UYVA
							{
								__m128i UY,VA,UYVA;

								UY = _mm_unpacklo_epi8(u_epi8, y_epi8);
								VA = _mm_unpacklo_epi8(v_epi8, a_epi8);
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UYVA = _mm_unpackhi_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UY = _mm_unpackhi_epi8(u_epi8, y_epi8);
								VA = _mm_unpackhi_epi8(v_epi8, a_epi8);
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

								UYVA = _mm_unpackhi_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);
							}
							else //r408 AYUV
							{
								__m128i AY,UV,AYUV;

								y_epi8 = _mm_subs_epu8(y_epi8, offsetR408_epi8);

								AY = _mm_unpacklo_epi8(a_epi8, y_epi8);
								UV = _mm_unpacklo_epi8(u_epi8, v_epi8);
								AYUV = _mm_unpacklo_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AYUV = _mm_unpackhi_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AY = _mm_unpackhi_epi8(a_epi8, y_epi8);
								UV = _mm_unpackhi_epi8(u_epi8, v_epi8);
								AYUV = _mm_unpacklo_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);

								AYUV = _mm_unpackhi_epi16(AY, UV);
								_mm_storeu_si128(out_epi8++, AYUV);
							}
						}

						for(; x<width; x+=4)
						{
							//TODO not fill with black.
							if(format == COLOR_FORMAT_V408) // UYVA
							{
								__m128i UY,VA,UYVA;


								UY = _mm_unpacklo_epi8(_mm_set1_epi8(128), _mm_set1_epi8(16));
								VA = _mm_unpacklo_epi8(_mm_set1_epi8(128), _mm_set1_epi8(255));
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);

							}
							else //r408 AYUV
							{
								__m128i UY,VA,UYVA;

								UY = _mm_unpacklo_epi8(_mm_set1_epi8(128), _mm_set1_epi8(0));
								VA = _mm_unpacklo_epi8(_mm_set1_epi8(128), _mm_set1_epi8(255));
								UYVA = _mm_unpacklo_epi16(UY, VA);
								_mm_storeu_si128(out_epi8++, UYVA);
							}
						}

						if(flags & ACTIVEMETADATA_PLANAR)
						{
							sptr += width*3;
						}
						output += pitch;
					}
				}
			}
			break;

		default:
			assert(0);
			break;
	}
}

#endif /* CFHD_HAS_X86_SSE2 */
