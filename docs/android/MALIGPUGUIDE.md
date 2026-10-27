# MALIGPUGUIDE.md — Arm Mali / Immortalis GPU Best Practices for Agents

Rules for agents writing, reviewing, or optimizing Vulkan / OpenGL ES code that runs on
**Arm Mali and Immortalis GPUs** (Samsung Exynos, Google Tensor, MediaTek Dimensity and many
other Android SoCs). Distilled and rewritten from the **Arm GPU Best Practices Developer Guide**
(document 101897, version 3.4), which covers Midgard, Bifrost, Valhall and 5th-Gen GPUs
(e.g. Mali-G725 / Immortalis-G925) and drivers up to r54:
https://developer.arm.com/documentation/101897/latest

Companion guides: `OPENGLESGUIDES.md` (Android GLES basics), `OPENGLESGUIDESNVIDIA.md`,
`ADRENOGPUGUIDE.md` (Qualcomm), `OPENGLESGUIDESSAMSUNG.md`, `VULKANGUIDESSAMSUNG.md`.
Where Arm disagrees with another vendor guide, it's flagged **[Vendor conflict]** — on those
points, profile on each target GPU family.

---

## 0. Architecture in one paragraph (why the rules exist)

Mali is a **tile-based** GPU. Geometry for a whole render pass is shaded and **binned into
tiles** (bins are 16×16 px or larger) and written to system memory; then each tile is fragment-
shaded in on-chip **tile memory** and written back once. The GPU has **two independently
scheduled hardware slots** — *vertex/compute* and *fragment* — which should overlap
(frame N+1's vertex work during frame N's fragment work). Bifrost+ shades positions first and
only computes other varyings for primitives that survive culling (**IDVS**). Hidden-surface
removal comes from **early ZS testing**, **Forward Pixel Kill (FPK)**, and on Mali-G725 /
Immortalis-G925+ the **Fragment Prepass**. Framebuffers are losslessly compressed with **AFBC**
(optionally lossy **AFRC**), and unchanged tiles skip write-back via **transaction
elimination**. Shader cores support full-rate **FP16**; subgroup/warp sizes are **16 or less**.

---

## 1. TL;DR — rules an agent must apply by default

1. **Measure frame time (ms), not FPS**, with VSync **off**, on real Mali hardware.
2. **Draw-call budget**: < ~500 per frame on GLES, < ~1000 on Vulkan. Batch and instance.
3. **Opaque front-to-back, then transparent back-to-front**, blending off for opaques.
4. **Don't do depth pre-passes** on Mali (FPK / Fragment Prepass already remove overdraw).
5. **Never `discard`, alpha-to-coverage, or write `gl_FragDepth`** unless the effect requires it.
6. **Every render pass: clear or `DONT_CARE` on load, `DONT_CARE` on store for anything
   transient**; transient attachments are `TRANSIENT_ATTACHMENT` + `LAZILY_ALLOCATED`.
7. **MSAA 4× resolved inline** (`pResolveAttachments` / `EXT_multisampled_render_to_texture`);
   never `vkCmdResolveImage` / `glBlitFramebuffer` resolves.
8. **Vulkan sync: `srcStageMask` as early as possible, `dstStageMask` as late as possible**;
   avoid fragment → vertex/compute ("backwards") dependencies.
9. **`mediump` / FP16 everywhere except positions**; vectorize FP16 (`f16vec2/4`).
10. **Positions in their own tightly packed vertex buffer**, all other attributes interleaved in
    a second one; 16-bit (or 8-bit) indices.
11. **Compile shaders / create pipelines at load**; cache GLES binaries and Vulkan pipeline caches
    on disk.
12. **ASTC textures, mipmapped, bilinear by default**; trilinear/anisotropic only where needed.

---

## 2. Optimization process

- Set budgets: frame time first; also triangles, CPU cycles, vertex cycles, fragment cycles,
  bandwidth.
- **Fragment-cycle budget per pixel** ≈
  `(shader_cores × GPU_clock × 0.8) / (width × height × target_fps × 2.5)`
  (0.8 = realistic utilization, 2.5 = average overdraw). Spend more cycles on near objects,
  fewer on far ones. Use **Mali Offline Compiler** for real cycle counts (not instruction counts).
- Loop: measure → find bottleneck → change one thing → verify. Bottlenecks move between CPU,
  vertex, fragment and bandwidth — re-measure all of them.
- Pitfalls: FPS hides linear improvements; don't tune fragment shaders when vertex- or
  CPU-bound; VSync must be off while measuring (on for shipping — it saves power).
