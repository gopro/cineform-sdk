#ifndef _CFHD_PORT_H
#define _CFHD_PORT_H
/*! @file cfhd_port.h
*
*  @brief Platform adaptation for things that are not sample math: aligned
*         allocation and cache hints.
*
*  Nothing in here computes a pixel.  Code that does belongs behind the ISA
*  dispatch table, and the portable core must not reach an instruction set by
*  accident -- which is what this file prevents.  Before it, Codec/config.h
*  spelled the allocator _mm_malloc()/_mm_free() (via <emmintrin.h>) and
*  Codec/allocator.h pulled that header into every translation unit, including
*  ones with no vector code at all.
*
*  (C) Copyright 2017 GoPro Inc (http://gopro.com/()).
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

#include <stdlib.h>
#include <stddef.h>

/* The one place a portable file may name an instruction set, and only to
   reach a prefetch hint and the aligned primitives. */
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <intrin.h>
#endif

#if defined(__cplusplus)
extern "C" {
#endif

/* Internal linkage on purpose.  A bare C99 "inline" definition is not an
   emitted definition: with `inline void f(void) {...}` in a header, GCC and
   clang compile the call sites and then fail to link unless one TU also writes
   `extern inline f();`.  MSVC accepts the bare form with its own pre-standard
   meaning, so this only shows up when building for Linux.  static inline is
   correct everywhere. */
#if defined(_MSC_VER)
#define CFHD_INLINE static __inline
#else
#define CFHD_INLINE static inline
#endif

	/**
	 * Allocate `size` bytes whose address is a multiple of `alignment`, which
	 * must be a power of two and at least the size of a pointer.
	 *
	 * Band rows are allocated 16-byte aligned because the x86 kernels use
	 * aligned loads and stores (config.h: _MEMORY_ALIGNMENT); this routine
	 * just honours the caller's request and knows nothing about any of that.
	 *
	 * One malloc() plus a header word, so behaviour does not vary per
	 * platform.  Two things this replaces are worth remembering:
	 *   - on Windows the build used a malloc-based stand-in whose free routine
	 *     compared two copies of the base pointer and silently leaked when
	 *     they disagreed (the comment blames "_mm_malloc is not freeing
	 *     correctly under certain conditions (4K transcodes.)");
	 *   - on macOS the stand-in was `return malloc(size);`, so the requested
	 *     alignment was ignored while callers went on doing aligned accesses.
	 *
	 * The result must be released with cfhd_aligned_free(), not free().
	 */
	CFHD_INLINE void *cfhd_aligned_alloc(size_t size, size_t alignment)
	{
		unsigned char *block;
		unsigned char *aligned;

		if (alignment < sizeof(void *))
			alignment = sizeof(void *);

		block = (unsigned char *)malloc(size + alignment + sizeof(void *));
		if (block == NULL)
			return NULL;

		/* First suitably aligned address that still leaves room for the header */
		aligned = (unsigned char *)
			(((size_t)block + sizeof(void *) + alignment - 1) & ~(alignment - 1));

		*(void **)(aligned - sizeof(void *)) = block;
		return aligned;
	}

	/** Release memory returned by cfhd_aligned_alloc(). */
	CFHD_INLINE void cfhd_aligned_free(void *ptr)
	{
		if (ptr != NULL)
			free(*(void **)((unsigned char *)ptr - sizeof(void *)));
	}

	/**
	 * Hint that `addr` will be read, but not for a while (the codec's inner
	 * loops prefetch a row or two ahead of themselves with the T2 hint).
	 * Purely advisory: a platform with no equivalent does nothing.
	 */
	CFHD_INLINE void cfhd_prefetch_t2(const void *addr)
	{
#if defined(__GNUC__) || defined(__clang__)
		__builtin_prefetch(addr, 0, 0);
#elif defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
		_mm_prefetch((const char *)addr, _MM_HINT_T2);
#else
		(void)addr;
#endif
	}

#if defined(__cplusplus)
}
#endif

#endif /* _CFHD_PORT_H */
