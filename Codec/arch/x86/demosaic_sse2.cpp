/*! @file demosaic_sse2.cpp
*
*  @brief x86 SSE2 demosaic kernels separated from Codec/DemoasicFrames.cpp.
*/

#include "cfhd_simd.h"

#if CFHD_HAS_X86_SSE2

#include <stdint.h>
#include <math.h>
#include <assert.h>
#include <emmintrin.h>
#include "DemoasicFrames.h"
#include "decoder.h"
#include "cfhd_simd.h"

extern "C" {

void FastSharpeningBlurVWP13_sse2(short *Aptr,
						 short *Bptr,
						 short *Cptr,
						 short *Dptr,
						 short *Eptr,
						 int pitch,
						 int edgenear,
						 short *output, 
						 int pixels, 
						 float sharpness,
						 int resolution,
						 int channel_blend_type)
{
	int i=0,taps=1;
	__m128i zero_epi16;
	__m128 a,b,c;

	int FIRsize = 5;
	float af,bf,cf;

	float diff = sharpness * 5.0f - (float)((int)(sharpness * 5.0f));
	float adiff = 1.0f - diff;


	
	switch(resolution)
	{
	case DECODED_RESOLUTION_FULL:
	case DECODED_RESOLUTION_FULL_DEBAYER:
	case DECODED_RESOLUTION_HALF_HORIZONTAL:
		taps = 5;

		if(	channel_blend_type == BLEND_STACKED_ANAMORPHIC ||
			channel_blend_type == BLEND_LINE_INTERLEAVED ||
			channel_blend_type == BLEND_FREEVIEW)
		{
			taps = 3;
		}
		break;
	case DECODED_RESOLUTION_HALF:
	case DECODED_RESOLUTION_HALF_NODEBAYER:
	case DECODED_RESOLUTION_HALF_HORIZONTAL_DEBAYER:
	case DECODED_RESOLUTION_HALF_VERTICAL:
		taps = 3;
		
		if(	channel_blend_type == BLEND_STACKED_ANAMORPHIC ||
			channel_blend_type == BLEND_LINE_INTERLEAVED ||
			channel_blend_type == BLEND_FREEVIEW)
		{
			taps = 1;
		}
		break;
	case DECODED_RESOLUTION_QUARTER:
	case DECODED_RESOLUTION_LOWPASS_ONLY:
	case DECODED_RESOLUTION_QUARTER_NODEBAYER_SCALED:
		taps = 1;
		break;
	}


	if(sharpness < 0.0)
	{
		if(taps == 5)
		{
			diff = -sharpness * 4.0f - (float)((int)(-sharpness * 4.0f));
			adiff = 1.0f - diff;

			switch(-1 + (int)(sharpness * 4.0f))
			{
				case -5://highest blur
					diff = 1.0f;
				case -4: //blur		
					FIRsize = 9;
					af = 1.0f / 9.0f * diff; 
					bf = (1.0f - af*2.0f) / 7.0f;
					if(edgenear)
					{
						FIRsize = 5;
						af = 0.2f; 
						bf = 0.2f; 
						cf = 0.2f;   
					}
					break;
					
				case -3: //blur	
					FIRsize = 7;
					af = 1.0f / 7.0f * diff; 
					bf = (1.0f - af*2.0f) / 5.0f;
					if(edgenear)
					{
						FIRsize = 5;
						af = 0.2f; 
						bf = 0.2f; 
						cf = 0.2f;   
					}
					break;
				case -2: //blur	
					FIRsize = 5;
					af = 0.00f * adiff + 0.125f * diff; 
					bf = 0.25f * adiff + 0.25f * diff; 
					cf = 0.50f * adiff + 0.25f * diff;   
					break;
				default:
				case -1: //blur	
					FIRsize = 5;
					af = 0.00f * adiff + 0.00f * diff; 
					bf = 0.00f * adiff + 0.25f * diff; 
					cf = 1.00f * adiff + 0.50f * diff;   
					break;
			}
		}
		else if(taps == 3)
		{
			diff = -sharpness;
			adiff = 1.0f - diff;
		
			FIRsize = 5;
			af = 0.00f * adiff + 0.125f * diff; 
			bf = 0.00f * adiff + 0.25f * diff; 
			cf = 1.00f * adiff + 0.25f * diff;   
			
		}
		else
		{
			memcpy(output, Cptr, pixels*3*2);
			FIRsize = 1;
		}

		switch(FIRsize)
		{
		case 9:
			{
				int pixels8 = (pixels*3) & 0xfff8;
				short *A2ptr = Aptr - (pitch>>1)*2;
				short *A1ptr = Aptr - (pitch>>1);
				short *E1ptr = Eptr + (pitch>>1);
				short *E2ptr = Eptr + (pitch>>1)*2;
				a = _mm_set1_ps(af);
				b = _mm_set1_ps(bf);

				zero_epi16 = _mm_set1_epi16(0);

				for(i=0; i<pixels8; i+=8)
				{
					__m128i mix_epi16;
					__m128i A2_epi16 = _mm_load_si128((__m128i *)A2ptr);
					__m128i A1_epi16 = _mm_load_si128((__m128i *)A1ptr);
					__m128i A_epi16 = _mm_load_si128((__m128i *)Aptr);
					__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
					__m128i C_epi16 = _mm_load_si128((__m128i *)Cptr);
					__m128i D_epi16 = _mm_load_si128((__m128i *)Dptr);
					__m128i E_epi16 = _mm_load_si128((__m128i *)Eptr);
					__m128i E1_epi16 = _mm_load_si128((__m128i *)E1ptr);
					__m128i E2_epi16 = _mm_load_si128((__m128i *)E2ptr);

					A2ptr+=8;
					A1ptr+=8;
					Aptr+=8;
					Bptr+=8;
					Cptr+=8;
					Dptr+=8;
					Eptr+=8;
					E1ptr+=8;
					E2ptr+=8;

					__m128i A2_epi32a =  _mm_unpackhi_epi16(zero_epi16, A2_epi16);
					__m128i A1_epi32a =  _mm_unpackhi_epi16(zero_epi16, A1_epi16);
					__m128i A_epi32a =  _mm_unpackhi_epi16(zero_epi16, A_epi16);
					__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
					__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
					__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
					__m128i E_epi32a =  _mm_unpackhi_epi16(zero_epi16, E_epi16);
					__m128i E1_epi32a =  _mm_unpackhi_epi16(zero_epi16, E1_epi16);
					__m128i E2_epi32a =  _mm_unpackhi_epi16(zero_epi16, E2_epi16);
																	 
					__m128i A2_epi32b =  _mm_unpacklo_epi16(zero_epi16, A2_epi16);
					__m128i A1_epi32b =  _mm_unpacklo_epi16(zero_epi16, A1_epi16);
					__m128i A_epi32b =  _mm_unpacklo_epi16(zero_epi16, A_epi16);
					__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
					__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
					__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);
					__m128i E_epi32b =  _mm_unpacklo_epi16(zero_epi16, E_epi16);
					__m128i E1_epi32b =  _mm_unpacklo_epi16(zero_epi16, E1_epi16);
					__m128i E2_epi32b =  _mm_unpacklo_epi16(zero_epi16, E2_epi16);

					__m128 A2aps = _mm_cvtepi32_ps(A2_epi32a);
					__m128 A1aps = _mm_cvtepi32_ps(A1_epi32a);
					__m128 Aaps = _mm_cvtepi32_ps(A_epi32a);
					__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
					__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
					__m128 Daps = _mm_cvtepi32_ps(D_epi32a);
					__m128 Eaps = _mm_cvtepi32_ps(E_epi32a);
					__m128 E1aps = _mm_cvtepi32_ps(E1_epi32a);
					__m128 E2aps = _mm_cvtepi32_ps(E2_epi32a);

					__m128 A2bps = _mm_cvtepi32_ps(A2_epi32b);
					__m128 A1bps = _mm_cvtepi32_ps(A1_epi32b);
					__m128 Abps = _mm_cvtepi32_ps(A_epi32b);
					__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
					__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
					__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);
					__m128 Ebps = _mm_cvtepi32_ps(E_epi32b);
					__m128 E1bps = _mm_cvtepi32_ps(E1_epi32b);
					__m128 E2bps = _mm_cvtepi32_ps(E2_epi32b);



					A2aps = _mm_mul_ps(A2aps, a);
					A1aps = _mm_mul_ps(A1aps, b);
					Aaps = _mm_mul_ps(Aaps, b);
					Baps = _mm_mul_ps(Baps, b);
					Caps = _mm_mul_ps(Caps, b);
					Daps = _mm_mul_ps(Daps, b);
					Eaps = _mm_mul_ps(Eaps, b);
					E1aps = _mm_mul_ps(E1aps, b);
					E2aps = _mm_mul_ps(E2aps, a);

					A2bps = _mm_mul_ps(A2bps, a);
					A1bps = _mm_mul_ps(A1bps, b);
					Abps = _mm_mul_ps(Abps, b);
					Bbps = _mm_mul_ps(Bbps, b);
					Cbps = _mm_mul_ps(Cbps, b);
					Dbps = _mm_mul_ps(Dbps, b);
					Ebps = _mm_mul_ps(Ebps, b);
					E1bps = _mm_mul_ps(E1bps, b);
					E2bps = _mm_mul_ps(E2bps, a);

					Aaps = _mm_add_ps(Aaps, A2aps);
					Aaps = _mm_add_ps(Aaps, A1aps);
					Aaps = _mm_add_ps(Aaps, Baps);
					Aaps = _mm_add_ps(Aaps, Caps);
					Aaps = _mm_add_ps(Aaps, Daps);
					Aaps = _mm_add_ps(Aaps, Eaps);
					Aaps = _mm_add_ps(Aaps, E1aps);
					Aaps = _mm_add_ps(Aaps, E2aps);

					Abps = _mm_add_ps(Abps, A2bps);
					Abps = _mm_add_ps(Abps, A1bps);
					Abps = _mm_add_ps(Abps, Bbps);
					Abps = _mm_add_ps(Abps, Cbps);
					Abps = _mm_add_ps(Abps, Dbps);
					Abps = _mm_add_ps(Abps, Ebps);
					Abps = _mm_add_ps(Abps, E1bps);
					Abps = _mm_add_ps(Abps, E2bps);


					C_epi32a = _mm_cvtps_epi32(Aaps);
					C_epi32b = _mm_cvtps_epi32(Abps);


					C_epi32a = _mm_srai_epi32(C_epi32a,16);
					C_epi32b = _mm_srai_epi32(C_epi32b,16);

					mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);

					_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
				}
			}
			break;

		case 7:
			{
				int pixels8 = (pixels*3) & 0xfff8;
				short *A1ptr = Aptr - (pitch>>1);
				short *E1ptr = Eptr + (pitch>>1);
				a = _mm_set1_ps(af);
				b = _mm_set1_ps(bf);

				zero_epi16 = _mm_set1_epi16(0);

				for(i=0; i<pixels8; i+=8)
				{
					__m128i mix_epi16;
					__m128i A1_epi16 = _mm_load_si128((__m128i *)A1ptr);
					__m128i A_epi16 = _mm_load_si128((__m128i *)Aptr);
					__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
					__m128i C_epi16 = _mm_load_si128((__m128i *)Cptr);
					__m128i D_epi16 = _mm_load_si128((__m128i *)Dptr);
					__m128i E_epi16 = _mm_load_si128((__m128i *)Eptr);
					__m128i E1_epi16 = _mm_load_si128((__m128i *)E1ptr);

					A1ptr+=8;
					Aptr+=8;
					Bptr+=8;
					Cptr+=8;
					Dptr+=8;
					Eptr+=8;
					E1ptr+=8;

					__m128i A1_epi32a =  _mm_unpackhi_epi16(zero_epi16, A1_epi16);
					__m128i A_epi32a =  _mm_unpackhi_epi16(zero_epi16, A_epi16);
					__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
					__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
					__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
					__m128i E_epi32a =  _mm_unpackhi_epi16(zero_epi16, E_epi16);
					__m128i E1_epi32a =  _mm_unpackhi_epi16(zero_epi16, E1_epi16);
																	 
					__m128i A1_epi32b =  _mm_unpacklo_epi16(zero_epi16, A1_epi16);
					__m128i A_epi32b =  _mm_unpacklo_epi16(zero_epi16, A_epi16);
					__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
					__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
					__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);
					__m128i E_epi32b =  _mm_unpacklo_epi16(zero_epi16, E_epi16);
					__m128i E1_epi32b =  _mm_unpacklo_epi16(zero_epi16, E1_epi16);

					__m128 A1aps = _mm_cvtepi32_ps(A1_epi32a);
					__m128 Aaps = _mm_cvtepi32_ps(A_epi32a);
					__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
					__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
					__m128 Daps = _mm_cvtepi32_ps(D_epi32a);
					__m128 Eaps = _mm_cvtepi32_ps(E_epi32a);
					__m128 E1aps = _mm_cvtepi32_ps(E1_epi32a);

					__m128 A1bps = _mm_cvtepi32_ps(A1_epi32b);
					__m128 Abps = _mm_cvtepi32_ps(A_epi32b);
					__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
					__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
					__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);
					__m128 Ebps = _mm_cvtepi32_ps(E_epi32b);
					__m128 E1bps = _mm_cvtepi32_ps(E1_epi32b);



					A1aps = _mm_mul_ps(A1aps, a);
					Aaps = _mm_mul_ps(Aaps, b);
					Baps = _mm_mul_ps(Baps, b);
					Caps = _mm_mul_ps(Caps, b);
					Daps = _mm_mul_ps(Daps, b);
					Eaps = _mm_mul_ps(Eaps, b);
					E1aps = _mm_mul_ps(E1aps, a);

					A1bps = _mm_mul_ps(A1bps, a);
					Abps = _mm_mul_ps(Abps, b);
					Bbps = _mm_mul_ps(Bbps, b);
					Cbps = _mm_mul_ps(Cbps, b);
					Dbps = _mm_mul_ps(Dbps, b);
					Ebps = _mm_mul_ps(Ebps, b);
					E1bps = _mm_mul_ps(E1bps, a);

					Aaps = _mm_add_ps(Aaps, A1aps);
					Aaps = _mm_add_ps(Aaps, Baps);
					Aaps = _mm_add_ps(Aaps, Caps);
					Aaps = _mm_add_ps(Aaps, Daps);
					Aaps = _mm_add_ps(Aaps, Eaps);
					Aaps = _mm_add_ps(Aaps, E1aps);

					Abps = _mm_add_ps(Abps, A1bps);
					Abps = _mm_add_ps(Abps, Bbps);
					Abps = _mm_add_ps(Abps, Cbps);
					Abps = _mm_add_ps(Abps, Dbps);
					Abps = _mm_add_ps(Abps, Ebps);
					Abps = _mm_add_ps(Abps, E1bps);


					C_epi32a = _mm_cvtps_epi32(Aaps);
					C_epi32b = _mm_cvtps_epi32(Abps);


					C_epi32a = _mm_srai_epi32(C_epi32a,16);
					C_epi32b = _mm_srai_epi32(C_epi32b,16);

					mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);

					_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
				}
			}
			break;
		case 5:
			{
				int pixels8 = (pixels*3) & 0xfff8;
				a = _mm_set1_ps(af);
				b = _mm_set1_ps(bf);
				c = _mm_set1_ps(cf);

				zero_epi16 = _mm_set1_epi16(0);

				for(i=0; i<pixels8; i+=8)
				{
					__m128i mix_epi16;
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


					__m128i A_epi32a =  _mm_unpackhi_epi16(zero_epi16, A_epi16);
					__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
					__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
					__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
					__m128i E_epi32a =  _mm_unpackhi_epi16(zero_epi16, E_epi16);
																	 
					__m128i A_epi32b =  _mm_unpacklo_epi16(zero_epi16, A_epi16);
					__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
					__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
					__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);
					__m128i E_epi32b =  _mm_unpacklo_epi16(zero_epi16, E_epi16);

					__m128 Aaps = _mm_cvtepi32_ps(A_epi32a);
					__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
					__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
					__m128 Daps = _mm_cvtepi32_ps(D_epi32a);
					__m128 Eaps = _mm_cvtepi32_ps(E_epi32a);

					__m128 Abps = _mm_cvtepi32_ps(A_epi32b);
					__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
					__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
					__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);
					__m128 Ebps = _mm_cvtepi32_ps(E_epi32b);



					Aaps = _mm_mul_ps(Aaps, a);
					Baps = _mm_mul_ps(Baps, b);
					Caps = _mm_mul_ps(Caps, c);
					Daps = _mm_mul_ps(Daps, b);
					Eaps = _mm_mul_ps(Eaps, a);

					Abps = _mm_mul_ps(Abps, a);
					Bbps = _mm_mul_ps(Bbps, b);
					Cbps = _mm_mul_ps(Cbps, c);
					Dbps = _mm_mul_ps(Dbps, b);
					Ebps = _mm_mul_ps(Ebps, a);

					Aaps = _mm_add_ps(Aaps, Baps);
					Aaps = _mm_add_ps(Aaps, Caps);
					Aaps = _mm_add_ps(Aaps, Daps);
					Aaps = _mm_add_ps(Aaps, Eaps);

					Abps = _mm_add_ps(Abps, Bbps);
					Abps = _mm_add_ps(Abps, Cbps);
					Abps = _mm_add_ps(Abps, Dbps);
					Abps = _mm_add_ps(Abps, Ebps);


					C_epi32a = _mm_cvtps_epi32(Aaps);
					C_epi32b = _mm_cvtps_epi32(Abps);


					C_epi32a = _mm_srai_epi32(C_epi32a,16);
					C_epi32b = _mm_srai_epi32(C_epi32b,16);

					mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);

					_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
				}
			}
			break;
		}
	}
	else
	{
		if(taps == 5)
		{
			int pixels8 = (pixels*3) & 0xfff8;

			switch((int)(sharpness * 5.0))
			{
			case 0:
			default:
				af = 0.000f * adiff - 0.0625f * diff; 
				bf = 0.000f * adiff + 0.2500f * diff; 
				cf = 1.000f * adiff + 0.6250f * diff; 
				break;
			case 1: //small sharpen
				//a = _mm_set1_ps(-0.0625);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(0.625);
				af =-0.0625f * adiff - 0.1250f * diff;
				bf = 0.2500f * adiff + 0.2500f * diff;
				cf = 0.6250f * adiff + 0.7500f * diff;
				break;
			case 2: //nice sharpen
				//a = _mm_set1_ps(-0.125);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(0.75);
				af =-0.1250f * adiff - 0.2500f * diff;
				bf = 0.2500f * adiff + 0.2500f * diff;
				cf = 0.7500f * adiff + 1.0000f * diff;
				break;
			case 3: //higher 
				//a = _mm_set1_ps(-0.25);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(1.0);
				af =-0.2500f * adiff - 0.5000f * diff;
				bf = 0.2500f * adiff + 0.5000f * diff;
				cf = 1.0000f * adiff + 1.0000f * diff;
				break;
			case 4: //overkill sharpen
				//a = _mm_set1_ps(-0.5);
				//b =  _mm_set1_ps(0.5);
				//c = _mm_set1_ps(1.0);
				af =-0.5000f * adiff - 0.5000f * diff;
				bf = 0.5000f * adiff + 0.0000f * diff;
				cf = 1.0000f * adiff + 2.0000f * diff;
				break;
			case 5: //highest sharpen
				//a = _mm_set1_ps(-0.5);
				//b = _mm_set1_ps(0.0);
				//c = _mm_set1_ps(2.0);
				af =-0.5000f;
				bf = 0.0000f;
				cf = 2.0000f;
				break;
			}

			
			a = _mm_set1_ps(af);
			b = _mm_set1_ps(bf);
			c = _mm_set1_ps(cf);

			zero_epi16 = _mm_set1_epi16(0);

			/*Bset = _mm_set1_epi16(B);
			Cset = _mm_set1_epi16(C);

			shiftsse2 = shift - prescale;
			if(preshift)
			{
				Bset = _mm_srai_epi16(Bset, preshift);
				Cset = _mm_srai_epi16(Cset, preshift);
				shiftsse2 -= preshift;
			}
			*/

			for(i=0; i<pixels8; i+=8)
			{
				__m128i mix_epi16;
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


				__m128i A_epi32a =  _mm_unpackhi_epi16(zero_epi16, A_epi16);
				__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
				__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
				__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
				__m128i E_epi32a =  _mm_unpackhi_epi16(zero_epi16, E_epi16);
																 
				__m128i A_epi32b =  _mm_unpacklo_epi16(zero_epi16, A_epi16);
				__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
				__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
				__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);
				__m128i E_epi32b =  _mm_unpacklo_epi16(zero_epi16, E_epi16);

				__m128 Aaps = _mm_cvtepi32_ps(A_epi32a);
				__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
				__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
				__m128 Daps = _mm_cvtepi32_ps(D_epi32a);
				__m128 Eaps = _mm_cvtepi32_ps(E_epi32a);

				__m128 Abps = _mm_cvtepi32_ps(A_epi32b);
				__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
				__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
				__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);
				__m128 Ebps = _mm_cvtepi32_ps(E_epi32b);



				Aaps = _mm_mul_ps(Aaps, a);
				Baps = _mm_mul_ps(Baps, b);
				Caps = _mm_mul_ps(Caps, c);
				Daps = _mm_mul_ps(Daps, b);
				Eaps = _mm_mul_ps(Eaps, a);

				Abps = _mm_mul_ps(Abps, a);
				Bbps = _mm_mul_ps(Bbps, b);
				Cbps = _mm_mul_ps(Cbps, c);
				Dbps = _mm_mul_ps(Dbps, b);
				Ebps = _mm_mul_ps(Ebps, a);

				Aaps = _mm_add_ps(Aaps, Baps);
				Aaps = _mm_add_ps(Aaps, Caps);
				Aaps = _mm_add_ps(Aaps, Daps);
				Aaps = _mm_add_ps(Aaps, Eaps);

				Abps = _mm_add_ps(Abps, Bbps);
				Abps = _mm_add_ps(Abps, Cbps);
				Abps = _mm_add_ps(Abps, Dbps);
				Abps = _mm_add_ps(Abps, Ebps);


				C_epi32a = _mm_cvtps_epi32(Aaps);
				C_epi32b = _mm_cvtps_epi32(Abps);


				C_epi32a = _mm_srai_epi32(C_epi32a,16);
				C_epi32b = _mm_srai_epi32(C_epi32b,16);

				mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);


		/*
				if(prescale)
				{
					A_epi16 = _mm_srai_epi16(A_epi16,prescale);
					B_epi16 = _mm_srai_epi16(B_epi16,prescale);
					C_epi16 = _mm_srai_epi16(C_epi16,prescale);
					D_epi16 = _mm_srai_epi16(D_epi16,prescale);
					E_epi16 = _mm_srai_epi16(E_epi16,prescale);
				}

				if(preshift)
				{
					A_epi16 = _mm_srai_epi16(A_epi16, preshift);
					E_epi16 = _mm_srai_epi16(E_epi16, preshift);
				}

				mix_epi16 = _mm_mullo_epi16(C_epi16, Cset);
				mix_epi16 = _mm_subs_epi16(mix_epi16, A_epi16);
				mix_epi16 = _mm_subs_epi16(mix_epi16, E_epi16);
				tmp_epi16 = _mm_mullo_epi16(B_epi16, Bset);
				mix_epi16 = _mm_adds_epi16(mix_epi16, tmp_epi16);
				tmp_epi16 = _mm_mullo_epi16(D_epi16, Bset);
				mix_epi16 = _mm_adds_epi16(mix_epi16, tmp_epi16);

				mix_epi16 = _mm_srai_epi16(mix_epi16, shiftsse2);
				*/



				_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
			}
		}
		else if(taps == 3)
		{
			int pixels8 = (pixels*3) & 0xfff8;
			

			switch((int)(sharpness * 5.0))
			{
			case 0:
			default:
				af = 0.000f * adiff - 0.0625f * diff; 
				cf = 1.000f * adiff + 1.1250f * diff; 
				break;
			case 1: //small sharpen
				//a = _mm_set1_ps(-0.0625);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(0.625);
				af =-0.0625f * adiff - 0.1250f * diff;
				cf = 1.1250f * adiff + 1.2500f * diff;
				break;
			case 2: //nice sharpen
				//a = _mm_set1_ps(-0.125);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(0.75);
				af =-0.1250f * adiff - 0.2500f * diff;
				cf = 1.2500f * adiff + 1.5000f * diff;
				break;
			case 3: //higher 
				//a = _mm_set1_ps(-0.25);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(1.0);
				af =-0.2500f * adiff - 0.5000f * diff;
				cf = 1.5000f * adiff + 2.0000f * diff;
				break;
			case 4: //overkill sharpen
				//a = _mm_set1_ps(-0.5);
				//b =  _mm_set1_ps(0.5);
				//c = _mm_set1_ps(1.0);
				af =-0.5000f * adiff - 0.5000f * diff;
				cf = 2.0000f * adiff + 2.0000f * diff;
				break;
			case 5: //highest sharpen
				//a = _mm_set1_ps(-0.5);
				//b = _mm_set1_ps(0.0);
				//c = _mm_set1_ps(2.0);
				af =-0.5000f;
				cf = 2.0000f;
				break;
			}

			
			a = _mm_set1_ps(af);
			c = _mm_set1_ps(cf);

			zero_epi16 = _mm_set1_epi16(0);


			for(i=0; i<pixels8; i+=8)
			{
				__m128i mix_epi16;
				__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
				__m128i C_epi16 = _mm_load_si128((__m128i *)Cptr);
				__m128i D_epi16 = _mm_load_si128((__m128i *)Dptr);

				Aptr+=8;
				Bptr+=8;
				Cptr+=8;
				Dptr+=8;
				Eptr+=8;


				__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
				__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
				__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
																 
				__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
				__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
				__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);

				__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
				__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
				__m128 Daps = _mm_cvtepi32_ps(D_epi32a);

				__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
				__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
				__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);

				Baps = _mm_mul_ps(Baps, a);
				Caps = _mm_mul_ps(Caps, c);
				Daps = _mm_mul_ps(Daps, a);

				Bbps = _mm_mul_ps(Bbps, a);
				Cbps = _mm_mul_ps(Cbps, c);
				Dbps = _mm_mul_ps(Dbps, a);

				Baps = _mm_add_ps(Baps, Caps);
				Baps = _mm_add_ps(Baps, Daps);

				Bbps = _mm_add_ps(Bbps, Cbps);
				Bbps = _mm_add_ps(Bbps, Dbps);


				C_epi32a = _mm_cvtps_epi32(Baps);
				C_epi32b = _mm_cvtps_epi32(Bbps);


				C_epi32a = _mm_srai_epi32(C_epi32a,16);
				C_epi32b = _mm_srai_epi32(C_epi32b,16);

				mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);

				_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
			}
		}
		else
		{
			memcpy(output, Cptr, pixels*3*2);
		}
	}
}


