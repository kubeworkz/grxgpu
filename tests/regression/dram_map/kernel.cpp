#include <vx_spawn2.h>
#include "common.h"

__kernel void kernel_main(kernel_arg_t* __UNIFORM__ arg) {
	uint32_t tid = threadIdx.x;
	if (tid >= 16) {
		return;
	}
	for (uint32_t i = 0; i < arg->num_blocks; ++i) {
		const uint32_t* src = reinterpret_cast<const uint32_t*>(arg->src_addrs[i]);
		uint32_t* dst = reinterpret_cast<uint32_t*>(arg->dst_addrs[i]);
		dst[tid] = src[tid];
	}
}

__kernel void kernel_partial(kernel_arg_t* __UNIFORM__ arg) {
	uint32_t tid = threadIdx.x;
	if (tid >= 4) {
		return;
	}
	for (uint32_t i = 0; i < arg->num_blocks; ++i) {
		const uint32_t* src = reinterpret_cast<const uint32_t*>(arg->src_addrs[i]);
		uint32_t* dst = reinterpret_cast<uint32_t*>(arg->dst_addrs[i]);
		dst[tid] = src[tid];
	}
}
