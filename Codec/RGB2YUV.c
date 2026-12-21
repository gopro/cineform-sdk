/*! @file RGB2YUV.c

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
#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "cfhd_simd.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "RGB2YUV.h"

#define BITSUSED	13

/*
const int tweak_CG709[9] = {3,8,3,-3,0,1,1,-3,0};
const int tweak_VS709[9] = {4,3,4,2,-4,2,2,0,-3};
const int tweak_CG601[9] = {4,7,2,0,-2,3,4,-1,1};
const int tweak_VS601[9] = {3,5,3,3,-1,7,4,0,0};
*/
#define TWEAK_RGB2YUV	0
#define TWEAK_YUV2RGB	1

#if TWEAK_RGB2YUV // RGB to YUV 
#define COOEF	9
int tweak[COOEF] =         {0,0,0,0,0,0,0,0,0};
const int tweak_CG709[9] = {0,0,0,0,0,0,0,0,0};
const int tweak_VS709[9] = {0,0,0,0,0,0,0,0,0};
const int tweak_CG601[9] = {0,0,0,0,0,0,0,0,0};
const int tweak_VS601[9] = {0,0,0,0,0,0,0,0,0};
#endif

#if TWEAK_YUV2RGB // YUV to RGB
#define COOEF	8
int tweak[COOEF] =					{0,0,0,0,0,0,0,0};
const int tweakYUV2RGB_CG709[8] =	{-32,11,6,-17,-6,0,22,22};
const int tweakYUV2RGB_VS709[8] =	{-35,9,-8,-3,2,2,18,15};
const int tweakYUV2RGB_CG601[8] =	{-28,14,6,1,7,3,23,23};
const int tweakYUV2RGB_VS601[8] =	{-26,12,9,-8,1,-6,15,14};
#endif

#ifdef _WIN32
#include <windows.h>
#endif

/*
void LoadTweak()
{
	FILE *fp = fopen("c:/tweak.txt","r");
	char txt[128];
	//int j;
	int len = fread(txt,1,100,fp);
	fclose(fp);

	sscanf(txt,"%d,%d,%d,%d,%d,%d,%d,%d,%d",&tweak[0],&tweak[1],&tweak[2],&tweak[3],&tweak[4],&tweak[5],&tweak[6],&tweak[7],&tweak[8]);

	txt[len] = 0;
#ifdef _WIN32
	OutputDebugString(txt);
#endif
}
*/

void ChunkyRGB16toPlanarRGB16_scalar(unsigned short *in_rgb16, unsigned short *out_rgb16, int width)
{
	int x=0;
	int width8 = width & 0xfff8;
	unsigned short *sptr = in_rgb16;
	bool unaligned = ((uintptr_t)out_rgb16) & 0x0F;

	for(; x<width; x++)
	{
		out_rgb16[x] = in_rgb16[x*3+0];
		out_rgb16[x+width] = in_rgb16[x*3+1];
		out_rgb16[x+width*2] = in_rgb16[x*3+2];
	}
}

void ChunkyRGB16toPlanarRGB16(unsigned short *in_rgb16, unsigned short *out_rgb16, int width)
{
	g_cfhd_simd.chunky_rgb16to_planar_rgb16(in_rgb16, out_rgb16, width);
}


void ChunkyRGB8toPlanarRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	int x=0;
	int width8 = width & 0xfff8;
	unsigned char *bptr = in_rgb8;
	bool unaligned = ((uintptr_t)out_rgb16) & 0x0F;

	for(; x<width; x++)
	{
		out_rgb16[x] = in_rgb8[x*3+0]<<8;
		out_rgb16[x+width] = in_rgb8[x*3+1]<<8;
		out_rgb16[x+width*2] = in_rgb8[x*3+2]<<8;
	}
}

void ChunkyRGB8toPlanarRGB16(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	g_cfhd_simd.chunky_rgb8to_planar_rgb16(in_rgb8, out_rgb16, width);
}




void ChunkyRGB8toChunkyRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	int x=0;
	int width16 = (width*3) & 0xfff0;
	//unsigned char *bptr = in_rgb8;
	for(; x<width*3; x++)
	{
		out_rgb16[x] = in_rgb8[x+0]<<8;
		out_rgb16[x] = in_rgb8[x+1]<<8;
		out_rgb16[x] = in_rgb8[x+2]<<8;
	}
}

void ChunkyRGB8toChunkyRGB16(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	g_cfhd_simd.chunky_rgb8to_chunky_rgb16(in_rgb8, out_rgb16, width);
}


void ChunkyBGR8toPlanarRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	int x=0;
	int width8 = width & 0xfff8;
	unsigned char *bptr = in_rgb8;
	bool unaligned = ((uintptr_t)out_rgb16) & 0x0F;

	for(; x<width; x++)
	{
		out_rgb16[x] = in_rgb8[x*3+2]<<8;
		out_rgb16[x+width] = in_rgb8[x*3+1]<<8;
		out_rgb16[x+width*2] = in_rgb8[x*3+0]<<8;
	}
}

void ChunkyBGR8toPlanarRGB16(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	g_cfhd_simd.chunky_bgr8to_planar_rgb16(in_rgb8, out_rgb16, width);
}