void FastSharpeningBlurVW13A_sse2(short *Aptr,
						 short *Bptr,
						 short *Cptr,
						 short *Dptr,
						 short *Eptr,
						 int pitch,
						 int edgenear,
						 short *output, 
						 int pixels, 
						 float sharpness,
						 int resolution,
						 int channel_blend_type)
{
	int i=0,taps=1;
	__m128i zero_epi16;
	__m128 a,b,c;
	__m128i maskA_epi16 = _mm_set_epi16((short)-1,0,0,0, (short)-1,0,0,0);
	__m128i maskRGB_epi16 = _mm_set1_epi16((short)-1);

	float af,bf,cf;
	int FIRsize = 5;

	float diff = sharpness * 5.0f - (float)((int)(sharpness * 5.0f));
	float adiff = 1.0f - diff;

	maskRGB_epi16 = _mm_sub_epi16 (maskRGB_epi16, maskA_epi16);
	
	switch(resolution)
	{
	case DECODED_RESOLUTION_FULL:
	case DECODED_RESOLUTION_FULL_DEBAYER:
	case DECODED_RESOLUTION_HALF_HORIZONTAL:
		taps = 5;

		if(	channel_blend_type == BLEND_STACKED_ANAMORPHIC ||
			channel_blend_type == BLEND_LINE_INTERLEAVED ||
			channel_blend_type == BLEND_FREEVIEW)
		{
			taps = 3;
		}
		break;
	case DECODED_RESOLUTION_HALF:
	case DECODED_RESOLUTION_HALF_NODEBAYER:
	case DECODED_RESOLUTION_HALF_HORIZONTAL_DEBAYER:
	case DECODED_RESOLUTION_HALF_VERTICAL:
		taps = 3;
		
		if(	channel_blend_type == BLEND_STACKED_ANAMORPHIC ||
			channel_blend_type == BLEND_LINE_INTERLEAVED ||
			channel_blend_type == BLEND_FREEVIEW)
		{
			taps = 1;
		}
		break;
	case DECODED_RESOLUTION_QUARTER:
	case DECODED_RESOLUTION_LOWPASS_ONLY:
	case DECODED_RESOLUTION_QUARTER_NODEBAYER_SCALED:
		taps = 1;
		break;
	}



	if(sharpness < 0.0)
	{	if(taps == 5)
		{
			diff = -sharpness * 4.0f - (float)((int)(-sharpness * 4.0f));
			adiff = 1.0f - diff;

			switch(-1 + (int)(sharpness * 4.0f))
			{
				case -5://highest blur
					diff = 1.0f;
				case -4: //blur		
					FIRsize = 9;
					af = 1.0f / 9.0f * diff; 
					bf = (1.0f - af*2.0f) / 7.0f;
					if(edgenear)
					{
						FIRsize = 5;
						af = 0.2f; 
						bf = 0.2f; 
						cf = 0.2f;   
					}
					break;
					
				case -3: //blur	
					FIRsize = 7;
					af = 1.0f / 7.0f * diff; 
					bf = (1.0f - af*2.0f) / 5.0f;
					if(edgenear)
					{
						FIRsize = 5;
						af = 0.2f; 
						bf = 0.2f; 
						cf = 0.2f;   
					}
					break;
				case -2: //blur	
					FIRsize = 5;
					af = 0.00f * adiff + 0.125f * diff; 
					bf = 0.25f * adiff + 0.25f * diff; 
					cf = 0.50f * adiff + 0.25f * diff;   
					break;
				default:
				case -1: //blur	
					FIRsize = 5;
					af = 0.00f * adiff + 0.00f * diff; 
					bf = 0.00f * adiff + 0.25f * diff; 
					cf = 1.00f * adiff + 0.50f * diff;   
					break;
			}
		}
		else if(taps == 3)
		{
			diff = -sharpness;
			adiff = 1.0f - diff;
		
			FIRsize = 5;
			af = 0.00f * adiff + 0.125f * diff; 
			bf = 0.00f * adiff + 0.25f * diff; 
			cf = 1.00f * adiff + 0.25f * diff;   
			
		}
		else
		{
			memcpy(output, Cptr, pixels*3*2);
			FIRsize = 1;
		}

		switch(FIRsize)
		{
		case 9:
			{
				short *A2ptr = Aptr - (pitch>>1)*2;
				short *A1ptr = Aptr - (pitch>>1);
				short *E1ptr = Eptr + (pitch>>1);
				short *E2ptr = Eptr + (pitch>>1)*2;
				a = _mm_set1_ps(af);
				b = _mm_set1_ps(bf);

				zero_epi16 = _mm_set1_epi16(0);

				for(i=0; i<pixels*4; i+=8)
				{
					__m128i mix_epi16;
					__m128i A2_epi16 = _mm_load_si128((__m128i *)A2ptr);
					__m128i A1_epi16 = _mm_load_si128((__m128i *)A1ptr);
					__m128i A_epi16 = _mm_load_si128((__m128i *)Aptr);
					__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
					__m128i C_epi16 = _mm_load_si128((__m128i *)Cptr);
					__m128i D_epi16 = _mm_load_si128((__m128i *)Dptr);
					__m128i E_epi16 = _mm_load_si128((__m128i *)Eptr);
					__m128i E1_epi16 = _mm_load_si128((__m128i *)E1ptr);
					__m128i E2_epi16 = _mm_load_si128((__m128i *)E2ptr);

					A2ptr+=8;
					A1ptr+=8;
					Aptr+=8;
					Bptr+=8;
					Cptr+=8;
					Dptr+=8;
					Eptr+=8;
					E1ptr+=8;
					E2ptr+=8;

					__m128i A2_epi32a =  _mm_unpackhi_epi16(zero_epi16, A2_epi16);
					__m128i A1_epi32a =  _mm_unpackhi_epi16(zero_epi16, A1_epi16);
					__m128i A_epi32a =  _mm_unpackhi_epi16(zero_epi16, A_epi16);
					__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
					__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
					__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
					__m128i E_epi32a =  _mm_unpackhi_epi16(zero_epi16, E_epi16);
					__m128i E1_epi32a =  _mm_unpackhi_epi16(zero_epi16, E1_epi16);
					__m128i E2_epi32a =  _mm_unpackhi_epi16(zero_epi16, E2_epi16);
																	 
					__m128i A2_epi32b =  _mm_unpacklo_epi16(zero_epi16, A2_epi16);
					__m128i A1_epi32b =  _mm_unpacklo_epi16(zero_epi16, A1_epi16);
					__m128i A_epi32b =  _mm_unpacklo_epi16(zero_epi16, A_epi16);
					__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
					__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
					__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);
					__m128i E_epi32b =  _mm_unpacklo_epi16(zero_epi16, E_epi16);
					__m128i E1_epi32b =  _mm_unpacklo_epi16(zero_epi16, E1_epi16);
					__m128i E2_epi32b =  _mm_unpacklo_epi16(zero_epi16, E2_epi16);

					__m128 A2aps = _mm_cvtepi32_ps(A2_epi32a);
					__m128 A1aps = _mm_cvtepi32_ps(A1_epi32a);
					__m128 Aaps = _mm_cvtepi32_ps(A_epi32a);
					__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
					__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
					__m128 Daps = _mm_cvtepi32_ps(D_epi32a);
					__m128 Eaps = _mm_cvtepi32_ps(E_epi32a);
					__m128 E1aps = _mm_cvtepi32_ps(E1_epi32a);
					__m128 E2aps = _mm_cvtepi32_ps(E2_epi32a);

					__m128 A2bps = _mm_cvtepi32_ps(A2_epi32b);
					__m128 A1bps = _mm_cvtepi32_ps(A1_epi32b);
					__m128 Abps = _mm_cvtepi32_ps(A_epi32b);
					__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
					__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
					__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);
					__m128 Ebps = _mm_cvtepi32_ps(E_epi32b);
					__m128 E1bps = _mm_cvtepi32_ps(E1_epi32b);
					__m128 E2bps = _mm_cvtepi32_ps(E2_epi32b);



					A2aps = _mm_mul_ps(A2aps, a);
					A1aps = _mm_mul_ps(A1aps, b);
					Aaps = _mm_mul_ps(Aaps, b);
					Baps = _mm_mul_ps(Baps, b);
					Caps = _mm_mul_ps(Caps, b);
					Daps = _mm_mul_ps(Daps, b);
					Eaps = _mm_mul_ps(Eaps, b);
					E1aps = _mm_mul_ps(E1aps, b);
					E2aps = _mm_mul_ps(E2aps, a);

					A2bps = _mm_mul_ps(A2bps, a);
					A1bps = _mm_mul_ps(A1bps, b);
					Abps = _mm_mul_ps(Abps, b);
					Bbps = _mm_mul_ps(Bbps, b);
					Cbps = _mm_mul_ps(Cbps, b);
					Dbps = _mm_mul_ps(Dbps, b);
					Ebps = _mm_mul_ps(Ebps, b);
					E1bps = _mm_mul_ps(E1bps, b);
					E2bps = _mm_mul_ps(E2bps, a);

					Aaps = _mm_add_ps(Aaps, A2aps);
					Aaps = _mm_add_ps(Aaps, A1aps);
					Aaps = _mm_add_ps(Aaps, Baps);
					Aaps = _mm_add_ps(Aaps, Caps);
					Aaps = _mm_add_ps(Aaps, Daps);
					Aaps = _mm_add_ps(Aaps, Eaps);
					Aaps = _mm_add_ps(Aaps, E1aps);
					Aaps = _mm_add_ps(Aaps, E2aps);

					Abps = _mm_add_ps(Abps, A2bps);
					Abps = _mm_add_ps(Abps, A1bps);
					Abps = _mm_add_ps(Abps, Bbps);
					Abps = _mm_add_ps(Abps, Cbps);
					Abps = _mm_add_ps(Abps, Dbps);
					Abps = _mm_add_ps(Abps, Ebps);
					Abps = _mm_add_ps(Abps, E1bps);
					Abps = _mm_add_ps(Abps, E2bps);


					C_epi32a = _mm_cvtps_epi32(Aaps);
					C_epi32b = _mm_cvtps_epi32(Abps);


					C_epi32a = _mm_srai_epi32(C_epi32a,16);
					C_epi32b = _mm_srai_epi32(C_epi32b,16);

					mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);

					_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
				}
			}
			break;

		case 7:
			{
				short *A1ptr = Aptr - (pitch>>1);
				short *E1ptr = Eptr + (pitch>>1);
				a = _mm_set1_ps(af);
				b = _mm_set1_ps(bf);

				zero_epi16 = _mm_set1_epi16(0);

				for(i=0; i<pixels*4; i+=8)
				{
					__m128i mix_epi16;
					__m128i A1_epi16 = _mm_load_si128((__m128i *)A1ptr);
					__m128i A_epi16 = _mm_load_si128((__m128i *)Aptr);
					__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
					__m128i C_epi16 = _mm_load_si128((__m128i *)Cptr);
					__m128i D_epi16 = _mm_load_si128((__m128i *)Dptr);
					__m128i E_epi16 = _mm_load_si128((__m128i *)Eptr);
					__m128i E1_epi16 = _mm_load_si128((__m128i *)E1ptr);

					A1ptr+=8;
					Aptr+=8;
					Bptr+=8;
					Cptr+=8;
					Dptr+=8;
					Eptr+=8;
					E1ptr+=8;

					__m128i A1_epi32a =  _mm_unpackhi_epi16(zero_epi16, A1_epi16);
					__m128i A_epi32a =  _mm_unpackhi_epi16(zero_epi16, A_epi16);
					__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
					__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
					__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
					__m128i E_epi32a =  _mm_unpackhi_epi16(zero_epi16, E_epi16);
					__m128i E1_epi32a =  _mm_unpackhi_epi16(zero_epi16, E1_epi16);
																	 
					__m128i A1_epi32b =  _mm_unpacklo_epi16(zero_epi16, A1_epi16);
					__m128i A_epi32b =  _mm_unpacklo_epi16(zero_epi16, A_epi16);
					__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
					__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
					__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);
					__m128i E_epi32b =  _mm_unpacklo_epi16(zero_epi16, E_epi16);
					__m128i E1_epi32b =  _mm_unpacklo_epi16(zero_epi16, E1_epi16);

					__m128 A1aps = _mm_cvtepi32_ps(A1_epi32a);
					__m128 Aaps = _mm_cvtepi32_ps(A_epi32a);
					__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
					__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
					__m128 Daps = _mm_cvtepi32_ps(D_epi32a);
					__m128 Eaps = _mm_cvtepi32_ps(E_epi32a);
					__m128 E1aps = _mm_cvtepi32_ps(E1_epi32a);

					__m128 A1bps = _mm_cvtepi32_ps(A1_epi32b);
					__m128 Abps = _mm_cvtepi32_ps(A_epi32b);
					__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
					__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
					__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);
					__m128 Ebps = _mm_cvtepi32_ps(E_epi32b);
					__m128 E1bps = _mm_cvtepi32_ps(E1_epi32b);



					A1aps = _mm_mul_ps(A1aps, a);
					Aaps = _mm_mul_ps(Aaps, b);
					Baps = _mm_mul_ps(Baps, b);
					Caps = _mm_mul_ps(Caps, b);
					Daps = _mm_mul_ps(Daps, b);
					Eaps = _mm_mul_ps(Eaps, b);
					E1aps = _mm_mul_ps(E1aps, a);

					A1bps = _mm_mul_ps(A1bps, a);
					Abps = _mm_mul_ps(Abps, b);
					Bbps = _mm_mul_ps(Bbps, b);
					Cbps = _mm_mul_ps(Cbps, b);
					Dbps = _mm_mul_ps(Dbps, b);
					Ebps = _mm_mul_ps(Ebps, b);
					E1bps = _mm_mul_ps(E1bps, a);

					Aaps = _mm_add_ps(Aaps, A1aps);
					Aaps = _mm_add_ps(Aaps, Baps);
					Aaps = _mm_add_ps(Aaps, Caps);
					Aaps = _mm_add_ps(Aaps, Daps);
					Aaps = _mm_add_ps(Aaps, Eaps);
					Aaps = _mm_add_ps(Aaps, E1aps);

					Abps = _mm_add_ps(Abps, A1bps);
					Abps = _mm_add_ps(Abps, Bbps);
					Abps = _mm_add_ps(Abps, Cbps);
					Abps = _mm_add_ps(Abps, Dbps);
					Abps = _mm_add_ps(Abps, Ebps);
					Abps = _mm_add_ps(Abps, E1bps);


					C_epi32a = _mm_cvtps_epi32(Aaps);
					C_epi32b = _mm_cvtps_epi32(Abps);


					C_epi32a = _mm_srai_epi32(C_epi32a,16);
					C_epi32b = _mm_srai_epi32(C_epi32b,16);

					mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);

					_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
				}
			}
			break;
		case 5:
			{
				a = _mm_set1_ps(af);
				b = _mm_set1_ps(bf);
				c = _mm_set1_ps(cf);

				zero_epi16 = _mm_set1_epi16(0);

				for(i=0; i<pixels*4; i+=8)
				{
					__m128i mix_epi16;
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


					__m128i A_epi32a =  _mm_unpackhi_epi16(zero_epi16, A_epi16);
					__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
					__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
					__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
					__m128i E_epi32a =  _mm_unpackhi_epi16(zero_epi16, E_epi16);
																	 
					__m128i A_epi32b =  _mm_unpacklo_epi16(zero_epi16, A_epi16);
					__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
					__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
					__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);
					__m128i E_epi32b =  _mm_unpacklo_epi16(zero_epi16, E_epi16);

					__m128 Aaps = _mm_cvtepi32_ps(A_epi32a);
					__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
					__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
					__m128 Daps = _mm_cvtepi32_ps(D_epi32a);
					__m128 Eaps = _mm_cvtepi32_ps(E_epi32a);

					__m128 Abps = _mm_cvtepi32_ps(A_epi32b);
					__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
					__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
					__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);
					__m128 Ebps = _mm_cvtepi32_ps(E_epi32b);



					Aaps = _mm_mul_ps(Aaps, a);
					Baps = _mm_mul_ps(Baps, b);
					Caps = _mm_mul_ps(Caps, c);
					Daps = _mm_mul_ps(Daps, b);
					Eaps = _mm_mul_ps(Eaps, a);

					Abps = _mm_mul_ps(Abps, a);
					Bbps = _mm_mul_ps(Bbps, b);
					Cbps = _mm_mul_ps(Cbps, c);
					Dbps = _mm_mul_ps(Dbps, b);
					Ebps = _mm_mul_ps(Ebps, a);

					Aaps = _mm_add_ps(Aaps, Baps);
					Aaps = _mm_add_ps(Aaps, Caps);
					Aaps = _mm_add_ps(Aaps, Daps);
					Aaps = _mm_add_ps(Aaps, Eaps);

					Abps = _mm_add_ps(Abps, Bbps);
					Abps = _mm_add_ps(Abps, Cbps);
					Abps = _mm_add_ps(Abps, Dbps);
					Abps = _mm_add_ps(Abps, Ebps);


					C_epi32a = _mm_cvtps_epi32(Aaps);
					C_epi32b = _mm_cvtps_epi32(Abps);


					C_epi32a = _mm_srai_epi32(C_epi32a,16);
					C_epi32b = _mm_srai_epi32(C_epi32b,16);

					mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);

					_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
				}
			}
			break;
		}
	}
	else
	{
		if(taps == 5)
		{
			switch((int)(sharpness * 5.0))
			{
			case 0:
			default:
				af = 0.000f * adiff - 0.0625f * diff;
				bf = 0.000f * adiff + 0.2500f * diff;
				cf = 1.000f * adiff + 0.6250f * diff;
				break;
			case 1: //small sharpen
				//a = _mm_set1_ps(-0.0625);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(0.625);
				af =-0.0625f * adiff - 0.1250f * diff;
				bf = 0.2500f * adiff + 0.2500f * diff;
				cf = 0.6250f * adiff + 0.7500f * diff;
				break;
			case 2: //nice sharpen
				//a = _mm_set1_ps(-0.125);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(0.75);
				af =-0.1250f * adiff - 0.2500f * diff;
				bf = 0.2500f * adiff + 0.2500f * diff;
				cf = 0.7500f * adiff + 1.0000f * diff;
				break;
			case 3: //higher 
				//a = _mm_set1_ps(-0.25);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(1.0);
				af =-0.2500f * adiff - 0.5000f * diff;
				bf = 0.2500f * adiff + 0.5000f * diff;
				cf = 1.0000f * adiff + 1.0000f * diff;
				break;
			case 4: //overkill sharpen
				//a = _mm_set1_ps(-0.5);
				//b =  _mm_set1_ps(0.5);
				//c = _mm_set1_ps(1.0);
				af =-0.5000f * adiff - 0.5000f * diff;
				bf = 0.5000f * adiff + 0.0000f * diff;
				cf = 1.0000f * adiff + 2.0000f * diff;
				break;
			case 5: //highest sharpen
				//a = _mm_set1_ps(-0.5);
				//b = _mm_set1_ps(0.0);
				//c = _mm_set1_ps(2.0);
				af =-0.5000f;
				bf = 0.0000f;
				cf = 2.0000f;
				break;
			}

			
			a = _mm_set1_ps(af);
			b = _mm_set1_ps(bf);
			c = _mm_set1_ps(cf);

			zero_epi16 = _mm_set1_epi16(0);

			/*Bset = _mm_set1_epi16(B);
			Cset = _mm_set1_epi16(C);

			shiftsse2 = shift - prescale;
			if(preshift)
			{
				Bset = _mm_srai_epi16(Bset, preshift);
				Cset = _mm_srai_epi16(Cset, preshift);
				shiftsse2 -= preshift;
			}
			*/

			for(i=0; i<pixels*4; i+=8)
			{
				__m128i mix_epi16;
				__m128i tmp_epi16;
				__m128i A_epi16 = _mm_load_si128((__m128i *)Aptr);
				__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
				__m128i C_epi16 = _mm_load_si128((__m128i *)Cptr);
				__m128i D_epi16 = _mm_load_si128((__m128i *)Dptr);
				__m128i E_epi16 = _mm_load_si128((__m128i *)Eptr);

				tmp_epi16 = C_epi16;

				Aptr+=8;
				Bptr+=8;
				Cptr+=8;
				Dptr+=8;
				Eptr+=8;


				__m128i A_epi32a =  _mm_unpackhi_epi16(zero_epi16, A_epi16);
				__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
				__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
				__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
				__m128i E_epi32a =  _mm_unpackhi_epi16(zero_epi16, E_epi16);
																 
				__m128i A_epi32b =  _mm_unpacklo_epi16(zero_epi16, A_epi16);
				__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
				__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
				__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);
				__m128i E_epi32b =  _mm_unpacklo_epi16(zero_epi16, E_epi16);

				__m128 Aaps = _mm_cvtepi32_ps(A_epi32a);
				__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
				__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
				__m128 Daps = _mm_cvtepi32_ps(D_epi32a);
				__m128 Eaps = _mm_cvtepi32_ps(E_epi32a);

				__m128 Abps = _mm_cvtepi32_ps(A_epi32b);
				__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
				__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
				__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);
				__m128 Ebps = _mm_cvtepi32_ps(E_epi32b);



				Aaps = _mm_mul_ps(Aaps, a);
				Baps = _mm_mul_ps(Baps, b);
				Caps = _mm_mul_ps(Caps, c);
				Daps = _mm_mul_ps(Daps, b);
				Eaps = _mm_mul_ps(Eaps, a);

				Abps = _mm_mul_ps(Abps, a);
				Bbps = _mm_mul_ps(Bbps, b);
				Cbps = _mm_mul_ps(Cbps, c);
				Dbps = _mm_mul_ps(Dbps, b);
				Ebps = _mm_mul_ps(Ebps, a);

				Aaps = _mm_add_ps(Aaps, Baps);
				Aaps = _mm_add_ps(Aaps, Caps);
				Aaps = _mm_add_ps(Aaps, Daps);
				Aaps = _mm_add_ps(Aaps, Eaps);

				Abps = _mm_add_ps(Abps, Bbps);
				Abps = _mm_add_ps(Abps, Cbps);
				Abps = _mm_add_ps(Abps, Dbps);
				Abps = _mm_add_ps(Abps, Ebps);


				C_epi32a = _mm_cvtps_epi32(Aaps);
				C_epi32b = _mm_cvtps_epi32(Abps);


				C_epi32a = _mm_srai_epi32(C_epi32a,16);
				C_epi32b = _mm_srai_epi32(C_epi32b,16);

				mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);


				tmp_epi16 = _mm_and_si128(tmp_epi16, maskA_epi16);
				mix_epi16 = _mm_and_si128(mix_epi16, maskRGB_epi16);

				mix_epi16 = _mm_add_epi16 (mix_epi16, tmp_epi16);


				_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
			}
		}
		else if(taps == 3)
		{
			switch((int)(sharpness * 5.0))
			{
			case 0:
			default:
				af = 0.000f * adiff - 0.0625f * diff;
				cf = 1.000f * adiff + 1.1250f * diff;
				break;
			case 1: //small sharpen
				//a = _mm_set1_ps(-0.0625);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(0.625);
				af =-0.0625f * adiff - 0.1250f * diff;
				cf = 1.1250f * adiff + 1.2500f * diff;
				break;
			case 2: //nice sharpen
				//a = _mm_set1_ps(-0.125);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(0.75);
				af =-0.1250f * adiff - 0.2500f * diff;
				cf = 1.2500f * adiff + 1.5000f * diff;
				break;
			case 3: //higher 
				//a = _mm_set1_ps(-0.25);
				//b = _mm_set1_ps(0.25);
				//c = _mm_set1_ps(1.0);
				af =-0.2500f * adiff - 0.5000f * diff;
				cf = 1.5000f * adiff + 2.0000f * diff;
				break;
			case 4: //overkill sharpen
				//a = _mm_set1_ps(-0.5);
				//b =  _mm_set1_ps(0.5);
				//c = _mm_set1_ps(1.0);
				af =-0.5000f * adiff - 0.5000f * diff;
				cf = 2.0000f * adiff + 2.0000f * diff;
				break;
			case 5: //highest sharpen
				//a = _mm_set1_ps(-0.5);
				//b = _mm_set1_ps(0.0);
				//c = _mm_set1_ps(2.0);
				af =-0.5000f;
				cf = 2.0000f;
				break;
			}

			
			a = _mm_set1_ps(af);
			c = _mm_set1_ps(cf);

			zero_epi16 = _mm_set1_epi16(0);


			for(i=0; i<pixels*4; i+=8)
			{
				__m128i mix_epi16;
				__m128i B_epi16 = _mm_load_si128((__m128i *)Bptr);
				__m128i C_epi16 = _mm_load_si128((__m128i *)Cptr);
				__m128i D_epi16 = _mm_load_si128((__m128i *)Dptr);

				__m128i tmp_epi16 = C_epi16;

				Aptr+=8;
				Bptr+=8;
				Cptr+=8;
				Dptr+=8;
				Eptr+=8;


				__m128i B_epi32a =  _mm_unpackhi_epi16(zero_epi16, B_epi16);
				__m128i C_epi32a =  _mm_unpackhi_epi16(zero_epi16, C_epi16);
				__m128i D_epi32a =  _mm_unpackhi_epi16(zero_epi16, D_epi16);
																 
				__m128i B_epi32b =  _mm_unpacklo_epi16(zero_epi16, B_epi16);
				__m128i C_epi32b =  _mm_unpacklo_epi16(zero_epi16, C_epi16);
				__m128i D_epi32b =  _mm_unpacklo_epi16(zero_epi16, D_epi16);

				__m128 Baps = _mm_cvtepi32_ps(B_epi32a);
				__m128 Caps = _mm_cvtepi32_ps(C_epi32a);
				__m128 Daps = _mm_cvtepi32_ps(D_epi32a);

				__m128 Bbps = _mm_cvtepi32_ps(B_epi32b);
				__m128 Cbps = _mm_cvtepi32_ps(C_epi32b);
				__m128 Dbps = _mm_cvtepi32_ps(D_epi32b);

				Baps = _mm_mul_ps(Baps, a);
				Caps = _mm_mul_ps(Caps, c);
				Daps = _mm_mul_ps(Daps, a);

				Bbps = _mm_mul_ps(Bbps, a);
				Cbps = _mm_mul_ps(Cbps, c);
				Dbps = _mm_mul_ps(Dbps, a);

				Baps = _mm_add_ps(Baps, Caps);
				Baps = _mm_add_ps(Baps, Daps);

				Bbps = _mm_add_ps(Bbps, Cbps);
				Bbps = _mm_add_ps(Bbps, Dbps);


				C_epi32a = _mm_cvtps_epi32(Baps);
				C_epi32b = _mm_cvtps_epi32(Bbps);


				C_epi32a = _mm_srai_epi32(C_epi32a,16);
				C_epi32b = _mm_srai_epi32(C_epi32b,16);

				mix_epi16 = _mm_packs_epi32(C_epi32b,C_epi32a);
				

				tmp_epi16 = _mm_and_si128(tmp_epi16, maskA_epi16);
				mix_epi16 = _mm_and_si128(mix_epi16, maskRGB_epi16);

				mix_epi16 = _mm_add_epi16 (mix_epi16, tmp_epi16);


				_mm_storeu_si128((__m128i *)output, mix_epi16); output+=8;
			}
		}
		else
		{
			memcpy(output, Cptr, pixels*3*2);
		}
	}
}


