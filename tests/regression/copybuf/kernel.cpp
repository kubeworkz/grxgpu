#include <vx_spawn2.h>
#include "common.h"

__kernel void kernel_main(kernel_arg_t* __UNIFORM__ arg) {
	auto src_ptr = reinterpret_cast<TYPE*>(arg->src_addr);
	auto dst_ptr = reinterpret_cast<TYPE*>(arg->dst_addr);
	uint32_t idx = blockIdx.x * blockDim.x + threadIdx.x;
	dst_ptr[idx] = src_ptr[idx];
}