void ChunkyBGRA8toPlanarRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	int x=0;
	int width8 = width & 0xfff8;
	unsigned char *bptr = in_rgb8;
	bool unaligned = ((uintptr_t)out_rgb16) & 0x0F;

	for(; x<width; x++)
	{
		out_rgb16[x] = in_rgb8[x*3+2]<<8;
		out_rgb16[x+width] = in_rgb8[x*3+1]<<8;
		out_rgb16[x+width*2] = in_rgb8[x*3+0]<<8;
	}
}

void ChunkyBGRA8toPlanarRGB16(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	g_cfhd_simd.chunky_bgra8to_planar_rgb16(in_rgb8, out_rgb16, width);
}



void ChunkyARGB8toPlanarRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	int x=0;
	int width8 = width & 0xfff8;
	unsigned char *bptr = in_rgb8;
	bool unaligned = ((uintptr_t)out_rgb16) & 0x0F;

	for(; x<width; x++)
	{
		out_rgb16[x] = in_rgb8[x*3+1]<<8; //r
		out_rgb16[x+width] = in_rgb8[x*3+2]<<8; //g 
		out_rgb16[x+width*2] = in_rgb8[x*3+3]<<8; //b
	}
}

void ChunkyARGB8toPlanarRGB16(unsigned char *in_rgb8, unsigned short *out_rgb16, int width)
{
	g_cfhd_simd.chunky_argb8to_planar_rgb16(in_rgb8, out_rgb16, width);
}


void PlanarRGB16toChunkyRGB16_scalar(unsigned short *in_rgb16, unsigned short *out_rgb16, int width)
{
	int x=0;
	int width8 = width & 0xfff8;
	unsigned short *sptr = out_rgb16;
	bool unaligned = ((uintptr_t)in_rgb16) & 0x0F;

	for(; x<width; x++)
	{
		out_rgb16[x*3+0] = in_rgb16[x];
		out_rgb16[x*3+1] = in_rgb16[x+width];
		out_rgb16[x*3+2] = in_rgb16[x+width*2];
	}
}

void PlanarRGB16toChunkyRGB16(unsigned short *in_rgb16, unsigned short *out_rgb16, int width)
{
	g_cfhd_simd.planar_rgb16to_chunky_rgb16(in_rgb16, out_rgb16, width);
}


void PlanarYUV16toChannelYUYV16_scalar(unsigned short *in_YUV, unsigned short *planar_output[], int width, int colorspace, int shift)
{
	int x=0;
	int width16 = width & 0xfff0;
	unsigned short *Yptr = planar_output[0];
	unsigned short *Uptr = planar_output[1];
	unsigned short *Vptr = planar_output[2];

	for(; x<width; x+=2)
	{
		Yptr[x+0] = in_YUV[x]>>shift;
		Uptr[x>>1] = (in_YUV[x+width] + in_YUV[x+width+1])>>(shift+1);
		Yptr[x+1] = in_YUV[x+1]>>shift;
		Vptr[x>>1] = (in_YUV[x+width*2] + in_YUV[x+width*2+1])>>(shift+1);
	}
}

void PlanarYUV16toChannelYUYV16(unsigned short *in_YUV, unsigned short *planar_output[], int width, int colorspace, int shift)
{
	g_cfhd_simd.planar_yuv16to_channel_yuyv16(in_YUV, planar_output, width, colorspace, shift);
}


void PlanarYUV16toChunkyYUYV16_scalar(unsigned short *in_YUV, unsigned short *out_YUYV, int width, int colorspace)
{
	int x=0;
	int width8 = width & 0xfff8;
	bool unaligned = (((uintptr_t)in_YUV) & 0x0F) || (((uintptr_t)out_YUYV) & 0x0F);

	for(; x<width; x+=2)
	{
		out_YUYV[x*2+0] = in_YUV[x];
		out_YUYV[x*2+1] = (in_YUV[x+width] + in_YUV[x+width+1])>>1;
		out_YUYV[x*2+2] = in_YUV[x+1];
		out_YUYV[x*2+3] = (in_YUV[x+width*2] + in_YUV[x+width*2+1])>>1;
	}
}

void PlanarYUV16toChunkyYUYV16(unsigned short *in_YUV, unsigned short *out_YUYV, int width, int colorspace)
{
	g_cfhd_simd.planar_yuv16to_chunky_yuyv16(in_YUV, out_YUYV, width, colorspace);
}


void PlanarYUV16toChunkyYUYV8(unsigned short *in_YUV, unsigned char *out_YUYV, int width, int colorspace)
{
	int x=0;

	for(; x<width; x+=2)
	{
		out_YUYV[x*2+0] = in_YUV[x]>>8;
		out_YUYV[x*2+1] = (in_YUV[x+width] + in_YUV[x+width+1])>>9;
		out_YUYV[x*2+2] = in_YUV[x+1]>>8;
		out_YUYV[x*2+3] = (in_YUV[x+width*2] + in_YUV[x+width*2+1])>>9;
	}
}




void ChunkyYUYV16toPlanarYUV16_scalar(unsigned short *in_YUYV, unsigned short *out_YUV, int width, int colorspace)
{
	int x=0;
	int width8 = width & 0xfff8;
	bool unaligned = (((uintptr_t)in_YUYV) & 0x0F) || (((uintptr_t)out_YUV) & 0x0F);

	for(; x<width; x+=2)
	{
		out_YUV[x] = in_YUYV[x*2+0];
		out_YUV[x+width] = in_YUYV[x*2+1];
		out_YUV[x+width*2] = in_YUYV[x*2+3];
		out_YUV[x+1] = in_YUYV[x*2+2];
		out_YUV[x+width+1] = in_YUYV[x*2+1];
		out_YUV[x+width*2+1] = in_YUYV[x*2+3];
	}
}

