#pragma once

// gfx_v2 fused setup -> binning front end — device kernel stages.
//
// Defines the two kernel entries that produce RASTER's gfx-v1 buffers: setup_k
// (clip + triangle setup -> dense primbuf + bbox + P) and binning_k (bin-sort
// over the dense tile grid -> tilebuf). Include from a test's kernel.cpp; the
// test adds its own fragment/consumer kernel. Device-only (pulls vx_spawn2.h).

#include <vx_spawn2.h>
#include <gfx_frontend_abi.h>   // pipe_arg_t, PIPE_STAGE_*, PIPE_PRIM_*, setup types
#include <gfx_fs_desc_abi.h>   // GFX_FS_FLAT_WORDS
#include <gfx_setup.h>          // gfx_setup::{clip_near, setup_triangle}

// The flat-varying copy in setup_k reads setup_vertex_t as words at fixed
// indices. Pin the layout it assumes: a reordered field would otherwise carry
// the wrong varying silently, which is the exact failure class flat varyings
// were losing to before they were carried at all.
static_assert(offsetof(setup_vertex_t, color)    ==  4 * sizeof(uint32_t),
              "flat copy assumes color at word 4");
static_assert(offsetof(setup_vertex_t, texcoord) ==  8 * sizeof(uint32_t),
              "flat copy assumes texcoord at word 8");
static_assert(offsetof(setup_vertex_t, varying2) == 10 * sizeof(uint32_t),
              "flat copy assumes varying2 at word 10");

// Coarse bin granularity the front end bins at (= VX_CFG_RASTER_BIN_LOG_SIZE,
// supplied as a -D in the kernel build; fallback for standalone include).
#ifndef VX_CFG_RASTER_BIN_LOG_SIZE
#define VX_CFG_RASTER_BIN_LOG_SIZE 7
#endif
#ifndef PIPE_BIN_LOG
#define PIPE_BIN_LOG   VX_CFG_RASTER_BIN_LOG_SIZE
#endif

namespace gfx_pipe {

using gfx_setup::rast_prim_t;
using gfx_setup::setup_triangle;
using gfx_setup::clip_near;
using vortex::graphics::rast_bin_header_t;

static inline uint32_t pipe_umin(uint32_t a, uint32_t b) { return a < b ? a : b; }

static inline void pipe_bin_range(const setup_bbox_t& p, int& bL, int& bR, int& bT, int& bB) {
  bL = p.bbL >> PIPE_BIN_LOG; bR = (p.bbR - 1) >> PIPE_BIN_LOG;
  bT = p.bbT >> PIPE_BIN_LOG; bB = (p.bbB - 1) >> PIPE_BIN_LOG;
}

// Clip + setup for one triangle, kept out-of-line so the FP math does not bloat
// the entry (the merged 9-stage function otherwise overruns the uniform pass).
static uint32_t __attribute__((noinline))
pipe_clip_and_setup_slow(const setup_vertex_t* v, int W, int H, uint32_t cull_mode,
                         const setup_viewport_t* vp,
                         rast_prim_t* prim_out, setup_bbox_t* bbox_out) {
  clip_tri_t sub[SETUP_MAX_SUB];
  int ns = clip_near(v[0], v[1], v[2], sub, vp && vp->halfz);
  uint32_t kept = 0;
  for (int s = 0; s < ns; ++s) {
    if (setup_triangle(sub[s].v[0], sub[s].v[1], sub[s].v[2], W, H,
                       SETUP_NEAR, SETUP_FAR, prim_out[kept], bbox_out[kept],
                       cull_mode, vp)) {
      ++kept;
    }
  }
  return kept;
}

// Keep this out-of-line: inlining setup_triangle in the divergent fast-path
// branch miscompiles and flips the triangle winding.
static uint32_t __attribute__((noinline))
pipe_clip_and_setup_fast(const setup_vertex_t* v, int W, int H, uint32_t cull_mode,
                         const setup_viewport_t* vp,
                         rast_prim_t* prim_out, setup_bbox_t* bbox_out) {
  return setup_triangle(v[0], v[1], v[2], W, H, SETUP_NEAR, SETUP_FAR,
                        prim_out[0], bbox_out[0], cull_mode, vp) ? 1u : 0u;
}

static uint32_t __attribute__((noinline))
pipe_clip_and_setup(const setup_vertex_t* v, int W, int H, uint32_t cull_mode,
                    const setup_viewport_t* vp,
                    rast_prim_t* prim_out, setup_bbox_t* bbox_out) {
  const bool halfz = vp && vp->halfz;
  if (gfx_setup::near_dist(v[0], halfz) >= 0.0f &&
      gfx_setup::near_dist(v[1], halfz) >= 0.0f &&
      gfx_setup::near_dist(v[2], halfz) >= 0.0f) {
    return pipe_clip_and_setup_fast(v, W, H, cull_mode, vp, prim_out, bbox_out);
  }
  return pipe_clip_and_setup_slow(v, W, H, cull_mode, vp, prim_out, bbox_out);
}

} // namespace gfx_pipe

