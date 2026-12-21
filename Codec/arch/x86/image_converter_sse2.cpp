/*! @file image_converter_sse2.cpp
*
*  @brief x86 SSE2 kernels separated from ConvertLib/ImageConverter.cpp.
*/

#include "cfhd_simd.h"

#if CFHD_HAS_X86_SSE2

#include <emmintrin.h>
#include <stdint.h>

extern "C" void Convert8bitRGBAToNV12_row_sse2(
	uint8_t *src_row_ptr, uint8_t *src_row_ptr_next,
	uint8_t *dst_luma_row_ptr, uint8_t *dst_luma_row_ptr_next,
	uint8_t *dst_chroma_row_ptr, uint32_t pixWidth,
	uint32_t rIndex, uint32_t gIndex, uint32_t bIndex,
	uint16_t C_yr, uint16_t C_yg, uint16_t C_yb,
	uint16_t C_ur, uint16_t C_ug, uint16_t C_ub,
	uint16_t C_vr, uint16_t C_vg, uint16_t C_vb,
	uint16_t luma_offset, uint16_t chroma_offset, uint32_t precision)
{
	uint8_t *luma_ptr, *luma_ptr_next, *chroma_ptr, *src_ptr, *src_ptr_next;

	__m128i bThisRowFront128, bNextRowFront128, gThisRowFront128, gNextRowFront128, rThisRowFront128, rNextRowFront128,
			bThisRowBack128, bNextRowBack128, gThisRowBack128, gNextRowBack128, rThisRowBack128, rNextRowBack128,
			yThisRowFront128, yNextRowFront128, uThisRowFront128, uNextRowFront128, vThisRowFront128, vNextRowFront128,
			yThisRowBack128, yNextRowBack128, uThisRowBack128, uNextRowBack128, vThisRowBack128, vNextRowBack128,
			uAFront128, uABack128, uBFront128, uBBack128, vAFront128, vABack128, vBFront128, vBBack128, uvFront128, uvBack128,
			C_yb128, C_yg128, C_yr128, C_ub128, C_ug128, C_ur128, C_vb128, C_vg128, C_vr128,
			lumaOffset128, chromaOffset128, one128, uSubsampleAndMask128, vSubsampleAndMask128;

	__m128i *yThisPtr128, *yNextPtr128, *uvPtr128;
			
	const uint32_t sseBitePerIteration = 16; // process 16 pixels per iteration - THIS SHOULD NEVER CHANGE AS THIS IMPLEMENTATION DEPENDS UPON THIS VALUE BEING 16!!!!!!!
	const uint32_t ssePortion = pixWidth - (pixWidth%sseBitePerIteration);

	//these 128 values will never change, so we can load them here
	C_yr128 = _mm_set1_epi16(C_yr);
	C_yg128 = _mm_set1_epi16(C_yg);
	C_yb128 = _mm_set1_epi16(C_yb);
	
	C_ur128 = _mm_set1_epi16(-C_ur);
	C_ug128 = _mm_set1_epi16(-C_ug);
	C_ub128 = _mm_set1_epi16(C_ub);
	
	C_vr128 = _mm_set1_epi16(C_vr);
	C_vg128 = _mm_set1_epi16(-C_vg);
	C_vb128 = _mm_set1_epi16(-C_vb);
	
	

	lumaOffset128 = _mm_set1_epi16(luma_offset);

	chromaOffset128 = _mm_set1_epi16(chroma_offset);

	one128 = _mm_set1_epi16(1);

	uSubsampleAndMask128 = _mm_set_epi16(UINT16_MAX, 0, UINT16_MAX, 0, UINT16_MAX, 0, UINT16_MAX, 0);
	vSubsampleAndMask128 = _mm_set_epi16(0, UINT16_MAX, 0, UINT16_MAX, 0, UINT16_MAX, 0, UINT16_MAX);
	
	uint32_t column;

	// Process 16 columns per iteration
	for (column = 0; column < ssePortion; column += sseBitePerIteration)
	{
		// get to the necessary point in the buffers
		src_ptr = reinterpret_cast<uint8_t *>(src_row_ptr + (column * 4));
		src_ptr_next = reinterpret_cast<uint8_t *>(src_row_ptr_next + (column * 4));
		luma_ptr = dst_luma_row_ptr + column;
		luma_ptr_next = dst_luma_row_ptr_next + column;
		chroma_ptr = dst_chroma_row_ptr + column;

		yThisPtr128 = (__m128i*)luma_ptr;
		yNextPtr128 = (__m128i*)luma_ptr_next;
		uvPtr128    = (__m128i*)chroma_ptr;

		// clear out these values
		yThisRowFront128 = yNextRowFront128 = uThisRowFront128 = uNextRowFront128 = vThisRowFront128 = vNextRowFront128 = 
		yThisRowBack128 = yNextRowBack128 = uThisRowBack128 = uNextRowBack128 = vThisRowBack128 = vNextRowBack128 = _mm_setzero_si128();

		// load up the [0, 255] b values of the 16 pixels of this row, and then the next row
		bThisRowFront128 = _mm_set_epi16(*(src_ptr      + bIndex + 0), *(src_ptr      + bIndex + 4), *(src_ptr      + bIndex + 8), *(src_ptr      + bIndex + 12), *(src_ptr      + bIndex + 16), *(src_ptr      + bIndex + 20), *(src_ptr      + bIndex + 24), *(src_ptr      + bIndex + 28));
		bThisRowBack128  = _mm_set_epi16(*(src_ptr      + bIndex + 32), *(src_ptr      + bIndex + 36), *(src_ptr      + bIndex + 40), *(src_ptr      + bIndex + 44), *(src_ptr      + bIndex + 48), *(src_ptr      + bIndex + 52), *(src_ptr      + bIndex + 56), *(src_ptr      + bIndex + 60));
		bNextRowFront128 = _mm_set_epi16(*(src_ptr_next + bIndex + 0), *(src_ptr_next + bIndex + 4), *(src_ptr_next + bIndex + 8), *(src_ptr_next + bIndex + 12), *(src_ptr_next + bIndex + 16), *(src_ptr_next + bIndex + 20), *(src_ptr_next + bIndex + 24), *(src_ptr_next + bIndex + 28));
		bNextRowBack128  = _mm_set_epi16(*(src_ptr_next + bIndex + 32), *(src_ptr_next + bIndex + 36), *(src_ptr_next + bIndex + 40), *(src_ptr_next + bIndex + 44), *(src_ptr_next + bIndex + 48), *(src_ptr_next + bIndex + 52), *(src_ptr_next + bIndex + 56), *(src_ptr_next + bIndex + 60));
		
		// load up the [0, 255] g values of the 16 pixels of this row, and then the next row
		gThisRowFront128 = _mm_set_epi16(*(src_ptr      + gIndex + 0), *(src_ptr      + gIndex + 4), *(src_ptr      + gIndex + 8), *(src_ptr      + gIndex + 12), *(src_ptr      + gIndex + 16), *(src_ptr      + gIndex + 20), *(src_ptr      + gIndex + 24), *(src_ptr      + gIndex + 28));
		gThisRowBack128  = _mm_set_epi16(*(src_ptr      + gIndex + 32), *(src_ptr      + gIndex + 36), *(src_ptr      + gIndex + 40), *(src_ptr      + gIndex + 44), *(src_ptr      + gIndex + 48), *(src_ptr      + gIndex + 52), *(src_ptr      + gIndex + 56), *(src_ptr      + gIndex + 60));
		gNextRowFront128 = _mm_set_epi16(*(src_ptr_next + gIndex + 0), *(src_ptr_next + gIndex + 4), *(src_ptr_next + gIndex + 8), *(src_ptr_next + gIndex + 12), *(src_ptr_next + gIndex + 16), *(src_ptr_next + gIndex + 20), *(src_ptr_next + gIndex + 24), *(src_ptr_next + gIndex + 28));
		gNextRowBack128  = _mm_set_epi16(*(src_ptr_next + gIndex + 32), *(src_ptr_next + gIndex + 36), *(src_ptr_next + gIndex + 40), *(src_ptr_next + gIndex + 44), *(src_ptr_next + gIndex + 48), *(src_ptr_next + gIndex + 52), *(src_ptr_next + gIndex + 56), *(src_ptr_next + gIndex + 60));
		
		// load up the [0, 255] r values of the 16 pixels of this row, and then the next row
		rThisRowFront128 = _mm_set_epi16(*(src_ptr      + rIndex + 0), *(src_ptr      + rIndex + 4), *(src_ptr      + rIndex + 8), *(src_ptr      + rIndex + 12), *(src_ptr      + rIndex + 16), *(src_ptr      + rIndex + 20), *(src_ptr      + rIndex + 24), *(src_ptr      + rIndex + 28));
		rThisRowBack128  = _mm_set_epi16(*(src_ptr      + rIndex + 32), *(src_ptr      + rIndex + 36), *(src_ptr      + rIndex + 40), *(src_ptr      + rIndex + 44), *(src_ptr      + rIndex + 48), *(src_ptr      + rIndex + 52), *(src_ptr      + rIndex + 56), *(src_ptr      + rIndex + 60));
		rNextRowFront128 = _mm_set_epi16(*(src_ptr_next + rIndex + 0), *(src_ptr_next + rIndex + 4), *(src_ptr_next + rIndex + 8), *(src_ptr_next + rIndex + 12), *(src_ptr_next + rIndex + 16), *(src_ptr_next + rIndex + 20), *(src_ptr_next + rIndex + 24), *(src_ptr_next + rIndex + 28));
		rNextRowBack128  = _mm_set_epi16(*(src_ptr_next + rIndex + 32), *(src_ptr_next + rIndex + 36), *(src_ptr_next + rIndex + 40), *(src_ptr_next + rIndex + 44), *(src_ptr_next + rIndex + 48), *(src_ptr_next + rIndex + 52), *(src_ptr_next + rIndex + 56), *(src_ptr_next + rIndex + 60));
		
		// add one to everyone we just set to get the range to [1, 256]
		bThisRowFront128  = _mm_add_epi16(bThisRowFront128, one128);
		bThisRowBack128   = _mm_add_epi16(bThisRowBack128, one128);
		bNextRowFront128  = _mm_add_epi16(bNextRowFront128, one128);
		bNextRowBack128  = _mm_add_epi16(bNextRowBack128, one128);

		gThisRowFront128  = _mm_add_epi16(gThisRowFront128, one128);
		gThisRowBack128   = _mm_add_epi16(gThisRowBack128, one128);
		gNextRowFront128  = _mm_add_epi16(gNextRowFront128, one128);
		gNextRowBack128  = _mm_add_epi16(gNextRowBack128, one128);

		rThisRowFront128  = _mm_add_epi16(rThisRowFront128, one128);
		rThisRowBack128   = _mm_add_epi16(rThisRowBack128, one128);
		rNextRowFront128  = _mm_add_epi16(rNextRowFront128, one128);
		rNextRowBack128  = _mm_add_epi16(rNextRowBack128, one128);
		
		// Compute Y, front, back, this and next
		// -----------------------------------------------------------------------------------------------------------------------------------------------------

		// perform a mulhi with the respective coefficient on each to perform "discrete normalization" using the current 'precision', accumulate the result in Y
		yThisRowFront128 = _mm_adds_epi16(yThisRowFront128, _mm_mulhi_epu16(bThisRowFront128, C_yb128));
		yThisRowFront128 = _mm_adds_epi16(yThisRowFront128, _mm_mulhi_epu16(gThisRowFront128, C_yg128));
		yThisRowFront128 = _mm_adds_epi16(yThisRowFront128, _mm_mulhi_epu16(rThisRowFront128, C_yr128));

		yThisRowBack128 = _mm_adds_epi16(yThisRowBack128, _mm_mulhi_epu16(bThisRowBack128, C_yb128));
		yThisRowBack128 = _mm_adds_epi16(yThisRowBack128, _mm_mulhi_epu16(gThisRowBack128, C_yg128));
		yThisRowBack128 = _mm_adds_epi16(yThisRowBack128, _mm_mulhi_epu16(rThisRowBack128, C_yr128));
		
		yNextRowFront128 = _mm_adds_epi16(yNextRowFront128, _mm_mulhi_epu16(bNextRowFront128, C_yb128));
		yNextRowFront128 = _mm_adds_epi16(yNextRowFront128, _mm_mulhi_epu16(gNextRowFront128, C_yg128));
		yNextRowFront128 = _mm_adds_epi16(yNextRowFront128, _mm_mulhi_epu16(rNextRowFront128, C_yr128));

		yNextRowBack128 = _mm_adds_epi16(yNextRowBack128, _mm_mulhi_epu16(bNextRowBack128, C_yb128));
		yNextRowBack128 = _mm_adds_epi16(yNextRowBack128, _mm_mulhi_epu16(gNextRowBack128, C_yg128));
		yNextRowBack128 = _mm_adds_epi16(yNextRowBack128, _mm_mulhi_epu16(rNextRowBack128, C_yr128));

		// tack on the luma offset
		yThisRowFront128 = _mm_adds_epu16(yThisRowFront128, lumaOffset128);
		yThisRowBack128 = _mm_adds_epu16(yThisRowBack128, lumaOffset128);

		yNextRowFront128 = _mm_adds_epu16(yNextRowFront128, lumaOffset128);
		yNextRowBack128 = _mm_adds_epu16(yNextRowBack128, lumaOffset128);

		// Compute U, front, back, this and next
		// -----------------------------------------------------------------------------------------------------------------------------------------------------

		// perform a mulhi with the respective coefficient on each to perform "discrete normalization" using the current 'precision', accumulate the result in U
		uThisRowFront128 = _mm_adds_epi16(uThisRowFront128, _mm_mulhi_epi16(bThisRowFront128, C_ub128));
		uThisRowFront128 = _mm_adds_epi16(uThisRowFront128, _mm_mulhi_epi16(gThisRowFront128, C_ug128));
		uThisRowFront128 = _mm_adds_epi16(uThisRowFront128, _mm_mulhi_epi16(rThisRowFront128, C_ur128));

		uThisRowBack128 = _mm_adds_epi16(uThisRowBack128, _mm_mulhi_epi16(bThisRowBack128, C_ub128));
		uThisRowBack128 = _mm_adds_epi16(uThisRowBack128, _mm_mulhi_epi16(gThisRowBack128, C_ug128));
		uThisRowBack128 = _mm_adds_epi16(uThisRowBack128, _mm_mulhi_epi16(rThisRowBack128, C_ur128));
		
		uNextRowFront128 = _mm_adds_epi16(uNextRowFront128, _mm_mulhi_epi16(bNextRowFront128, C_ub128));
		uNextRowFront128 = _mm_adds_epi16(uNextRowFront128, _mm_mulhi_epi16(gNextRowFront128, C_ug128));
		uNextRowFront128 = _mm_adds_epi16(uNextRowFront128, _mm_mulhi_epi16(rNextRowFront128, C_ur128));

		uNextRowBack128 = _mm_adds_epi16(uNextRowBack128, _mm_mulhi_epi16(bNextRowBack128, C_ub128));
		uNextRowBack128 = _mm_adds_epi16(uNextRowBack128, _mm_mulhi_epi16(gNextRowBack128, C_ug128));
		uNextRowBack128 = _mm_adds_epi16(uNextRowBack128, _mm_mulhi_epi16(rNextRowBack128, C_ur128));

		// tack on the chroma offset
		uThisRowFront128 = _mm_adds_epi16(uThisRowFront128, chromaOffset128);
		uThisRowBack128 = _mm_adds_epi16(uThisRowBack128, chromaOffset128);

		uNextRowFront128 = _mm_adds_epi16(uNextRowFront128, chromaOffset128);
		uNextRowBack128 = _mm_adds_epi16(uNextRowBack128, chromaOffset128);
		
		// Compute V, front, back, this and next
		// -----------------------------------------------------------------------------------------------------------------------------------------------------

		// perform a mulhi with the respective coefficient on each to perform "discrete normalization" using the current 'precision', accumulate the result in U
		vThisRowFront128 = _mm_adds_epi16(vThisRowFront128, _mm_mulhi_epi16(bThisRowFront128, C_vb128));
		vThisRowFront128 = _mm_adds_epi16(vThisRowFront128, _mm_mulhi_epi16(gThisRowFront128, C_vg128));
		vThisRowFront128 = _mm_adds_epi16(vThisRowFront128, _mm_mulhi_epi16(rThisRowFront128, C_vr128));

		vThisRowBack128 = _mm_adds_epi16(vThisRowBack128, _mm_mulhi_epi16(bThisRowBack128, C_vb128));
		vThisRowBack128 = _mm_adds_epi16(vThisRowBack128, _mm_mulhi_epi16(gThisRowBack128, C_vg128));
		vThisRowBack128 = _mm_adds_epi16(vThisRowBack128, _mm_mulhi_epi16(rThisRowBack128, C_vr128));
		
		vNextRowFront128 = _mm_adds_epi16(vNextRowFront128, _mm_mulhi_epi16(bNextRowFront128, C_vb128));
		vNextRowFront128 = _mm_adds_epi16(vNextRowFront128, _mm_mulhi_epi16(gNextRowFront128, C_vg128));
		vNextRowFront128 = _mm_adds_epi16(vNextRowFront128, _mm_mulhi_epi16(rNextRowFront128, C_vr128));

		vNextRowBack128 = _mm_adds_epi16(vNextRowBack128, _mm_mulhi_epi16(bNextRowBack128, C_vb128));
		vNextRowBack128 = _mm_adds_epi16(vNextRowBack128, _mm_mulhi_epi16(gNextRowBack128, C_vg128));
		vNextRowBack128 = _mm_adds_epi16(vNextRowBack128, _mm_mulhi_epi16(rNextRowBack128, C_vr128));

		// tack on the chroma offset
		vThisRowFront128 = _mm_adds_epi16(vThisRowFront128, chromaOffset128);
		vThisRowBack128 = _mm_adds_epi16(vThisRowBack128, chromaOffset128);

		vNextRowFront128 = _mm_adds_epi16(vNextRowFront128, chromaOffset128);
		vNextRowBack128 = _mm_adds_epi16(vNextRowBack128, chromaOffset128);

		// Perform the supsampling of U, moving it into position for ORing with V which is conceptually [Val, 0, Val, 0, Val, 0, Val, 0]
		// -----------------------------------------------------------------------------------------------------------------------------------------------------

		// add Next to This, storing value in This 
		uThisRowFront128 = _mm_adds_epi16(uThisRowFront128, uNextRowFront128);
		uThisRowBack128 = _mm_adds_epi16(uThisRowBack128, uNextRowBack128);
	
		// pull out (and shift if necesary) the values we will be adding
		uAFront128 = _mm_andnot_si128(uSubsampleAndMask128, uThisRowFront128);
		uBFront128 = _mm_and_si128(uSubsampleAndMask128, uThisRowFront128);
		uBFront128 = _mm_srli_si128(uBFront128, 2); // shift if in BYTES

		uABack128 = _mm_andnot_si128(uSubsampleAndMask128, uThisRowBack128);
		uBBack128 = _mm_and_si128(uSubsampleAndMask128, uThisRowBack128);
		uBBack128 = _mm_srli_si128(uBBack128, 2); // shift if in BYTES

		// add A and B together, storing the value in A
		uAFront128 = _mm_adds_epi16(uAFront128, uBFront128);
		uABack128 = _mm_adds_epi16(uABack128, uBBack128);

		// kick result down 2 bits to divide by for and, essentially, find the average of the four U values we just added together
		uAFront128 = _mm_srli_epi16(uAFront128, 2); // shift if in BITS
		uABack128 = _mm_srli_epi16(uABack128, 2); // shift if in BITS
		
		// Perform the supsampling of V, moving it into position for ORing with U which is conceptually [0, Val, 0, Val, 0, Val, 0, Val]
		// -----------------------------------------------------------------------------------------------------------------------------------------------------

		// add Next to This, storing value in This 
		vThisRowFront128 = _mm_adds_epi16(vThisRowFront128, vNextRowFront128);
		vThisRowBack128 = _mm_adds_epi16(vThisRowBack128, vNextRowBack128);
	
		// pull out (and shift if necesary) the values we will be adding
		vAFront128 = _mm_andnot_si128(vSubsampleAndMask128, vThisRowFront128);
		vBFront128 = _mm_and_si128(vSubsampleAndMask128, vThisRowFront128);
		vBFront128 = _mm_slli_si128(vBFront128, 2); // shift if in BYTES

		vABack128 = _mm_andnot_si128(vSubsampleAndMask128, vThisRowBack128);
		vBBack128 = _mm_and_si128(vSubsampleAndMask128, vThisRowBack128);
		vBBack128 = _mm_slli_si128(vBBack128, 2); // shift if in BYTES

		// add A and B together, storing the value in A
		vAFront128 = _mm_adds_epi16(vAFront128, vBFront128);
		vABack128 = _mm_adds_epi16(vABack128, vBBack128);

		// kick result down 2 bits to divide by for and, essentially, find the average of the four V values we just added together
		vAFront128 = _mm_srli_epi16(vAFront128, 2); // shift if in BITS
		vABack128 = _mm_srli_epi16(vABack128, 2); // shift if in BITS

		// Or U and V together -> U[Val, 0, Val, 0, Val, 0, Val, 0] | V[0, Val, 0, Val, 0, Val, 0, Val]
		// -----------------------------------------------------------------------------------------------------------------------------------------------------
		uvFront128 = _mm_or_si128(uAFront128, vAFront128);
		uvBack128 = _mm_or_si128(uABack128, vABack128);

		// Now we have the following - existing as 8bit values stored in 16bit space
		// [yThisFront0, yThisFront1, yThisFront2, yThisFront3, yThisFront4, yThisFront5, yThisFront6, yThisFront7][yThisBack0, yThisBack1, yThisBack2, yThisBack3, yThisBack4, yThisBack5, yThisBack6, yThisBack7]
		// [yNextFront0, yNextFront1, yNextFront2, yNextFront3, yNextFront4, yNextFront5, yNextFront6, yNextFront7][yNextBack0, yNextBack1, yNextBack2, yNextBack3, yNextBack4, yNextBack5, yNextBack6, yNextBack7]
		// [uAvrgFront0, vAvrgFront0, uAvrgFront1, vAvrgFront1, uAvrgFront2, vAvrgFront2, uAvrgFront3, vAvrgFront3][uAvrgBack0, vAvrgBack0, uAvrgBack1, vAvrgBack1, uAvrgBack2, vAvrgBack2, uAvrgBack3, vAvrgBack3]
		//
		// we want to pack the values down to 8bit values stored in 8bit space, and output to the native space at the same time
		_mm_storeu_si128(yThisPtr128, _mm_packus_epi16(yThisRowFront128, yThisRowBack128));
		_mm_storeu_si128(yNextPtr128, _mm_packus_epi16(yNextRowFront128, yNextRowBack128));

		_mm_storeu_si128(uvPtr128, _mm_packus_epi16(uvFront128, uvBack128));
	}

	// finish up in C
	if(column < pixWidth)
	{
		for (/*use existing value for column as the starting value*/; column < pixWidth; column += 2)
		{
			luma_ptr = dst_luma_row_ptr + column;
			luma_ptr_next = dst_luma_row_ptr_next + column;
			chroma_ptr = dst_chroma_row_ptr + column;
			src_ptr = reinterpret_cast<uint8_t *>(src_row_ptr + (column * 4));
			src_ptr_next = reinterpret_cast<uint8_t *>(src_row_ptr_next + (column * 4));
			
			int32_t R1 = *((src_ptr + rIndex));
			int32_t G1 = *((src_ptr + gIndex));
			int32_t B1 = *((src_ptr + bIndex));
			// Ignore the alpha
			src_ptr+=4;

			int32_t R2 = *((src_ptr + rIndex));
			int32_t G2 = *((src_ptr + gIndex));
			int32_t B2 = *((src_ptr + bIndex));
			// Ignore the alpha
			src_ptr+=4;

			int32_t R1Next = *((src_ptr_next + rIndex));
			int32_t G1Next = *((src_ptr_next + gIndex));
			int32_t B1Next = *((src_ptr_next + bIndex));
			// Ignore the alpha
			src_ptr_next+=4;

			int32_t R2Next = *((src_ptr_next + rIndex));
			int32_t G2Next = *((src_ptr_next + gIndex));
			int32_t B2Next = *((src_ptr_next + bIndex));
			// Ignore the alpha
			src_ptr_next+=4;

			uint32_t Y1, U1, V1, Y2, U2, V2, Y1Next, U1Next, V1Next, Y2Next, U2Next, V2Next, UOut, VOut;

			// NOTE: To match with the SSE implementation, we cut the precision at each operation
			Y1		= ( ((C_yr*R1)>>precision) + ((C_yg*G1)>>precision) + ((C_yb*B1)>>precision)) + luma_offset;
			U1		= (-((C_ur*R1)>>precision) - ((C_ug*G1)>>precision) + ((C_ub*B1)>>precision)) + chroma_offset;
			V1		= ( ((C_vr*R1)>>precision) - ((C_vg*G1)>>precision) - ((C_vb*B1)>>precision)) + chroma_offset;

			Y2		= ( ((C_yr*R2)>>precision) + ((C_yg*G2)>>precision) + ((C_yb*B2)>>precision)) + luma_offset;
			U2		= (-((C_ur*R2)>>precision) - ((C_ug*G2)>>precision) + ((C_ub*B2)>>precision)) + chroma_offset;
			V2		= ( ((C_vr*R2)>>precision) - ((C_vg*G2)>>precision) - ((C_vb*B2)>>precision)) + chroma_offset;

			Y1Next	= ( ((C_yr*R1Next)>>precision) + ((C_yg*G1Next)>>precision) + ((C_yb*B1Next)>>precision)) + luma_offset;
			U1Next	= (-((C_ur*R1Next)>>precision) - ((C_ug*G1Next)>>precision) + ((C_ub*B1Next)>>precision)) + chroma_offset;
			V1Next	= ( ((C_vr*R1Next)>>precision) - ((C_vg*G1Next)>>precision) - ((C_vb*B1Next)>>precision)) + chroma_offset;

			Y2Next	= ( ((C_yr*R2Next)>>precision) + ((C_yg*G2Next)>>precision) + ((C_yb*B2Next)>>precision)) + luma_offset;
			U2Next	= (-((C_ur*R2Next)>>precision) - ((C_ug*G2Next)>>precision) + ((C_ub*B2Next)>>precision)) + chroma_offset;
			V2Next	= ( ((C_vr*R2Next)>>precision) - ((C_vg*G2Next)>>precision) - ((C_vb*B2Next)>>precision)) + chroma_offset;

			UOut	= (U1+U2+U1Next+U2Next)>>2;
			VOut	= (V1+V2+V1Next+V2Next)>>2;

			*(luma_ptr++) = Y1;
			*(luma_ptr++) = Y2;

			*(luma_ptr_next++) = Y1Next;
			*(luma_ptr_next++) = Y2Next;

			*(chroma_ptr++) = UOut;
			*(chroma_ptr++) = VOut;
		}
	}
}

#endif /* CFHD_HAS_X86_SSE2 */
