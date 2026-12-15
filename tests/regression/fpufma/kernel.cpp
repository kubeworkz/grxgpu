#include <vx_spawn2.h>
#include "common.h"

#define ACC_NUM 16

__kernel void kernel_main(kernel_arg_t* __UNIFORM__ arg) {
	auto out = reinterpret_cast<float*>(arg->dst_addr);
	uint32_t gid = blockIdx.x * blockDim.x + threadIdx.x;
	uint32_t iters = arg->iters;
	float a = arg->a;
	float b = arg->b;

	float acc[ACC_NUM];
	#pragma unroll
	for (uint32_t j = 0; j < ACC_NUM; ++j) {
		acc[j] = static_cast<float>(gid + j) * 0.001f + 1.0f;
	}

	for (uint32_t i = 0; i < iters; ++i) {
		#pragma unroll
		for (uint32_t j = 0; j < ACC_NUM; ++j) {
			acc[j] = acc[j] * a + b;
		}
	}

	float sum = 0.0f;
	#pragma unroll
	for (uint32_t j = 0; j < ACC_NUM; ++j) {
		sum += acc[j];
	}
	out[gid] = sum;
}