void ChunkyYUYV16toPlanarYUV16(unsigned short *in_YUYV, unsigned short *out_YUV, int width, int colorspace)
{
	g_cfhd_simd.chunky_yuyv16to_planar_yuv16(in_YUYV, out_YUV, width, colorspace);
}

void ChunkyYUYV8toPlanarYUV16(uint8_t *in_YUYV, uint8_t *out_YUV, int width, int colorspace)
{
	int x=0;
	//int width8 = width & 0xfff8;
	//bool unaligned = (((uintptr_t)in_YUYV) & 0x0F) || (((uintptr_t)out_YUV) & 0x0F);

	for(; x<width; x+=2)
	{
		out_YUV[x] = in_YUYV[x*2+0]<<8;
		out_YUV[x+width] = in_YUYV[x*2+1]<<8;
		out_YUV[x+width*2] = in_YUYV[x*2+3]<<8;
		out_YUV[x+1] = in_YUYV[x*2+2]<<8;
		out_YUV[x+width+1] = in_YUYV[x*2+1]<<8;
		out_YUV[x+width*2+1] = in_YUYV[x*2+3]<<8;
	}
}

void UpShift16_scalar(unsigned short *in_rgb16, int pixels, int upshift, int saturate)
{
	bool unaligned = ((uintptr_t)in_rgb16) & 0x0F;
	int x=0,width8 = pixels & 0xfff8;
	unsigned short *out_rgb16 = (unsigned short *)in_rgb16;
	short *signed_in_rgb16 = (short *)in_rgb16;
	(void)unaligned;
	(void)width8;
	if(!saturate)
	{
		for(;x<pixels; x++)
		{
			out_rgb16[x] = (unsigned short)(in_rgb16[x] << upshift);
		}
		return;
	}

	for(;x<pixels; x++)
	{		
		int val = signed_in_rgb16[x];
		val <<= upshift;
		if(val < 0) val = 0;
		if(val > 65535) val = 65535;
		out_rgb16[x] = val;
	}
}

void UpShift16(unsigned short *in_rgb16, int pixels, int upshift, int saturate)
{
	g_cfhd_simd.up_shift16(in_rgb16, pixels, upshift, saturate);
}


void ChannelYUYV16toPlanarYUV16_scalar(unsigned short *planar_output[], unsigned short *out_YUV, int width, int colorspace)
{
	int x=0;
	int width16 = width & 0xfff0;
	unsigned short *Yptr = planar_output[0];
	unsigned short *Uptr = planar_output[2];
	unsigned short *Vptr = planar_output[1];

	for(; x<width; x+=2)
	{
		out_YUV[x] = Yptr[x+0];
		out_YUV[x+width] = Uptr[x>>1];
		out_YUV[x+width*2] = Vptr[x>>1];
		out_YUV[x+1] = Yptr[x+1];
		out_YUV[x+width+1] = Uptr[x>>1];
		out_YUV[x+width*2+1] = Vptr[x>>1];
	}
}

void ChannelYUYV16toPlanarYUV16(unsigned short *planar_output[], unsigned short *out_YUV, int width, int colorspace)
{
	g_cfhd_simd.channel_yuyv16to_planar_yuv16(planar_output, out_YUV, width, colorspace);
}