- Release builds for profiling: no debug output, **at most one `glGetError()` per frame**.
- Tools (Arm Performance Studio): **Streamline** (CPU/GPU counters, bandwidth, Performance
  Advisor), **RenderDoc for Arm GPUs**, **Mali Offline Compiler**, **Frame Advisor**.
  Khronos validation layers can add Arm-specific best-practice warnings
  (`VALIDATION_CHECK_ENABLE_VENDOR_SPECIFIC_ARM`).

### Bandwidth is the hidden bottleneck
If optimizing the "bottleneck" processor changes nothing, suspect bandwidth. Reduce it with:
back-face and frustum culling, smaller/lower-bit-depth/compressed textures, atlases and packed
channels, mipmaps and mesh LOD, trilinear/anisotropic only on selected objects, and less overdraw.

### Desktop → mobile ports
Front-to-back opaques, texture compression, fewer triangles, shorter shaders, smaller textures,
and **no overly conservative Vulkan barriers** (they serialize the two hardware slots).

---

## 3. Application logic & CPU overhead

### Draw calls
- Batch objects sharing state; instance repeated meshes (per-instance culling is still possible).
- Don't make batches so big that frustum culling and front-to-back sorting stop working.
- Cull on the CPU: bounding-volume frustum tests, portal/occlusion culling. Expect the GPU to cull
  only ~50% (back faces) — much higher GPU cull rates mean CPU culling is too weak.
- Minimize state changes: group by texture/state, use atlases, track state and skip redundant
  `glEnable`/`glDisable`.

### Draw order and hidden-surface removal
- Opaques front-to-back with blending off, then transparents back-to-front.
- **FPK** (Mali-T620+) removes some occluded fragments early ZS misses, but don't rely on it.
  FPK fails with blending, framebuffer fetch, late ZS, and small triangles.
- **Fragment Prepass** (Mali-G725 / Immortalis-G925+) removes overdraw almost independent of
  draw order, so CPU sorting can be relaxed on those GPUs. It stops for the rest of a tile at the
  first incompatible draw:
  - transparent draws that write depth/stencil
  - depth/stencil-only writes after a transparent draw
  - draws whose memory side-effects feed color computation
  - draws writing a subset of the previous draw's render targets
  - draws whose shading depends on coverage (centroid, coverage in shader, cross-lane reads of
    color attachments)

  Also: avoid mid-frame depth clears; avoid late-Z or keep its computation small; keep the
  G-buffer ≤ 128 bpp (≤ 256 bpp at most); put prepass-breaking draws as late as possible.
- **Avoid depth pre-passes** — on Mali the doubled draws, vertex shading and bandwidth usually
  cost more than the overdraw they save.

> [Vendor conflict] NVIDIA's guide suggests trying a depth pre-pass when fragment-bound, and
> Qualcomm documents Fast-Z for depth-only passes. Arm explicitly recommends against it on Mali.

### GLES pipelining (don't drain the GPU)
- Avoid synchronous calls: `glFinish`, synchronous `glReadPixels`, `glCopyTexImage` /
  `glTexSubImage` / `glMapBufferRange` (without `GL_MAP_UNSYNCHRONIZED_BIT`) on resources still
  referenced by in-flight draws.
- Don't use `GL_MAP_INVALIDATE_RANGE_BIT` / `GL_MAP_INVALIDATE_BUFFER_BIT` (can create resource
  ghosts on some drivers). Don't `glFlush` to split passes.
- Read pixels asynchronously into a PBO; only wait on fences/queries whose results are surely ready.
- Modifying a referenced resource makes the driver **ghost** it (allocate a copy) — costs CPU and
  memory churn. Use **N-buffered resources** and pipeline updates.
- **Avoid Separate Shader Objects** (they block link-time optimizations); if forced, strip unused
  outputs manually.

### Vulkan pipelining
- Submit command buffers often (e.g. per major render pass), not once at end of frame.
- Produce data **earlier** in the pipeline than it's consumed (compute → vertex is good; fragment →
  vertex/compute creates bubbles). If a backwards dependency is unavoidable, put independent work
  between producer and consumer.
- Read results back to the CPU via fences, asynchronously. **Never `vkQueueWaitIdle` /
  `vkDeviceWaitIdle`** in the frame.

### Vulkan synchronization
| Hardware slot | Vulkan stages |
|---|---|
| Vertex / compute | `DRAW_INDIRECT`, `VERTEX_*`, `TESSELLATION_*`, `GEOMETRY_SHADER`, `COMPUTE_SHADER`, `TRANSFER` |
| Fragment | `EARLY_FRAGMENT_TESTS`, `FRAGMENT_SHADER`, `LATE_FRAGMENT_TESTS`, `COLOR_ATTACHMENT_OUTPUT`, `TRANSFER` |