void ColorDifference2Bayer_sse2(int width,
						   unsigned short *srcptr,
						   int bayer_pitch,
						   int bayer_format)
{
	int x;
	//int i;
	unsigned short *bayerptr,*G,*RG,*BG,*GD,*lineA16,*lineB16;
	unsigned short buffer[16384];								// was 8192 - could not handle 4.5K RAW

	lineA16 = buffer;
	lineB16 = lineA16 + bayer_pitch/2;

	bayerptr = srcptr;
	G = bayerptr;
	RG = G + bayer_pitch/4;
	BG = RG + bayer_pitch/4;
	GD = BG + bayer_pitch/4;


	x = 0;
	__m128i gggggggg,ggggggg1,ggggggg2,rgrgrgrg,bgbgbgbg,gdgdgdgd;
	__m128i rrrrrrrr,bbbbbbbb;
	__m128i mid8192 = _mm_set1_epi16(8192);
	//__m128i mid16384 = _mm_set1_epi16(16384);
	//__m128i mid32768 = _mm_set1_epi16(32768);

	__m128i overflowprotectRGB_epi16 = _mm_set1_epi16(0x7fff-0x3fff);
	int sse2width = width & 0xfff8;

	for(; x<sse2width; x+=8) //TODO SSE version
	{
		gggggggg = _mm_loadu_si128((__m128i *)G); G+=8;
		rgrgrgrg = _mm_loadu_si128((__m128i *)RG); RG+=8;
		bgbgbgbg = _mm_loadu_si128((__m128i *)BG); BG+=8;
		gdgdgdgd = _mm_loadu_si128((__m128i *)GD); GD+=8;


		gggggggg = _mm_srli_epi16(gggggggg, 2);// 0-16383 14bit unsigned
		rgrgrgrg = _mm_srli_epi16(rgrgrgrg, 2);// 14bit unsigned
		bgbgbgbg = _mm_srli_epi16(bgbgbgbg, 2);// 14bit unsigned
		gdgdgdgd = _mm_srli_epi16(gdgdgdgd, 2);// 14bit unsigned

		gdgdgdgd = _mm_subs_epi16(gdgdgdgd, mid8192);// -8191 to 8191 14bit signed

		rrrrrrrr = _mm_subs_epi16(rgrgrgrg, mid8192);// -8191 to 8191 14bit signed
		rrrrrrrr = _mm_slli_epi16(rrrrrrrr, 1);		// -16382 to 16382 15bit signed
		rrrrrrrr = _mm_adds_epi16(rrrrrrrr, gggggggg); // -16382 to 32767

		bbbbbbbb = _mm_subs_epi16(bgbgbgbg, mid8192);// -8191 to 8191 14bit signed
		bbbbbbbb = _mm_slli_epi16(bbbbbbbb, 1);		// -16382 to 16382 15bit signed
		bbbbbbbb = _mm_adds_epi16(bbbbbbbb, gggggggg); // -16382 to 32767

		ggggggg1 = _mm_adds_epi16(gggggggg, gdgdgdgd);// -8191 to 8191 14bit signed

		ggggggg2 = _mm_subs_epi16(gggggggg, gdgdgdgd);// -8191 to 8191 14bit signed

		//limit to 0 to 16383
		rrrrrrrr = _mm_adds_epi16(rrrrrrrr, overflowprotectRGB_epi16);
		rrrrrrrr = _mm_subs_epu16(rrrrrrrr, overflowprotectRGB_epi16);
		bbbbbbbb = _mm_adds_epi16(bbbbbbbb, overflowprotectRGB_epi16);
		bbbbbbbb = _mm_subs_epu16(bbbbbbbb, overflowprotectRGB_epi16);
		ggggggg1 = _mm_adds_epi16(ggggggg1, overflowprotectRGB_epi16);
		ggggggg1 = _mm_subs_epu16(ggggggg1, overflowprotectRGB_epi16);
		ggggggg2 = _mm_adds_epi16(ggggggg2, overflowprotectRGB_epi16);
		ggggggg2 = _mm_subs_epu16(ggggggg2, overflowprotectRGB_epi16);

		rrrrrrrr = _mm_slli_epi16(rrrrrrrr, 2); // restore to 0 to 65535
		bbbbbbbb = _mm_slli_epi16(bbbbbbbb, 2); // restore to 0 to 65535
		ggggggg1 = _mm_slli_epi16(ggggggg1, 2); // restore to 0 to 65535
		ggggggg2 = _mm_slli_epi16(ggggggg2, 2); // restore to 0 to 65535

		switch(bayer_format)
		{
		case BAYER_FORMAT_RED_GRN: //Red-grn phase
			_mm_storeu_si128((__m128i *)lineA16, _mm_unpacklo_epi16(rrrrrrrr,ggggggg1)); lineA16+=8;
			_mm_storeu_si128((__m128i *)lineA16, _mm_unpackhi_epi16(rrrrrrrr,ggggggg1)); lineA16+=8;
			_mm_storeu_si128((__m128i *)lineB16, _mm_unpacklo_epi16(ggggggg2,bbbbbbbb)); lineB16+=8;
			_mm_storeu_si128((__m128i *)lineB16, _mm_unpackhi_epi16(ggggggg2,bbbbbbbb)); lineB16+=8;
			break;
		case BAYER_FORMAT_GRN_RED:// grn-red
			_mm_storeu_si128((__m128i *)lineA16, _mm_unpacklo_epi16(ggggggg1,rrrrrrrr)); lineA16+=8;
			_mm_storeu_si128((__m128i *)lineA16, _mm_unpackhi_epi16(ggggggg1,rrrrrrrr)); lineA16+=8;
			_mm_storeu_si128((__m128i *)lineB16, _mm_unpacklo_epi16(bbbbbbbb,ggggggg2)); lineB16+=8;
			_mm_storeu_si128((__m128i *)lineB16, _mm_unpackhi_epi16(bbbbbbbb,ggggggg2)); lineB16+=8;
			break;
		case BAYER_FORMAT_GRN_BLU:
			_mm_storeu_si128((__m128i *)lineA16, _mm_unpacklo_epi16(ggggggg1,bbbbbbbb)); lineA16+=8;
			_mm_storeu_si128((__m128i *)lineA16, _mm_unpackhi_epi16(ggggggg1,bbbbbbbb)); lineA16+=8;
			_mm_storeu_si128((__m128i *)lineB16, _mm_unpacklo_epi16(rrrrrrrr,ggggggg2)); lineB16+=8;
			_mm_storeu_si128((__m128i *)lineB16, _mm_unpackhi_epi16(rrrrrrrr,ggggggg2)); lineB16+=8;
			break;
		case BAYER_FORMAT_BLU_GRN:
			_mm_storeu_si128((__m128i *)lineA16, _mm_unpacklo_epi16(bbbbbbbb,ggggggg1)); lineA16+=8;
			_mm_storeu_si128((__m128i *)lineA16, _mm_unpackhi_epi16(bbbbbbbb,ggggggg1)); lineA16+=8;
			_mm_storeu_si128((__m128i *)lineB16, _mm_unpacklo_epi16(ggggggg2,rrrrrrrr)); lineB16+=8;
			_mm_storeu_si128((__m128i *)lineB16, _mm_unpackhi_epi16(ggggggg2,rrrrrrrr)); lineB16+=8;
			break;
		}
	}

	for(; x<width; x++)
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
			*lineA16++ = r;
			*lineA16++ = g1;
			*lineB16++ = g2;
			*lineB16++ = b;
			break;
		case BAYER_FORMAT_GRN_RED:// grn-red
			*lineA16++ = g1;
			*lineA16++ = r;
			*lineB16++ = b;
			*lineB16++ = g2;
			break;
		case BAYER_FORMAT_GRN_BLU:
			*lineA16++ = g1;
			*lineA16++ = b;
			*lineB16++ = r;
			*lineB16++ = g2;
			break;
		case BAYER_FORMAT_BLU_GRN:
			*lineA16++ = b;
			*lineA16++ = g1;
			*lineB16++ = g2;
			*lineB16++ = r;
			break;
		}
	}

	memcpy(bayerptr, buffer, bayer_pitch*2);
}


} /* extern "C" */
#endif /* CFHD_HAS_X86_SSE2 */