void PlanarRGB16toPlanarYUV16_scalar(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace)
{
	int column;
	int shift = BITSUSED;
	float fprecision = (float)(1<<shift);
	int y_rmult;
	int y_gmult;
	int y_bmult;
	int y_offset;
	int u_rmult;
	int u_gmult;
	int u_bmult;
	int	u_offset;
	int v_rmult;
	int v_gmult;
	int v_bmult;
	int	v_offset;
	int width8 = width & 0xfff8;
	unsigned short *R_ptr;
	unsigned short *G_ptr;
	unsigned short *B_ptr;
	unsigned short *Y_ptr;
	unsigned short *U_ptr;
	unsigned short *V_ptr;
	bool unaligned = (((uintptr_t)linebufRGB) & 0x0F) || (((uintptr_t)linebufYUV) & 0x0F);

	
	switch(colorspace & COLOR_SPACE_MASK)
	{
		case COLOR_SPACE_CG_601:
			// sRGB + 601
			// Floating point arithmetic is 
			// Y  = 0.257R + 0.504G + 0.098B + 16;
			// Cb =-0.148R - 0.291G + 0.439B + 128;
			// Cr = 0.439R - 0.368G - 0.071B + 128;
			y_rmult = (int)(fprecision * 0.257f);
			y_gmult = (int)(fprecision * 0.504f);
			y_bmult = (int)(fprecision * 0.098f);
			y_offset= (65536 * 16) >> 8; 
										 
			u_rmult = (int)(fprecision * 0.148f);
			u_gmult = (int)(fprecision * 0.291f);
			u_bmult = (int)(fprecision * 0.439f);
			u_offset= 32768;			 
										 
			v_rmult = (int)(fprecision * 0.439f);
			v_gmult = (int)(fprecision * 0.368f);
			v_bmult = (int)(fprecision * 0.071f);
			v_offset= 32768;
#if TWEAK_RGB2YUV
			y_rmult += tweak_CG601[0];
			y_gmult += tweak_CG601[1];
			y_bmult += tweak_CG601[2];
			u_rmult += tweak_CG601[3];
			u_gmult += tweak_CG601[4];
			u_bmult += tweak_CG601[5];
			v_rmult += tweak_CG601[6];
			v_gmult += tweak_CG601[7];
			v_bmult += tweak_CG601[8];
#endif
			break;

		case COLOR_SPACE_VS_709:
			// video systems RGB + 709
			// Floating point arithmetic is 
			// Y = 0.213R + 0.715G + 0.072B
			// Cb = -0.117R - 0.394G + 0.511B + 128
			// Cr = 0.511R - 0.464G - 0.047B + 128	
			y_rmult = (int)(fprecision * 0.213f);
			y_gmult = (int)(fprecision * 0.715f);
			y_bmult = (int)(fprecision * 0.072f);
			y_offset= 0;
			
			u_rmult = (int)(fprecision * 0.117f);
			u_gmult = (int)(fprecision * 0.394f);
			u_bmult = (int)(fprecision * 0.511f);
			u_offset= 32768;

			v_rmult = (int)(fprecision * 0.511f);
			v_gmult = (int)(fprecision * 0.464f);
			v_bmult = (int)(fprecision * 0.047f);
			v_offset= 32768;

#if TWEAK_RGB2YUV
			y_rmult += tweak_VS709[0];
			y_gmult += tweak_VS709[1];
			y_bmult += tweak_VS709[2];
			u_rmult += tweak_VS709[3];
			u_gmult += tweak_VS709[4];
			u_bmult += tweak_VS709[5];
			v_rmult += tweak_VS709[6];
			v_gmult += tweak_VS709[7];
			v_bmult += tweak_VS709[8];
#endif
			break;		

		case COLOR_SPACE_VS_601:
			// video systems RGB + 601
			// Floating point arithmetic is 
			// Y = 0.299R + 0.587G + 0.114B
			// Cb = -0.172R - 0.339G + 0.511B + 128
			// Cr = 0.511R - 0.428G - 0.083B + 128;	
			y_rmult = (int)(fprecision * 0.299f);
			y_gmult = (int)(fprecision * 0.587f);
			y_bmult = (int)(fprecision * 0.114f);
			y_offset= 0;
			
			u_rmult = (int)(fprecision * 0.172f);
			u_gmult = (int)(fprecision * 0.339f);
			u_bmult = (int)(fprecision * 0.511f);
			u_offset= 32768;

			v_rmult = (int)(fprecision * 0.511f);
			v_gmult = (int)(fprecision * 0.428f);
			v_bmult = (int)(fprecision * 0.083f);
			v_offset= 32768;

#if TWEAK_RGB2YUV
			y_rmult += tweak_VS601[0];
			y_gmult += tweak_VS601[1];
			y_bmult += tweak_VS601[2];
			u_rmult += tweak_VS601[3];
			u_gmult += tweak_VS601[4];
			u_bmult += tweak_VS601[5];
			v_rmult += tweak_VS601[6];
			v_gmult += tweak_VS601[7];
			v_bmult += tweak_VS601[8];
#endif
			break;			
			
		default:
		case COLOR_SPACE_CG_709:
			// sRGB + 709
			// Y = 0.183R + 0.614G + 0.062B + 16
			// Cb = -0.101R - 0.338G + 0.439B + 128
			// Cr = 0.439R - 0.399G - 0.040B + 128
			y_rmult = (int)(fprecision * 0.183f);
			y_gmult = (int)(fprecision * 0.614f);
			y_bmult = (int)(fprecision * 0.062f);
			y_offset= (65536 * 16) >> 8;
			
			u_rmult = (int)(fprecision * 0.101f);
			u_gmult = (int)(fprecision * 0.338f);
			u_bmult = (int)(fprecision * 0.439f);
			u_offset= 32768;

			v_rmult = (int)(fprecision * 0.439f);
			v_gmult = (int)(fprecision * 0.399f);
			v_bmult = (int)(fprecision * 0.040f);
			v_offset= 32768;

#if TWEAK_RGB2YUV
			y_rmult += tweak_CG709[0];
			y_gmult += tweak_CG709[1];
			y_bmult += tweak_CG709[2];
			u_rmult += tweak_CG709[3];
			u_gmult += tweak_CG709[4];
			u_bmult += tweak_CG709[5];
			v_rmult += tweak_CG709[6];
			v_gmult += tweak_CG709[7];
			v_bmult += tweak_CG709[8];
#endif
			break;
	}	

	y_offset >>= 2;
	u_offset >>= 2;
	v_offset >>= 2;

#if TWEAK_RGB2YUV
	y_rmult += tweak[0];
	y_gmult += tweak[1];
	y_bmult += tweak[2];
	u_rmult += tweak[3];
	u_gmult += tweak[4];
	u_bmult += tweak[5];
	v_rmult += tweak[6];
	v_gmult += tweak[7];
	v_bmult += tweak[8];
#endif

	
	R_ptr = &linebufRGB[0];
	G_ptr = &linebufRGB[width];
	B_ptr = &linebufRGB[width*2];

	Y_ptr = &linebufYUV[0];
	U_ptr = &linebufYUV[width];
	V_ptr = &linebufYUV[width*2];
	
	column = 0;


	// Process the rest of the column
	for(; column < width; column ++) 
	{
		int R, G, B;
		int Y, U, V;

		/***** Load  the first set of RGB values *****/
		
		R = R_ptr[column] >> 1;
		G = G_ptr[column] >> 1;
		B = B_ptr[column] >> 1;

		// Convert to YCbCr
		Y = (((( y_rmult * R)>>16) + (( y_gmult * G)>>16) + (( y_bmult * B)>>16))<<2) + y_offset;
		U = ((((-u_rmult * R)>>16) + ((-u_gmult * G)>>16) + (( u_bmult * B)>>16))<<2) + u_offset;
		V = (((( v_rmult * R)>>16) + ((-v_gmult * G)>>16) + ((-v_bmult * B)>>16))<<2) + v_offset;

		// Store the YCbCr values 
		if(Y < 0) Y = 0;
		if(Y > 16383) Y = 16383;
		if(U < 0) U = 0;
		if(U > 16383) U = 16383;
		if(V < 0) V = 0;
		if(V > 16383) V = 16383;

		Y <<= 2;
		U <<= 2;
		V <<= 2;


		Y_ptr[column] = Y;
		U_ptr[column] = U;
		V_ptr[column] = V;
	}		
}