- Vertex/compute → fragment dependencies are cheap; fragment → vertex/compute are expensive.
- Never use pipeline-draining pairs: `BOTTOM_OF_PIPE→TOP_OF_PIPE`, `ALL_GRAPHICS→ALL_GRAPHICS`,
  `ALL_COMMANDS→ALL_COMMANDS`.
- Render pass → render pass: `srcStageMask = ALL_GRAPHICS`, `dstStageMask = FRAGMENT_SHADER`.
- Semaphores assume `BOTTOM_OF_PIPE` as source — use them only across queues, never for
  same-queue dependencies. Don't signal a `VkEvent` and wait on it immediately — use a barrier
  (`vkCmdPipelineBarrier2` can merge several).
- Fewer barriers with minimal stage masks; don't create false dependencies when merging.
- `TRANSFER` may run on either slot (buffer→buffer runs on vertex/compute). Prefer zero-copy;
  review transfer placement.

### Attachment grouping (Mali-G710+)
Draws that only **read** an attachment can run in parallel; writes serialize. Parallelism is per
attachment, not per channel — split an attachment if its channels have separate readers/writers.

### Queries
Read results only when known to be available. Use "any samples passed"
(`GL_ANY_SAMPLES_PASSED`; Vulkan without `VK_QUERY_CONTROL_PRECISE_BIT`) unless exact counts are
needed.

### Shader / pipeline creation
- GLES: compile and link at activity/level load; store program binaries to disk. Don't rely on the
  Android blob cache (default ~64 KB per app — too small; Arm advises OEMs to raise it to 512 KB–1 MB).
- Vulkan: create pipelines at load; use a `VkPipelineCache` and serialize it to disk. Caches also
  help partial recompiles. Mali **ignores** `DERIVATIVE_BIT`, `ALLOW_DERIVATIVES_BIT` and
  `DISABLE_OPTIMIZATION_BIT`.

### Vulkan memory
- **Don't use `vkAllocateMemory` as a general allocator** (each call is a kernel call); sub-allocate
  from large blocks. Use `VK_KHR_dedicated_allocation` to decide when dedicated allocations help.
- Memory types:

| Use | Memory type |
|---|---|
| CPU write-only / immutable data | `HOST_VISIBLE | HOST_COHERENT` (uncached; write sequentially / `memcpy`) |
| Data the CPU reads back | `HOST_VISIBLE | HOST_COHERENT | HOST_CACHED`, else `HOST_VISIBLE | HOST_CACHED` (+ explicit flush/invalidate) |
| Transient attachments only | `LAZILY_ALLOCATED` (with `TRANSIENT_ATTACHMENT`) |
| `VK_EXT_host_image_copy` | `HOST_CACHED` |

- **Never read from uncached mapped memory** (GLES `glMapBufferRange` too) — and don't keep
  allocator metadata there.
- Persistently map frequently written buffers (uniforms, dynamic vertices).

### Command buffers and pools
- `ONE_TIME_SUBMIT_BIT`; rebuild per frame. `SIMULTANEOUS_USE_BIT` only instead of manual replay.
- Don't create pools with `RESET_COMMAND_BUFFER_BIT`; call `vkResetCommandPool` periodically instead
  of `vkResetCommandBuffer`. Mali ignores `TRANSIENT_BIT` and `vkTrimCommandPool`.
- Secondary command buffers are fine for multithreaded recording, but minimize invocations per
  frame (no native support before Mali-G710) and never set `SIMULTANEOUS_USE_BIT` on them.

### Descriptor sets
- Pack bindings tightly — no holes, no unused entries. `stageFlags = VK_SHADER_STAGE_ALL` costs nothing.
- Don't call `vkAllocateDescriptorSets` on hot paths; reuse and update unreferenced sets rather than
  resetting pools. Mali ignores `FREE_DESCRIPTOR_SET_BIT` (still spec-compliant handling required).
- Use `*_DYNAMIC` buffers for the same buffer at different offsets — but not if the offset never
  changes (small extra cost).
- With `VK_EXT_descriptor_indexing` (bindless), prefer **SSBOs over UBOs**.

---

## 4. Vertex processing

- Artist-side: fewest vertices that keep the silhouette, no duplicated vertices, normal maps for
  detail, dynamic LOD, back-face culling.
- **Triangle density: aim for ≥ 10–20 fragments per triangle**; no micro-triangles.
- Prefer near-equilateral triangles; **avoid triangle fans** (dense centre, partial 2×2 quads).