// ---- vertex assembly: resident VS records -> setup_vertex_t[] (no readback) --
// Routes each VS-output record into the front end's vertex form: slot 0 is the
// clip-space position, slots 1.. are generic varyings (16 bytes each), mapped
// by component count (2 -> texcoord, 3/4 -> colour) the gfx-v1 way. One
// thread/vertex; grid-strided so any launch geometry covers num_verts.
__kernel void expand_k(expand_arg_t* __UNIFORM__ arg) {
  auto recs = reinterpret_cast<const uint8_t*>(arg->vsrec_addr);
  auto out  = reinterpret_cast<setup_vertex_t*>(arg->verts_addr);
  const uint32_t n      = arg->num_verts;
  const uint32_t stride = arg->vstride;
  const uint32_t nv     = arg->num_varyings;
  uint32_t gid = blockIdx.x * blockDim.x + threadIdx.x;
  uint32_t gstride = gridDim.x * blockDim.x;
  for (uint32_t i = gid; i < n; i += gstride) {
    const uint8_t* rec = recs + (size_t)i * stride;
    const float*   pos = reinterpret_cast<const float*>(rec);
    setup_vertex_t v;
    v.pos[0] = pos[0]; v.pos[1] = pos[1]; v.pos[2] = pos[2]; v.pos[3] = pos[3];
    // Pack varyings into the 12 scalar interpolation planes [u,v,r,g,b,a,w0..w5]
    // in declaration order: each varying claims the next nc lanes. The FS varying
    // fill (emit_fs_fill_varyings) reads the same lanes in the same order, so a
    // draw may carry any mix of varyings (e.g. texcoord + a scalar lod, or a
    // samplerCube textureGrad's coord + dPdx + dPdy = 9 scalars) without them
    // colliding. Unwritten lanes keep the gfx-v1 defaults: texcoord/varying2 0,
    // colour 1 (an FS with no colour varying still interpolates white).
    float lane[12] = { 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                       0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    uint32_t li = 0;
    for (uint32_t vi = 0; vi < nv; ++vi) {
      const float* a = reinterpret_cast<const float*>(rec + 16u * (1u + vi));
      uint32_t nc = arg->varying_comps[vi];
      for (uint32_t c = 0; c < nc && li < 12u; ++c)
        lane[li++] = a[c];
    }
    v.texcoord[0] = lane[0]; v.texcoord[1] = lane[1];
    v.color[0] = lane[2]; v.color[1] = lane[3];
    v.color[2] = lane[4]; v.color[3] = lane[5];
    for (int c = 0; c < 6; ++c) v.varying2[c] = lane[6 + c];
    out[i] = v;
  }
}

// ---- setup front end: clip + setup -> dense primbuf + bbox + P (meta[0]) ----
__kernel void setup_k(pipe_arg_t* __UNIFORM__ arg) {
  using namespace gfx_pipe;
  const uint32_t ntri = arg->num_tris;
  uint32_t __UNIFORM__ stage = arg->stage;

  switch (stage) {

  case PIPE_STAGE_SETUP: {
    auto verts     = reinterpret_cast<setup_vertex_t*>(arg->verts_addr);
    auto keep      = reinterpret_cast<uint32_t*>(arg->keep_addr);
    auto slot_prim = reinterpret_cast<rast_prim_t*>(arg->slot_prim_addr);
    auto slot_bbox = reinterpret_cast<setup_bbox_t*>(arg->slot_bbox_addr);
    const int W = (int)arg->width;
    const int H = (int)arg->height;

    // App viewport transform, or the default full-framebuffer y-down mapping if
    // unset. Passing &vp / nullptr selects the branch inside setup.
    setup_viewport_t vp;
    const bool have_vp = (arg->vp_sx != 0.0f) || (arg->vp_tx != 0.0f)
                      || (arg->vp_sy != 0.0f) || (arg->vp_ty != 0.0f)
                      || (arg->vp_halfz != 0u);
    vp.sx = arg->vp_sx; vp.tx = arg->vp_tx;
    vp.sy = arg->vp_sy; vp.ty = arg->vp_ty;
    vp.minz  = arg->vp_minz; vp.maxz = arg->vp_maxz;
    vp.halfz = arg->vp_halfz;
    const setup_viewport_t* vpp = have_vp ? &vp : nullptr;

    uint32_t gid = blockIdx.x * blockDim.x + threadIdx.x;
    uint32_t gstride = gridDim.x * blockDim.x;
    for (uint32_t t = gid; t < ntri; t += gstride) {
      keep[t] = pipe_clip_and_setup(&verts[3 * t], W, H, arg->cull_mode, vpp,
                                    slot_prim + (size_t)t * SETUP_MAX_SUB,
                                    slot_bbox + (size_t)t * SETUP_MAX_SUB);
    }
  } break;

  case PIPE_STAGE_SCAN: {
    auto keep   = reinterpret_cast<uint32_t*>(arg->keep_addr);
    auto offset = reinterpret_cast<uint32_t*>(arg->offset_addr);
    auto tsum   = reinterpret_cast<uint32_t*>(arg->tsum_addr);
    auto meta   = reinterpret_cast<uint32_t*>(arg->meta_addr);
    const uint32_t tid = threadIdx.x;
    const uint32_t T   = blockDim.x;
    uint32_t chunk = (ntri + T - 1) / T;
    uint32_t lo = pipe_umin(tid * chunk, ntri), hi = pipe_umin(lo + chunk, ntri);
    { uint32_t s = 0; for (uint32_t i = lo; i < hi; ++i) s += keep[i]; tsum[tid] = s; }
    __syncthreads();
    if (tid == 0) {
      uint32_t acc = 0;
      for (uint32_t t = 0; t < T; ++t) { uint32_t v = tsum[t]; tsum[t] = acc; acc += v; }
      meta[0] = acc; offset[ntri] = acc;
    }
    __syncthreads();
    { uint32_t acc = tsum[tid]; for (uint32_t i = lo; i < hi; ++i) { offset[i] = acc; acc += keep[i]; } }
  } break;

  case PIPE_STAGE_EMIT: {
    auto keep      = reinterpret_cast<uint32_t*>(arg->keep_addr);
    auto offset    = reinterpret_cast<uint32_t*>(arg->offset_addr);
    auto prim      = reinterpret_cast<rast_prim_t*>(arg->prim_addr);
    auto bbox      = reinterpret_cast<setup_bbox_t*>(arg->bbox_addr);
    auto flat      = reinterpret_cast<uint32_t*>(arg->flat_addr);
    auto slot_prim = reinterpret_cast<rast_prim_t*>(arg->slot_prim_addr);
    auto slot_bbox = reinterpret_cast<setup_bbox_t*>(arg->slot_bbox_addr);

    uint32_t gid = blockIdx.x * blockDim.x + threadIdx.x;
    uint32_t gstride = gridDim.x * blockDim.x;
    for (uint32_t t = gid; t < ntri; t += gstride) {
      uint32_t kept = keep[t];
      const rast_prim_t* pr = slot_prim + (size_t)t * SETUP_MAX_SUB;
      const setup_bbox_t* bb = slot_bbox + (size_t)t * SETUP_MAX_SUB;
      // The provoking vertex is the source triangle's first, sampled HERE rather
      // than inside setup: clipping reorders and synthesises vertices, so after
      // it the original first vertex is no longer identifiable.
      //
      // Every subtriangle of a clipped triangle takes the same words. That is
      // exact, not an approximation -- a flat attribute is constant over the
      // primitive by definition, so there is no interpolation for clipping to
      // invalidate.
      uint32_t fw[GFX_FS_FLAT_WORDS];
      if (flat) {
        // Read the vertex as words, not as floats. The whole point of a flat
        // varying is that its bit pattern need not be a number, so it must never
        // be loaded into a float register on the way past.
        const uint32_t* pv = reinterpret_cast<const uint32_t*>(&reinterpret_cast<setup_vertex_t*>(arg->verts_addr)[3 * t]);
        fw[0] = pv[8]; fw[1] = pv[9];
        for (uint32_t c = 0; c < 4; ++c) { fw[2 + c] = pv[4 + c]; }
        for (uint32_t c = 0; c < 6; ++c) { fw[6 + c] = pv[10 + c]; }
      }
      uint32_t w = offset[t];
      for (uint32_t s = 0; s < kept; ++s) {
        prim[w] = pr[s];
        bbox[w] = bb[s];
        if (flat) {
          uint32_t* dst = flat + (size_t)w * GFX_FS_FLAT_WORDS;
          for (uint32_t c = 0; c < GFX_FS_FLAT_WORDS; ++c) { dst[c] = fw[c]; }
        }
        ++w;
      }
    }
  } break;

  }
}

// ---- binning back end: bin-sort dense bbox[] (P=meta[0]) -> dense tilebuf ----
__kernel void binning_k(pipe_arg_t* __UNIFORM__ arg) {
  using namespace gfx_pipe;
  uint32_t __UNIFORM__ stage = arg->stage;

  switch (stage) {

  case PIPE_STAGE_BCOUNT: {
    auto bbox   = reinterpret_cast<setup_bbox_t*>(arg->bbox_addr);
    auto bcount = reinterpret_cast<uint32_t*>(arg->bcount_addr);
    auto meta   = reinterpret_cast<uint32_t*>(arg->meta_addr);
    uint32_t gid = blockIdx.x * blockDim.x + threadIdx.x;
    uint32_t gstride = gridDim.x * blockDim.x;
    uint32_t P = meta[0];
    for (uint32_t i = gid; i < P; i += gstride) {
      int bL, bR, bT, bB; pipe_bin_range(bbox[i], bL, bR, bT, bB);
      bcount[i] = (uint32_t)((bR - bL + 1) * (bB - bT + 1));
    }
  } break;

  case PIPE_STAGE_BSCAN: {
    auto bcount  = reinterpret_cast<uint32_t*>(arg->bcount_addr);
    auto btsum   = reinterpret_cast<uint32_t*>(arg->btsum_addr);
    auto meta    = reinterpret_cast<uint32_t*>(arg->meta_addr);
    auto boffset = reinterpret_cast<uint32_t*>(arg->boffset_addr);
    const uint32_t tid = threadIdx.x;
    const uint32_t T   = blockDim.x;
    uint32_t P = meta[0];
    uint32_t chunk = (P + T - 1) / T;
    uint32_t lo = pipe_umin(tid * chunk, P), hi = pipe_umin(lo + chunk, P);
    { uint32_t s = 0; for (uint32_t i = lo; i < hi; ++i) s += bcount[i]; btsum[tid] = s; }
    __syncthreads();
    if (tid == 0) {
      uint32_t acc = 0;
      for (uint32_t t = 0; t < T; ++t) { uint32_t v = btsum[t]; btsum[t] = acc; acc += v; }
      meta[1] = acc; boffset[P] = acc;
    }
    __syncthreads();
    { uint32_t acc = btsum[tid]; for (uint32_t i = lo; i < hi; ++i) { boffset[i] = acc; acc += bcount[i]; } }
  } break;

  case PIPE_STAGE_BEMIT: {
    auto bbox    = reinterpret_cast<setup_bbox_t*>(arg->bbox_addr);
    auto boffset = reinterpret_cast<uint32_t*>(arg->boffset_addr);
    auto keys    = reinterpret_cast<uint32_t*>(arg->keys_addr);
    auto meta    = reinterpret_cast<uint32_t*>(arg->meta_addr);
    uint32_t gid = blockIdx.x * blockDim.x + threadIdx.x;
    uint32_t gstride = gridDim.x * blockDim.x;
    uint32_t P = meta[0];
    for (uint32_t i = gid; i < P; i += gstride) {
      int bL, bR, bT, bB; pipe_bin_range(bbox[i], bL, bR, bT, bB);
      uint32_t w = boffset[i];
      for (int by = bT; by <= bB; ++by)
        for (int bx = bL; bx <= bR; ++bx)
          keys[w++] = ((uint32_t)(by * arg->bin_cols + bx) << PIPE_PRIM_BITS) | i;
    }
  } break;

  case PIPE_STAGE_BHIST: {
    auto keys     = reinterpret_cast<uint32_t*>(arg->keys_addr);
    auto thist    = reinterpret_cast<uint32_t*>(arg->thist_addr);
    auto bincount = reinterpret_cast<uint32_t*>(arg->bincount_addr);
    auto meta     = reinterpret_cast<uint32_t*>(arg->meta_addr);
    const uint32_t tid = threadIdx.x;
    const uint32_t T   = blockDim.x;
    const uint32_t B   = arg->num_bins;
    uint32_t lo = blockIdx.x * arg->bin_stripe, hi = pipe_umin(lo + arg->bin_stripe, B);
    uint32_t K = meta[1];
    uint32_t kchunk = (K + T - 1) / T;
    uint32_t klo = pipe_umin(tid * kchunk, K), khi = pipe_umin(klo + kchunk, K);
    for (uint32_t b = lo; b < hi; ++b) thist[tid * B + b] = 0;
    __syncthreads();
    for (uint32_t k = klo; k < khi; ++k) { uint32_t b = keys[k] >> PIPE_PRIM_BITS; if (b >= lo && b < hi) thist[tid * B + b]++; }
    __syncthreads();
    for (uint32_t b = lo + tid; b < hi; b += T) { uint32_t s = 0; for (uint32_t t = 0; t < T; ++t) s += thist[t * B + b]; bincount[b] = s; }
  } break;

  case PIPE_STAGE_BBASE: {
    auto bincount = reinterpret_cast<uint32_t*>(arg->bincount_addr);
    auto btsum    = reinterpret_cast<uint32_t*>(arg->btsum_addr);
    auto tilebuf  = reinterpret_cast<uint8_t*>(arg->tilebuf_addr);
    auto binbase  = reinterpret_cast<uint32_t*>(arg->binbase_addr);
    auto meta     = reinterpret_cast<uint32_t*>(arg->meta_addr);
    const uint32_t tid = threadIdx.x;
    const uint32_t T   = blockDim.x;
    const uint32_t B   = arg->num_bins;
    // Dense bin grid: one rast_bin_header_t per bin (empty bins get
    // pids_count=0 and RASTER skips them), so the bin count is B =
    // bin_cols*bin_rows. pids_offset is the absolute index into the sorted_pids
    // array that follows the header block. Cooperative exclusive
    // prefix-scan of bincount[] across the CTA's T threads (mirrors BSCAN),
    // replacing the single-lane O(B) loop so a large bin grid parallelises.
    uint32_t chunk = (B + T - 1) / T;
    uint32_t lo = pipe_umin(tid * chunk, B), hi = pipe_umin(lo + chunk, B);
    { uint32_t s = 0; for (uint32_t b = lo; b < hi; ++b) s += bincount[b]; btsum[tid] = s; }
    __syncthreads();
    if (tid == 0) {
      uint32_t acc = 0;
      for (uint32_t t = 0; t < T; ++t) { uint32_t v = btsum[t]; btsum[t] = acc; acc += v; }
    }
    __syncthreads();
    auto hdr = reinterpret_cast<rast_bin_header_t*>(tilebuf);
    uint32_t nb_local = 0;
    { uint32_t acc = btsum[tid];
      for (uint32_t b = lo; b < hi; ++b) {
        hdr[b].bin_x       = (uint16_t)(b % arg->bin_cols);
        hdr[b].bin_y       = (uint16_t)(b / arg->bin_cols);
        hdr[b].pids_offset = acc;
        hdr[b].pids_count  = bincount[b];
        binbase[b]         = acc;
        if (bincount[b]) ++nb_local;
        acc += bincount[b];
      }
    }
    __syncthreads();
    btsum[tid] = nb_local;   // offsets consumed; reuse btsum for the nb reduction
    __syncthreads();
    if (tid == 0) {
      uint32_t nb = 0;
      for (uint32_t t = 0; t < T; ++t) nb += btsum[t];
      meta[2] = nb;  // non-empty bin count (informational)
    }
  } break;

  case PIPE_STAGE_BSCATTER: {
    auto tilebuf = reinterpret_cast<uint8_t*>(arg->tilebuf_addr);
    auto binbase = reinterpret_cast<uint32_t*>(arg->binbase_addr);
    auto thist   = reinterpret_cast<uint32_t*>(arg->thist_addr);
    auto keys    = reinterpret_cast<uint32_t*>(arg->keys_addr);
    auto meta    = reinterpret_cast<uint32_t*>(arg->meta_addr);
    const uint32_t tid = threadIdx.x;
    const uint32_t T   = blockDim.x;
    const uint32_t B   = arg->num_bins;
    uint32_t lo = blockIdx.x * arg->bin_stripe, hi = pipe_umin(lo + arg->bin_stripe, B);
    uint32_t K = meta[1];
    auto pids = reinterpret_cast<uint32_t*>(tilebuf + B * sizeof(rast_bin_header_t));
    uint32_t kchunk = (K + T - 1) / T;
    uint32_t klo = pipe_umin(tid * kchunk, K), khi = pipe_umin(klo + kchunk, K);
    for (uint32_t b = lo + tid; b < hi; b += T) { uint32_t run = binbase[b]; for (uint32_t t = 0; t < T; ++t) { uint32_t c = thist[t * B + b]; thist[t * B + b] = run; run += c; } }
    __syncthreads();
    for (uint32_t k = klo; k < khi; ++k) {
      uint32_t key = keys[k], b = key >> PIPE_PRIM_BITS;
      if (b >= lo && b < hi) pids[thist[tid * B + b]++] = key & PIPE_PRIM_MASK;
    }
  } break;

  }
}