void PlanarRGB16toPlanarYUV16(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace)
{
	g_cfhd_simd.planar_rgb16to_planar_yuv16(linebufRGB, linebufYUV, width, colorspace);
}


void PlanarYUV16toPlanarRGB16_scalar(unsigned short *linebufYUV, unsigned short *linebufRGB, int width, int colorspace)
{
	int column;
	int shift = BITSUSED;
	float fprecision = (float)(1<<shift);
	unsigned short *R_ptr;
	unsigned short *G_ptr;
	unsigned short *B_ptr;
	unsigned short *Y_ptr;
	unsigned short *U_ptr;
	unsigned short *V_ptr;
	bool unaligned = (((uintptr_t)linebufRGB) & 0x0F) || (((uintptr_t)linebufYUV) & 0x0F);
	int planar8pixel = colorspace & COLOR_SPACE_8_PIXEL_PLANAR;

	// R = (Y           + r_vmult * V);
	// G = (Y*2 -  g_umult * U - g_vmult * V)
	// B = (Y + 2 * b_umult * U);
	
	// sRGB + 601
	// Floating point arithmetic is 
	// Y = Y - y_offset;
	// Y2 = Y2 - y_offset;
	// U = U - 0.5;
	// V = V - 0.5;
	// Y = Y * 1.164;
	// R = (Y             + 1.596*V);
	// G = (Y*2 - 0.391*U - 0.813*V)
	// B = (Y +   2.018*U);
	
	//COLOR_SPACE_CG_601
	int y_offset = 2048;
	int ymult;
	int r_vmult;
	int g_vmult;
	int g_umult;
	int b_umult;
	int u_offset = 1<<14;
	int v_offset = 1<<14;
	int saturate = 1;


	switch(colorspace & COLOR_SPACE_MASK)
	{
	case COLOR_SPACE_CG_601:
		y_offset = 2048;
		ymult   = (int)(fprecision * 1.164f);
		r_vmult = (int)(fprecision * 1.596f);
		g_vmult = (int)(fprecision * 0.813f);
		g_umult = (int)(fprecision * 0.391f);
		b_umult = (int)(fprecision * 2.018f);
		saturate = 1;
		
#if TWEAK_YUV2RGB
		y_offset+= tweakYUV2RGB_CG601[0];
		ymult   += tweakYUV2RGB_CG601[1];
		r_vmult += tweakYUV2RGB_CG601[2];
		g_vmult += tweakYUV2RGB_CG601[3];
		g_umult += tweakYUV2RGB_CG601[4];
		b_umult += tweakYUV2RGB_CG601[5];
		u_offset+= tweakYUV2RGB_CG601[6];
		v_offset+= tweakYUV2RGB_CG601[7];
#endif
		break;

	case COLOR_SPACE_CG_709:
		y_offset = 2048;
		ymult = (int)(fprecision * 1.164f);
		r_vmult = (int)(fprecision * 1.793f);
		g_vmult = (int)(fprecision * 0.534f);
		g_umult = (int)(fprecision * 0.213f);
		b_umult = (int)(fprecision * 2.115f);
		saturate = 1;
		
#if TWEAK_YUV2RGB
		y_offset+= tweakYUV2RGB_CG709[0];
		ymult   += tweakYUV2RGB_CG709[1];
		r_vmult += tweakYUV2RGB_CG709[2];
		g_vmult += tweakYUV2RGB_CG709[3];
		g_umult += tweakYUV2RGB_CG709[4];
		b_umult += tweakYUV2RGB_CG709[5];
		u_offset+= tweakYUV2RGB_CG709[6];
		v_offset+= tweakYUV2RGB_CG709[7];
#endif
		break;

	case COLOR_SPACE_VS_601:
		y_offset = 0;
		ymult = (int)(fprecision * 1.0f);
		r_vmult = (int)(fprecision * 1.371f);
		g_vmult = (int)(fprecision * 0.698f);
		g_umult = (int)(fprecision * 0.336f);
		b_umult = (int)(fprecision * 1.732f);
		saturate = 0;

		y_offset+= tweakYUV2RGB_VS601[0];
		ymult   += tweakYUV2RGB_VS601[1];
		r_vmult += tweakYUV2RGB_VS601[2];
		g_vmult += tweakYUV2RGB_VS601[3];
		g_umult += tweakYUV2RGB_VS601[4];
		b_umult += tweakYUV2RGB_VS601[5];
		u_offset+= tweakYUV2RGB_VS601[6];
		v_offset+= tweakYUV2RGB_VS601[7];
		break;

	default:
	case COLOR_SPACE_VS_709:
		y_offset = 0;
		ymult = (int)(fprecision * 1.0f);
		r_vmult = (int)(fprecision * 1.540f);
		g_vmult = (int)(fprecision * 0.459f);
		g_umult = (int)(fprecision * 0.183f);
		b_umult = (int)(fprecision * 1.816f);
		saturate = 0;

#if TWEAK_YUV2RGB
		y_offset+= tweakYUV2RGB_VS709[0];
		ymult   += tweakYUV2RGB_VS709[1];
		r_vmult += tweakYUV2RGB_VS709[2];
		g_vmult += tweakYUV2RGB_VS709[3];
		g_umult += tweakYUV2RGB_VS709[4];
		b_umult += tweakYUV2RGB_VS709[5];
		u_offset+= tweakYUV2RGB_VS709[6];
		v_offset+= tweakYUV2RGB_VS709[7];
#endif
		break;
	}
		
	
#if TWEAK_YUV2RGB && 0
	y_offset+= tweak[0];
	ymult   += tweak[1];
	r_vmult += tweak[2];
	g_vmult += tweak[3];
	g_umult += tweak[4];
	b_umult += tweak[5];
	u_offset+= tweak[6];
	v_offset+= tweak[7];
#endif


	Y_ptr = &linebufYUV[0];
	U_ptr = &linebufYUV[width];
	V_ptr = &linebufYUV[width*2];

	R_ptr = &linebufRGB[0];
	G_ptr = &linebufRGB[width];
	B_ptr = &linebufRGB[width*2];
	
	column = 0;

	
	// Process the rest of the column
	for(; column < width; column ++) 
	{
		int R, G, B;
		int Y, U, V;

		/***** Load  the first set of RGB values *****/
		
		Y = Y_ptr[column]>>1;
		U = U_ptr[column]>>1;
		V = V_ptr[column]>>1;
		Y = Y - y_offset;
		U = U - u_offset;
		V = V - v_offset;
		Y *= ymult;
		Y >>= 16;
		R = (Y			              + (( r_vmult * V)>>16))<<2;
		G = (Y + ((-g_umult * U)>>16) + ((-g_vmult * V)>>16))<<2;
		B = (Y + (( b_umult * U)>>16)                       )<<2;

		if(R < 0) R = 0; if(R > 16383) R = 16383;
		if(G < 0) G = 0; if(G > 16383) G = 16383;
		if(B < 0) B = 0; if(B > 16383) B = 16383;
		
		// Advance the RGB pointers 
		if(planar8pixel)
		{
			assert(0);
		}
		else
		{
			R_ptr[column] = R<<2;
			G_ptr[column] = G<<2;
			B_ptr[column] = B<<2;
		}
	}
}

