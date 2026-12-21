/*! @file cpuid.c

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

// Adapted from Microsoft Visual Studio .NET sample code

#ifdef _WIN32
#include <windows.h>
#elif __APPLE__
#include "macdefs.h"
#endif

#include <string.h>

#include "cpuid.h"


// These are the bit flags that get set on calling cpuid with register eax set to 1
#define _MMX_FEATURE_BIT        0x00800000
#define _SSE_FEATURE_BIT        0x02000000
#define _SSE2_FEATURE_BIT       0x04000000

// This bit is set when cpuid is called with register set to 80000001h (only applicable to AMD)
#define _3DNOW_FEATURE_BIT      0x80000000

#ifdef _WIN32

int GetProcessorCount()
{
	SYSTEM_INFO cSystem_info;
	GetSystemInfo(&cSystem_info);
	return cSystem_info.dwNumberOfProcessors;
}

#elif __APPLE__

#include <sys/types.h>
#include <sys/sysctl.h>

int GetProcessorCount()
{
	int mib[2];
	int processor_count;
	size_t length;

	mib[0] = CTL_HW;
	mib[1] = HW_NCPU;
	length = sizeof(processor_count);

	//sysctl(mib, 2, &processor_count, &length, NULL, 0);
	sysctlbyname("hw.physicalcpu", &processor_count, &length, NULL, 0);

	return processor_count;
}

#else	// Linux

#include <stdint.h>
//#include <sched.h>
#include <unistd.h>

int GetProcessorCount()
{
#if 0
	uint64_t cpu_mask;
	sched_getaffinity(0, sizeof(cpu_mask), &cpu_mask);

	int cpu_count = 0;
	while (cpu_mask != 0) {
		cpu_mask >>= 1;
		cpu_count++;
	}
#else
	int cpu_count = sysconf(_SC_NPROCESSORS_ONLN);
#endif

	return cpu_count;
}

#endif

#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
#if defined(_MSC_VER)
#include <intrin.h>

static void cfhd_cpuid(int regs[4], int leaf, int subleaf)
{
	__cpuidex(regs, leaf, subleaf);
}

static uint64_t cfhd_xgetbv0(void)
{
	return _xgetbv(0);
}
#else
#include <cpuid.h>

static void cfhd_cpuid(int regs[4], int leaf, int subleaf)
{
	__cpuid_count((unsigned int)leaf, (unsigned int)subleaf,
	              regs[0], regs[1], regs[2], regs[3]);
}

static uint64_t cfhd_xgetbv0(void)
{
	uint32_t lo, hi;
	__asm__ __volatile__("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
	return ((uint64_t)hi << 32) | lo;
}
#endif

uint32_t cfhd_cpu_caps(void)
{
	int regs[4] = {0, 0, 0, 0};
	int max_leaf;
	uint32_t caps = CFHD_CPU_SCALAR;

	cfhd_cpuid(regs, 0, 0);
	max_leaf = regs[0];
	if (max_leaf < 1)
		return caps;

	cfhd_cpuid(regs, 1, 0);
	if (regs[3] & (1 << 26)) caps |= CFHD_CPU_SSE2;
	if (regs[2] & (1 << 9))  caps |= CFHD_CPU_SSSE3;
	if (regs[2] & (1 << 19)) caps |= CFHD_CPU_SSE41;

	/* AVX requires both OSXSAVE (bit 27), AVX (bit 28), and OS XMM/YMM save (XCR0[2:1] == 11b) */
	if ((regs[2] & (1 << 27)) && (regs[2] & (1 << 28)))
	{
		if ((cfhd_xgetbv0() & 0x6u) == 0x6u)
		{
			caps |= CFHD_CPU_AVX;
			if (max_leaf >= 7)
			{
				cfhd_cpuid(regs, 7, 0);
				if (regs[1] & (1 << 5))
					caps |= CFHD_CPU_AVX2;
			}
		}
	}

	return caps;
}
#elif defined(_M_ARM64) || defined(__aarch64__)
uint32_t cfhd_cpu_caps(void)
{
	return CFHD_CPU_NEON;
}
#else
uint32_t cfhd_cpu_caps(void)
{
	return CFHD_CPU_SCALAR;
}
#endif