### Indexed draws
- Use indexed draws when vertices are reused; optimize index order for the post-transform cache.
- Index buffers should reference the whole vertex range they draw; give each LOD its own contiguous
  vertex range (don't sparsely sample the full mesh). `glDrawRangeElements` for volatile data.
- **Don't**: use client-side index buffers; modify index buffer contents (driver rescans ranges);
  use sparse indices; index trivially simple geometry (quads, point lists).
- Smallest index type, **never 32-bit**. Strips over lists. **Primitive restart over degenerate
  triangles.**

> [Vendor conflict] Qualcomm advises avoiding `primitiveRestartEnable` on Adreno (multiple draws are
> faster); Arm prefers primitive restart to degenerate triangles on Mali.

- **Index sparsity** (Midgard/Bifrost, before Mali-G77): memory is reserved for the min..max index
  span per draw, with a 180 MB geometry limit; sparse indices or huge geometry can cause
  `VK_ERROR_DEVICE_LOST`. Keep indices spatially coherent, merge draws, don't encode metadata in
  index values.

### Attributes
- **FP32 for positions; lower precision for everything else** (8/16-bit, `RGB10_A2`; conversion on
  load is free). Prefer `uvec` over `ivec`.
- Don't upload FP32 data and read it as `mediump`.
- Mark FP16-sufficient vertex outputs `RelaxedPrecision`.
- **Layout: one tightly packed position-only buffer + one interleaved buffer for the rest** (IDVS
  fetches positions first). Not one buffer per attribute. **Don't pad strides** to powers of two.
  Constant per-draw values go in uniforms, not attributes. Make position-only streams for shadow passes.
- **Varyings: `mediump`** for normals, colors, UVs of non-tiled textures ≤ 512×512; `highp` only for
  world positions and large/heavily wrapped UVs. Drop unused outputs.

### Instancing
One interleaved instance buffer per draw (not several); a power-of-two vertex count per instance;
prefer `gl_InstanceID` lookups into UBOs/SSBOs over per-instance attributes when data is larger.

### Tessellation & geometry shaders
- **Avoid geometry shaders** (use compute; instance quads instead of point expansion).
- Tessellation only after LOD and geo-mipmapping are ruled out; if used: refine silhouettes only,
  cull patches (`glPrimitiveBoundingBox` or frustum tests in the control shader), clamp max factors,
  never combine with geometry shaders or transform feedback. Watch triangle counters — tessellation
  hides its triangle count.
- Avoid `VK_EXT_transform_feedback` — use compute.

---

## 5. Fragment processing

### Render passes — OpenGL ES
- Pass begins on binding the `GL_DRAW_FRAMEBUFFER`, ends when the binding changes.
- At pass start **clear (unmasked, whole attachment) or invalidate every attachment**; at pass end
  `glInvalidateFramebuffer` anything not needed, before switching FBOs. Scissor for sub-regions.
- **Render each FBO once per frame** — don't switch away and back (Valhall flushes on
  `glBindFramebuffer`). No `glFlush`/`glFinish` mid-pass.
- Don't create a packed depth-stencil texture and attach only one component.

### Render passes — Vulkan
- `loadOp = CLEAR` or `DONT_CARE`; `LOAD` only if the algorithm needs prior contents.
- `storeOp = DONT_CARE` for transient data; `storeOp = NONE` for read-only attachments you keep but
  didn't modify.
- Single-pass attachments: `TRANSIENT_ATTACHMENT` + `LAZILY_ALLOCATED` memory.
- **Don't** clear with `vkCmdClearAttachments` or a constant-color shader; don't set load/store ops on
  attachments the pass doesn't use.
- **Don't upscale with `vkCmdBlitImage`**, especially followed by a `LOAD_OP_LOAD` UI pass — sample
  the low-res image in the native-res pass instead.

> [Vendor conflict] Qualcomm says blits are the faster upscale on Adreno; Arm and Samsung prefer a
> full-screen sampling pass. Profile per vendor.

### MSAA
- **4× MSAA is cheap** (samples live in tile memory) — use it; check performance above 4×.
- GLES: `EXT_multisampled_render_to_texture`; never resolve with `glBlitFramebuffer`.
- Vulkan: resolve with `pResolveAttachments`; MSAA image `CLEAR/DONT_CARE` load, `DONT_CARE` store,
  `LAZILY_ALLOCATED`; never `vkCmdResolveImage`. Inline resolve of 1080p 4× at 60 fps ≈ 0.5 GB/s vs
  ≈ 3.9 GB/s for a manual resolve.
- Subpasses with different sample counts can't merge — keep later subpasses at the same MSAA level
  and resolve on write-out.

### Multipass / deferred shading (Vulkan subpasses)
- Keep the G-buffer in tile memory: aim for **≤ 128 bits per pixel** of color (older GPUs have
  128 bpp, Mali-G72+ up to 256, recent up to 1024; larger budgets shrink tiles). Example 128-bit
  layout: light `B10G11R11_UFLOAT`, albedo `RGBA8`, normal `RGB10A2`, material `RGBA8`.