void PlanarYUV16toPlanarRGB16(unsigned short *linebufYUV, unsigned short *linebufRGB, int width, int colorspace)
{
	g_cfhd_simd.planar_yuv16to_planar_rgb16(linebufYUV, linebufRGB, width, colorspace);
}

void ChunkyRGB16toChunkyYUV16_scalar(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace)
{
	int column;
	int shift = BITSUSED;
	float fprecision = (float)(1<<shift);
	int y_rmult;
	int y_gmult;
	int y_bmult;
	int y_offset;
	int u_rmult;
	int u_gmult;
	int u_bmult;
	int	u_offset;
	int v_rmult;
	int v_gmult;
	int v_bmult;
	int	v_offset;
	int width8 = width & 0xfff8;
	
	switch(colorspace & COLOR_SPACE_MASK)
	{
		case COLOR_SPACE_CG_601:
			// sRGB + 601
			// Floating point arithmetic is 
			// Y  = 0.257R + 0.504G + 0.098B + 16;
			// Cb =-0.148R - 0.291G + 0.439B + 128;
			// Cr = 0.439R - 0.368G - 0.071B + 128;
			y_rmult = (int)(fprecision * 0.257f);
			y_gmult = (int)(fprecision * 0.504f);
			y_bmult = (int)(fprecision * 0.098f);
			y_offset = (65536 * 16) >> 8;

			u_rmult = (int)(fprecision * 0.148f);
			u_gmult = (int)(fprecision * 0.291f);
			u_bmult = (int)(fprecision * 0.439f);
			u_offset= 32768;

			v_rmult = (int)(fprecision * 0.439f);
			v_gmult = (int)(fprecision * 0.368f);
			v_bmult = (int)(fprecision * 0.071f);
			v_offset= 32768;
#if TWEAK_RGB2YUV
			y_rmult += tweak_CG601[0];
			y_gmult += tweak_CG601[1];
			y_bmult += tweak_CG601[2];
			u_rmult += tweak_CG601[3];
			u_gmult += tweak_CG601[4];
			u_bmult += tweak_CG601[5];
			v_rmult += tweak_CG601[6];
			v_gmult += tweak_CG601[7];
			v_bmult += tweak_CG601[8];
#endif
			break;

		case COLOR_SPACE_VS_709:
			// video systems RGB + 709
			// Floating point arithmetic is 
			// Y = 0.213R + 0.715G + 0.072B
			// Cb = -0.117R - 0.394G + 0.511B + 128
			// Cr = 0.511R - 0.464G - 0.047B + 128	
			y_rmult = (int)(fprecision * 0.213f);
			y_gmult = (int)(fprecision * 0.715f);
			y_bmult = (int)(fprecision * 0.072f);
			y_offset= 0;
			
			u_rmult = (int)(fprecision * 0.117f);
			u_gmult = (int)(fprecision * 0.394f);
			u_bmult = (int)(fprecision * 0.511f);
			u_offset= 32768;

			v_rmult = (int)(fprecision * 0.511f);
			v_gmult = (int)(fprecision * 0.464f);
			v_bmult = (int)(fprecision * 0.047f);
			v_offset= 32768;

#if TWEAK_RGB2YUV
			y_rmult += tweak_VS709[0];
			y_gmult += tweak_VS709[1];
			y_bmult += tweak_VS709[2];
			u_rmult += tweak_VS709[3];
			u_gmult += tweak_VS709[4];
			u_bmult += tweak_VS709[5];
			v_rmult += tweak_VS709[6];
			v_gmult += tweak_VS709[7];
			v_bmult += tweak_VS709[8];
#endif
			break;		

		case COLOR_SPACE_VS_601:
			// video systems RGB + 601
			// Floating point arithmetic is 
			// Y = 0.299R + 0.587G + 0.114B
			// Cb = -0.172R - 0.339G + 0.511B + 128
			// Cr = 0.511R - 0.428G - 0.083B + 128;	
			y_rmult = (int)(fprecision * 0.299f);
			y_gmult = (int)(fprecision * 0.587f);
			y_bmult = (int)(fprecision * 0.114f);
			y_offset= 0;
			
			u_rmult = (int)(fprecision * 0.172f);
			u_gmult = (int)(fprecision * 0.339f);
			u_bmult = (int)(fprecision * 0.511f);
			u_offset= 32768;

			v_rmult = (int)(fprecision * 0.511f);
			v_gmult = (int)(fprecision * 0.428f);
			v_bmult = (int)(fprecision * 0.083f);
			v_offset= 32768;

#if TWEAK_RGB2YUV
			y_rmult += tweak_VS601[0];
			y_gmult += tweak_VS601[1];
			y_bmult += tweak_VS601[2];
			u_rmult += tweak_VS601[3];
			u_gmult += tweak_VS601[4];
			u_bmult += tweak_VS601[5];
			v_rmult += tweak_VS601[6];
			v_gmult += tweak_VS601[7];
			v_bmult += tweak_VS601[8];
#endif
			break;			
			
		default:
		case COLOR_SPACE_CG_709:
			// sRGB + 709
			// Y = 0.183R + 0.614G + 0.062B + 16
			// Cb = -0.101R - 0.338G + 0.439B + 128
			// Cr = 0.439R - 0.399G - 0.040B + 128
			y_rmult = (int)(fprecision * 0.183f);
			y_gmult = (int)(fprecision * 0.614f);
			y_bmult = (int)(fprecision * 0.062f);
			y_offset= (65536 * 16) >> 8;
			
			u_rmult = (int)(fprecision * 0.101f);
			u_gmult = (int)(fprecision * 0.338f);
			u_bmult = (int)(fprecision * 0.439f);
			u_offset= 32768;

			v_rmult = (int)(fprecision * 0.439f);
			v_gmult = (int)(fprecision * 0.399f);
			v_bmult = (int)(fprecision * 0.040f);
			v_offset= 32768;

#if TWEAK_RGB2YUV
			y_rmult += tweak_CG709[0];
			y_gmult += tweak_CG709[1];
			y_bmult += tweak_CG709[2];
			u_rmult += tweak_CG709[3];
			u_gmult += tweak_CG709[4];
			u_bmult += tweak_CG709[5];
			v_rmult += tweak_CG709[6];
			v_gmult += tweak_CG709[7];
			v_bmult += tweak_CG709[8];
#endif
			break;
	}	

	y_offset >>= 2;
	u_offset >>= 2;
	v_offset >>= 2;

#if TWEAK_RGB2YUV
	y_rmult += tweak[0];
	y_gmult += tweak[1];
	y_bmult += tweak[2];
	u_rmult += tweak[3];
	u_gmult += tweak[4];
	u_bmult += tweak[5];
	v_rmult += tweak[6];
	v_gmult += tweak[7];
	v_bmult += tweak[8];
#endif

	
	column = 0;


	// Process the rest of the column
	for(; column < width; column ++) 
	{
		int R, G, B;
		int Y, U, V;

		/***** Load  the first set of RGB values *****/
		
		R = linebufRGB[column*3] >> 1;
		G = linebufRGB[column*3+1] >> 1;
		B = linebufRGB[column*3+2] >> 1;

		// Convert to YCbCr
		Y = (((( y_rmult * R)>>16) + (( y_gmult * G)>>16) + (( y_bmult * B)>>16))<<2) + y_offset;
		U = ((((-u_rmult * R)>>16) + ((-u_gmult * G)>>16) + (( u_bmult * B)>>16))<<2) + u_offset;
		V = (((( v_rmult * R)>>16) + ((-v_gmult * G)>>16) + ((-v_bmult * B)>>16))<<2) + v_offset;

		// Store the YCbCr values 
		if(Y < 0) Y = 0;
		if(Y > 16383) Y = 16383;
		if(U < 0) U = 0;
		if(U > 16383) U = 16383;
		if(V < 0) V = 0;
		if(V > 16383) V = 16383;

		Y <<= 2;
		U <<= 2;
		V <<= 2;


		linebufYUV[column*3] = Y;
		linebufYUV[column*3+1] = U;
		linebufYUV[column*3+2] = V;
	}		
}

void ChunkyRGB16toChunkyYUV16(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace)
{
	g_cfhd_simd.chunky_rgb16to_chunky_yuv16(linebufRGB, linebufYUV, width, colorspace);
}


void ChunkyRGB16toChunkyYUYV16(int width, int height, 
							  unsigned short *rgb16, int RGBpitch, 
							  unsigned short *yuyv16, int YUVpitch, 
							  unsigned short *scratch, int scratchsize,
							  int colorspace)
{
	int row;
	unsigned short *RGB_row;
	unsigned short *YUYV_row; 
	unsigned short *linebufRGB;
	unsigned short *linebufYUV;
	int allocatedLines = 0;

	if(scratch && scratchsize > width*6*2)
	{
		linebufRGB = (unsigned short *)scratch;
		linebufYUV = (unsigned short *)scratch;
		linebufYUV += width*3;
	}
	else
	{
#ifdef __APPLE__
		linebufRGB = (unsigned short *)malloc(width * 6);
		linebufYUV = (unsigned short *)malloc(width * 6);
#else
		linebufRGB = (unsigned short *)MEMORY_ALIGNED_ALLOC(width*6,16);
		linebufYUV = (unsigned short *)MEMORY_ALIGNED_ALLOC(width*6,16);
#endif
		allocatedLines = 1;
	}

	RGB_row = rgb16;	
	YUYV_row = yuyv16;

	for(row = 0; row < height; row++) 
	{
		ChunkyRGB16toPlanarRGB16(RGB_row, linebufRGB, width);
		PlanarRGB16toPlanarYUV16(linebufRGB, linebufYUV, width, colorspace);
		PlanarYUV16toChunkyYUYV16(linebufYUV, YUYV_row, width, colorspace);

		// Advance pointers
		RGB_row += RGBpitch>>1;
		YUYV_row += YUVpitch>>1;
	}

	if(allocatedLines)
	{
#ifdef __APPLE__
		if (linebufRGB)
			free(linebufRGB);
		if (linebufYUV)
			free(linebufYUV);
#else
		if (linebufRGB)
			MEMORY_ALIGNED_FREE(linebufRGB);
		if (linebufYUV)
			MEMORY_ALIGNED_FREE(linebufYUV);
#endif
	}
}