- Put the final output (light) as **attachment #0**.
- After the G-buffer subpass, use `DEPTH_STENCIL_READ_ONLY_OPTIMAL` for depth; input attachments
  `SHADER_READ_ONLY_OPTIMAL`.
- Subpass dependencies with `VK_DEPENDENCY_BY_REGION_BIT`.
- Merge conditions: merging saves a write/read; **fewer than 9 unique color+input attachments**
  (depth excluded); same depth/stencil attachment throughout; same sample count.
- `LAZILY_ALLOCATED` for all G-buffer attachments; store only the final color.
- `VK_KHR_dynamic_rendering` disables subpass fusion; on driver r50+ use
  `VK_KHR_dynamic_rendering_local_read` to keep tile-local reads.
- Verify merging via physical tile counts in counters; high late-ZS counts suggest depth isn't
  read-only.

### HDR formats
`RGB10_A2` (unorm) for modest range; **`B10G11R11` float (32 bpp)** for HDR; `RGBA16F` only if
B10G11R11 quality is insufficient or alpha is needed.

### Stencil
Use `KEEP` instead of `REPLACE` when the value doesn't change; reset stencil in the second draw of a
mask/draw pair instead of a separate clear. Stencil writes prevent fast fragment rejection.

### Blending
- Cheap on Mali (destination is in tile memory), but **disables early ZS and FPK** for those draws.
- Prefer blending on **unorm** formats; Valhall accelerates simple FP16 / R11G11B10 blends but not
  advanced (logic op, min/max). Avoid blending on (multisampled) float framebuffers.
- Disable blending and alpha-to-coverage for opaque objects — don't just set alpha = 1.0, and don't
  leave UI code with blending always on.
- Split large UI sprites into opaque and transparent parts; watch per-pixel blended layer counts.

### Transaction elimination (unchanged tiles skip write-back)
Requires 1 sample, 1 mip level, `COLOR_ATTACHMENT` usage, not `TRANSIENT`, 16×16 effective tiles.
Keep color attachments in **safe layouts** (`COLOR_ATTACHMENT_OPTIMAL`, `SHADER_READ_ONLY_OPTIMAL`,
`TRANSFER_SRC_OPTIMAL`, `PRESENT_SRC_KHR`, `ATTACHMENT_OPTIMAL`, `READ_ONLY_OPTIMAL`); transitioning
to an unsafe layout (incl. `UNDEFINED`, `GENERAL`, `RENDERING_LOCAL_READ`) invalidates signatures.
Skip writes with `storeOp = DONT_CARE`, not by transitioning to `UNDEFINED`.

### Variable rate shading
Per-draw VRS for fast-moving, out-of-focus or particle content; attachment VRS for
luminance/depth/motion-driven rates; both can combine. Start with 8×8 attachment tiles, then try
larger; rates above 2×2 rarely pay off (better on post-Immortalis-G720 GPUs). Build rate images
with subgroup ops; no reprojection needed (clamp to 2×2 if artifacts). VRS attachments can't use
AFBC.

---

## 6. Buffers and textures

### GLES buffer updates
- Cycle through N buffers so updates never touch in-flight data; or map with
  `GL_MAP_UNSYNCHRONIZED_BIT` and write only unreferenced regions.
- Prefer full replacement with `glBufferData` over partial updates; `glBufferSubData` at most once
  per buffer per frame or two.

### Robust buffer access
Enable `robustBufferAccess` only for debugging (or untrusted draw parameters) — it slows UBO and SSBO
access. Toggling it is a good way to find out-of-bounds causes of `DEVICE_LOST`.

### Push constants vs. UBOs
**On Mali, push constants are no faster than UBOs.** Avoid dynamic indexing in either.

### Staging buffers
Avoid unless needed for tiled-optimal images. `VK_EXT_host_image_copy` (driver r50+) copies on the
CPU directly into images — use `HOST_CACHED` memory and block-aligned extents; it can't be used
with AFBC/AFRC images.

### Texture sampling cost (relative to bilinear 2D = 1×)
| Case | Cost |
|---|---|
| Nearest, bilinear, `LINEAR_MIPMAP_NEAREST` | 1× |
| Trilinear (`LINEAR_MIPMAP_LINEAR`) | 2× |
| 3D textures | 2× |
| FP32 formats | 2× |
| Depth with compare (shadow maps) on Valhall | 2× |
| Cube maps | 1× per face touched |
| YUV (Mali-G51+) | 1× |
| N× anisotropic (bilinear) | up to N× |
| N× anisotropic (trilinear) | up to 2N× |

- Lowest resolution and narrowest format that look acceptable; **ASTC** (or ETC2) offline;
  **mipmaps for all 3D textures**; trilinear only where detail demands it.
- **`mediump` samplers** (`highp` can be half speed).
- HDR textures: `RGB10_A2` / `RGB9_E5` instead of FP16/FP32.
- ASTC decode mode extensions (`EXT_texture_compression_astc_decode_mode`,
  `VK_EXT_astc_decode_mode`) to lower filtering precision.
- Prefer `texture()` / `texelFetch()` over `imageLoad()`. Avoid `textureGrad()`; if needed, keep
  derivatives uniform per 2×2 quad (`dFdxCoarse` / `dFdyCoarse`).
- **Anisotropy**: start at max 2×; 2× bilinear AF is often faster *and* better than isotropic
  trilinear. Apply AF/trilinear only to objects that benefit.

### Texture & sampler descriptors (descriptor-cache friendliness)
- GLES: identical wrap modes on S/T/R, no `CLAMP_TO_BORDER`, default LOD/base-level/swizzle,
  max anisotropy 1.0 unless AF is wanted.
- Vulkan sampler: identical `addressModeU/V/W` (W too, even for 2D), `mipLodBias = 0`,
  `minLod = 0`, **`maxLod = VK_LOD_CLAMP_NONE`** (never the actual last mip level — reduces filtering
  throughput), anisotropy off, border `FLOAT_TRANSPARENT_BLACK`, normalized coordinates.
  Image views: identity swizzles, `baseMipLevel = 0`.
- To emulate GL `NEAREST`/`LINEAR` min filters on mipmapped textures, make a view of mip 0 only
  rather than using `maxLod = 0.25`.