void ChunkyYUYV16toChunkyRGB16(int width, int height,
							  unsigned short *yuyv16, int YUVpitch, 
							  unsigned short *rgb16, int RGBpitch, 
							  unsigned short *scratch, int scratchsize,
							  int colorspace)
{
	int row;
	unsigned short *RGB_row;
	unsigned short *YUYV_row;
	unsigned short *linebufRGB;
	unsigned short *linebufYUV;
	int allocatedLines = 0;
	RGB_row = rgb16;	
	YUYV_row = yuyv16;
	
	if(scratch && scratchsize > width*6*2)
	{
		linebufRGB = (unsigned short *)scratch;
		linebufYUV = (unsigned short *)scratch;
		linebufYUV += width*3;
	}
	else
	{
#ifdef __APPLE__
		linebufRGB = (unsigned short *)malloc(width * 6);
		linebufYUV = (unsigned short *)malloc(width * 6);
#else
		linebufRGB = (unsigned short *)MEMORY_ALIGNED_ALLOC(width*6,16);
		linebufYUV = (unsigned short *)MEMORY_ALIGNED_ALLOC(width*6,16);
#endif
		allocatedLines = 1;
	}

	for(row = 0; row < height; row++) 
	{
		ChunkyYUYV16toPlanarYUV16(YUYV_row, linebufYUV, width, colorspace);
		PlanarYUV16toPlanarRGB16(linebufYUV, linebufRGB, width, colorspace);
		PlanarRGB16toChunkyRGB16(linebufRGB, RGB_row, width);

		// Advance pointers
		RGB_row += RGBpitch>>1;
		YUYV_row += YUVpitch>>1;
	}

	if(allocatedLines)
	{
#ifdef __APPLE__
		if (linebufRGB)
			free(linebufRGB);
		if (linebufYUV)
			free(linebufYUV);
#else
		if (linebufRGB)
			MEMORY_ALIGNED_FREE(linebufRGB);
		if (linebufYUV)
			MEMORY_ALIGNED_FREE(linebufYUV);
#endif
	}
}