- Combined or separate samplers both fine — use separate if it reduces sampler count.
- Use tightly packed swizzles from red (`.r`, `.rg`, `.rgb`, `.rgba`); remap others (e.g. ASTC
  normal maps' `.ra`) with sampler/view swizzles.

> [Vendor note] Qualcomm prefers `COMBINED_IMAGE_SAMPLER` on Adreno; Arm is neutral.

### sRGB
Free to sample, render and blend on Mali — use sRGB textures and framebuffers (ASTC has sRGB modes)
instead of 16-bit linear formats.

### AFBC (lossless framebuffer compression)
- Read GPU-rendered images with `texture()` / `texelFetch()`, **not `imageLoad` / `imageStore`**
  (forces decompression). Put the most volatile bits in the least significant bits when packing.
- Vulkan requirements: `SAMPLE_COUNT_1`, `IMAGE_TYPE_2D`, `TILING_OPTIMAL`, supported format
  (Valhall: any ≤ 32-bit format; Mali-G710+: also RGBA16). **`STORAGE_BIT` or `ALIAS_BIT` disables
  AFBC**; `TRANSIENT_ATTACHMENT_BIT` / `MUTABLE_FORMAT_BIT` disable it before Valhall. Only set
  needed flags.
- Check with `VkImageCompressionPropertiesEXT` via `vkGetImageSubresourceLayout2*`.

### AFRC (lossy fixed-rate compression; Mali-G510/G310/G715+, Immortalis)
Off by default. Enable for swapchains (`VK_EXT_image_compression_control_swapchain` /
`EGL_EXT_surface_compression`) — the safest use — or render targets
(`VK_EXT_image_compression_control` / `GL_EXT_texture_storage_compression`); 2:1 to 4:1. 2D only, no
mutable views, storage images or MSAA; don't combine with `EGL_KHR_partial_update`. To disable AFRC
use `VK_IMAGE_COMPRESSION_DEFAULT_EXT`, **not** `DISABLED_EXT` (that also kills AFBC).

### Runtime-generated textures
Offline ASTC/ETC2 for static content; for runtime data rely on AFBC (lossless) or AFRC (lossy,
smaller footprint); a compute-shader encoder (ASTC subset or ETC2) is a last resort.

---

## 7. Compute

- **Prefer fragment shaders for image processing** (fixed-function interpolation, tile write-back,
  AFBC, transaction elimination). Use compute for shared-data algorithms (e.g. FFT).
- Don't post-process fragment output with compute (backwards dependency → bubble).
- Read with `texture()` / `texelFetch()`; make each 2×2 thread quad's `imageStore` addresses fall
  in one 64-byte line (shape workgroups to the image's tiling).
- **Workgroup size: baseline 64, multiple of 4, ≤ 64 threads**; try smaller first with
  barriers/shared memory; square (e.g. 8×8) for 2D images. Subgroups are ≤ 16 wide — don't assume
  32/64-wide warps or skip barriers on that basis.
- **No dedicated shared memory** (it's cached system RAM): keep it small, reduce precision, don't
  copy global → shared, prefer splitting setup/work/reduction into separate dispatches over
  `localInvocationID == 0` + barrier patterns.
- **Atomics**: avoid cross-core contention; space atomics 64 bytes apart; accumulate in shared
  memory then push one global atomic per workgroup.

---

## 8. Shader code

| Rule | Detail |
|---|---|
| **`mediump` / FP16** | Full-rate FP16 halves resources vs `highp`. `lowp` = `mediump` on Mali. Explicit FP16 via `VK_KHR_shader_float16_int8` + `VK_KHR_16bit_storage`; vectorize (`f16vec2/4`). FP16 fine for normals, colors, centered data, camera-relative positions; not for world positions or UI UVs. Center ranges on zero (−π..π). Watch Inf/NaN (ESSL3/Vulkan propagate). Never validate `mediump` on desktop GPUs (they run it at fp32). |
| **Check built-in precisions** | e.g. `gl_LastFragData` / `gl_LastFragColorARM` are `mediump` — misuse overflows. |
| **Vectorize** | Midgard is SIMD; write vector math. All generations benefit from vector memory access; keep a quad's (Bifrost) / warp's accesses adjacent. |
| **Hand-optimize** | The compiler can't reorder FP math safely; refactor (e.g. `(A+B)*0.5`), use built-ins, use `vkCmdFillBuffer` instead of shader fills. |
| **Inspect SPIR-V** | DXC emits `NoContraction` when `fma()`/`mad()` are used, which disables optimizations for the whole shader — plain `a*b+c` is faster. Check with `spirv-dis` and Mali Offline Compiler. |
| **Instruction cache** | Shorter shaders, low divergence, moderate unrolling, no duplicate programs. Many visible layers per tile increase I-cache pressure. |
| **Uniforms** | ~128 bytes can be promoted to registers. Avoid padding/constant elements; static values → `#define` / specialization constants; GLES `glUniform*` over UBOs; column-major matrices in UBOs. No dynamic indexing of uniform arrays (incl. `gl_InstanceID`-indexed). |
| **Uniform subexpressions** | Compute uniform-only math on the CPU. |
| **Uniform control flow** | Branches on uniforms → `#define` / specialization constants per variant. |
| **Branches** | Minimize divergence; `min/max/clamp/mix` for small branches; but don't evaluate several expensive paths and `mix()` — branch instead. |
| **Discard / alpha-to-coverage** | Force late ZS. Minimize; draw alpha-tested geometry front-to-back with depth testing; for deferred light volumes using discard, don't write depth/stencil. |
| **Multi-Draw Indirect** | `vkCmdDraw*IndirectCount` (Vulkan 1.2 / `VK_KHR_draw_indirect_count`) for GPU-driven rendering; avoid reading `gl_BaseVertex` / `gl_BaseInstance` (significant penalty). |
| **Timestamps** | They add overhead and serialization — don't ship them. |

---

## 9. Ray tracing (Immortalis GPUs)

- **Prefer ray queries** (`VK_KHR_ray_query`) in fragment or compute shaders over ray-tracing
  pipelines. Avoid ray queries in vertex shaders and inside RT-pipeline shaders.
- Acceleration structures: **triangles, not AABBs**; minimal triangle counts; one TLAS (no dynamic
  TLAS selection); `PREFER_FAST_TRACE` for static BLAS; `PREFER_FAST_BUILD` + `ALLOW_UPDATE` for
  TLAS and animated BLAS (refit each frame, occasional full rebuild); `VK_GEOMETRY_OPAQUE_BIT_KHR`
  wherever possible; batch builds with a shared scratch buffer; group static geometry into one BLAS,
  but split BLAS with large empty regions and merge heavily overlapping ones.
- Fewer rays: lower resolution + upscale, checkerboarding, temporal accumulation, hybrid with
  SSR/shadow maps; skip shadow rays for back-facing or out-of-range pixels.
- Coherence: hard shadows and mirror reflections are faster than soft/glossy; avoid stochastic
  divergence. Short rays (large `tMin`, small `tMax`), small payloads, simple shaders.
- Ray-query rules: one `rayQueryProceedEXT` per `rayQueryInitializeEXT`; static flags (not from
  UBOs). Shadows: `TerminateOnFirstHit | CullNoOpaque | SkipAABB` (fastest). Don't put initialize/
  proceed inside conditionals or recursion (a `while (proceed)` loop is fine for non-opaque
  geometry). Use face culling only when needed (prefer a `tMin` bias). Confirm with Mali Offline
  Compiler that the hardware path is used.
- RT pipelines: monolithic (no pipeline libraries); no ray queries inside hit/miss shaders; minimize
  any-hit/closest-hit shaders and SBT entries; consider one bindless descriptor set. Avoid
  `NO_DUPLICATE_ANY_HIT_INVOCATION` unless necessary.
- Fragment shading after hits: prefer full-screen triangles to quads; use explicit texture LOD.

---

## 10. System integration

- **EGL**: avoid `EGL_BUFFER_PRESERVED` (forces a full-screen readback); use
  `EGL_KHR_partial_update` + `EGL_KHR_swap_buffers_with_damage` for partial updates, but not when
  redrawing the whole frame. If the whole frame is redrawn anyway, `glClear` first.
- **Swapchain images**: 2 if always faster than vsync (saves memory), **3 if ever slower** (double
  buffering drops 50 fps to 30 fps on a 60 Hz panel).
- **Pre-rotation**: set `preTransform = currentTransform`; recreate the swapchain on
  `VK_SUBOPTIMAL_KHR` / `VK_ERROR_OUT_OF_DATE_KHR`. Other transforms may cost a compositor GPU pass.
- **Acquire semaphore wait**: `pWaitDstStageMask = COLOR_ATTACHMENT_OUTPUT_BIT` (waiting earlier
  stalls vertex/compute).
- Linear framebuffers: align rows to 16 pixels or 64 bytes; use power-of-two pixel formats
  (RGBX8, not RGB8).
- `VK_EXT_private_data`: reserve slots at device creation (usually one; each costs 8 bytes per
  object); otherwise keep app-side storage.
- Avoid `VK_EXT_transform_feedback`.

---

## 11. Review checklist

- [ ] Profiled in ms with VSync off on Mali hardware; budgets set; Streamline/Offline Compiler used
- [ ] Draw calls < 500 (GLES) / < 1000 (Vulkan); CPU culling; batching/instancing
- [ ] Opaque front-to-back with blending off; transparents last; no depth pre-pass
- [ ] No discard / alpha-to-coverage / depth writes in the opaque path; prepass-breaking draws late
- [ ] GLES: no sync stalls, N-buffered updates, unsynchronized maps, no SSOs, async readback via PBO
- [ ] Vulkan: frequent submits, no backwards dependencies without filler work, no WaitIdle, narrow barriers, no same-queue semaphores
- [ ] Shaders/pipelines created at load; binaries/pipeline caches persisted
- [ ] Sub-allocated Vulkan memory; correct memory types; no CPU reads from uncached memory
- [ ] ONE_TIME_SUBMIT command buffers; pools reset, no RESET_COMMAND_BUFFER_BIT
- [ ] Packed descriptor sets; no hot-path allocation; dynamic offsets only when offsets change
- [ ] ≥ 10–20 px per triangle; LODs; no fans; no geometry shaders; tessellation justified
- [ ] 16/8-bit indices, strips + primitive restart, coherent indices, no client-side or modified index buffers
- [ ] Position-only buffer + interleaved attribute buffer; FP32 positions only; mediump varyings
- [ ] Every pass: clear/DONT_CARE load, DONT_CARE/NONE store, transient + lazily allocated attachments
- [ ] GLES: each FBO bound once per frame; invalidate at pass end
- [ ] 4× MSAA resolved inline
- [ ] Deferred: subpasses merged, ≤ 128-bit G-buffer, light = attachment 0, read-only depth, BY_REGION deps
- [ ] HDR in B10G11R11 / RGB10_A2; sRGB textures/targets
- [ ] Blending only where needed, on unorm targets
- [ ] Safe layouts kept for transaction elimination
- [ ] ASTC + mipmaps; bilinear default; ≤ 2× anisotropy unless justified; mediump samplers
- [ ] Sampler settings compact-cache friendly (`maxLod = VK_LOD_CLAMP_NONE`, identical address modes)
- [ ] No imageLoad/imageStore on rendered images (AFBC kept); no STORAGE/ALIAS flags on render targets
- [ ] AFRC considered for swapchain; disabled via DEFAULT_EXT, not DISABLED_EXT
- [ ] Fragment shaders for image processing; compute workgroups ≤ 64, multiples of 4
- [ ] mediump/FP16 maximized and vectorized; no NoContraction in SPIR-V; uniforms ≤ ~128 B and statically indexed
- [ ] robustBufferAccess off in release
- [ ] Swapchain 3 images (if ever below vsync), pre-rotated, acquire wait at COLOR_ATTACHMENT_OUTPUT

### Further resources (from the Arm guide)
- Arm GPU Datasheet and Arm GPU Performance Counters (Arm developer site)
- Arm Performance Studio: Streamline, RenderDoc for Arm GPUs, Mali Offline Compiler, Frame Advisor
- Khronos Vulkan Samples (originated from Arm's mobile best-practice samples): https://github.com/KhronosGroup/Vulkan-Samples
- Arm community blog: *Hidden Surface Removal in Immortalis-G925: The Fragment Prepass*;
  *Vulkan Best Practices – Memory limits with Vulkan on Mali GPUs*;
  *Killing Pixels – A New Optimization for Shading on ARM Mali GPUs*
