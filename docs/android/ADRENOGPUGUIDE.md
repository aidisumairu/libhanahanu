# ADRENOGPUGUIDE.md — Qualcomm Adreno GPU Best Practices for Agents

Rules for agents writing, reviewing, or optimizing Vulkan / OpenGL ES code that runs on
**Qualcomm Snapdragon (Adreno) GPUs** — the GPU in most non-Samsung-Exynos, non-Pixel-Tensor
Android phones. Distilled and rewritten from Qualcomm's *Adreno GPU* developer guide
(80-78185-2), mainly the "Adreno GPU on Mobile: Best Practices" chapter:

- Index: https://docs.qualcomm.com/doc/80-78185-2/topic/gpu.html
- Mobile best practices: https://docs.qualcomm.com/doc/80-78185-2/topic/mobile_best_practices.html
- Device limits referenced below ("spec sheets"): https://docs.qualcomm.com/doc/80-78185-2/topic/spec_sheets.html

> Coverage note: the mobile best-practices page is very long. Sections from the start through
> raytracing were captured in detail. For the sections after that (queries, HDR setup, VRS, XR,
> driver-version workarounds) only Qualcomm's own summary bullets were captured. Those are marked
> **[summary only]**; read the source before relying on details there.

Companion guides: `OPENGLESGUIDES.md` (Android GLES basics), `OPENGLESGUIDESNVIDIA.md`
(generic GLES performance), `OPENGLESGUIDESSAMSUNG.md`, `VULKANGUIDESSAMSUNG.md`, `MALIGPUGUIDE.md`.

---

## 0. Architecture in one paragraph (why the rules exist)

Adreno is a **tile-based** GPU with fast on-chip tile memory called **GMEM**. A render pass is
normally split into **bins** (tiles): a *binning pass* runs a stripped **position-only vertex
shader** to sort triangles into bins, then each bin is rendered in GMEM and *resolved*
(stored) to system memory. **FlexRender** lets the driver switch per surface between this
**binned (GMEM) mode** and **direct mode** (render straight to system memory). **Concurrent
binning** overlaps the next pass's binning with the current pass's rendering. **LRZ** (low-res
Z), **early-Z** and **Fast-Z** reject hidden work cheaply. **UBWC** compresses framebuffer
traffic. The shader core is **unified and scalar**; fp16 can be ~2× faster and more efficient
than fp32. Almost every rule below protects one of these mechanisms.

---

## 1. TL;DR — rules an agent must apply by default

1. **Prefer Vulkan over OpenGL ES** on Adreno (more performant, debuggable, featureful).
2. **Minimize render passes**; merge consecutive passes that target the same color format.
3. **Never load or store attachments you don't need.** Vulkan: `LOAD_OP_CLEAR`/`DONT_CARE`,
   `STORE_OP_DONT_CARE`. GLES: `glClear` at start, `glInvalidateFramebuffer` at end.
4. **Don't break LRZ / early-Z**: avoid `discard`, shader depth writes, alpha-to-coverage,
   stencil, `ALWAYS`/`NOT_EQUAL` depth funcs and depth-direction changes. Do any of these as
   late in the frame as possible.
5. **Maximize fp16** (`mediump` / `RelaxedPrecision`, ideally strict half types).
6. **Keep shaders small**: fit the instruction cache, minimize GPRs (registers).
7. **Avoid `VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT`** (hurts performance, disables UBWC; avoid
   especially before Adreno 750).
8. **Swapchain: `VK_PRESENT_MODE_FIFO_KHR`, `minImageCount = 3`, use pre-rotation.**
9. **Create all pipelines / link all programs at load time**; cache GLES program binaries.
10. **Group graphics submits together and compute dispatches together** — don't interleave.

---

## 2. Renderer architecture

### Render passes
- Merge consecutive passes using the same color format into one (disable unused depth/stencil
  rather than starting a new pass).
- To combine results of multiple passes (deferred lighting, transparent over opaque), prefer
  **alpha blending** over `discard`, shader branching, stencil tricks or compute.
- **Depth-only passes** (e.g. depth pre-pass): use an **empty fragment shader** and disable
  color writes so **Fast-Z** engages.
- Invalidate framebuffer contents as early as possible so GMEM isn't needlessly resolved:
  - **Vulkan**: correct `VK_ATTACHMENT_LOAD_OP_CLEAR` / `_DONT_CARE`;
    `VK_QCOM_render_pass_shader_resolve` for non-standard shader resolves.
  - **GLES**: `glInvalidateFramebuffer()` (or `glInvalidateSubFramebuffer()` for a rect),
    `glClear()` to avoid GMEM loads, `EXT_discard_framebuffer` on ES 2.0. Also minimize
    GMEM stores.

### Vulkan subpasses (subpass merging)
A correctly structured multi-subpass render pass runs the whole subpass chain per tile in
GMEM — Qualcomm reports frame-time gains above 10%. Checklist for a mergeable render pass:
- More than one subpass, using input attachments.
- Each resolve attachment used in exactly one subpass.
- `srcAccessMask` is not `VK_ACCESS_SHADER_WRITE_BIT`; `dstAccessMask` is not
  `VK_ACCESS_SHADER_READ_BIT`.
- From the second subpass that reads input attachments onward,
  `dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT`.
- Merging only happens in **binned** mode. Verify with Snapdragon Profiler's
  *Rendering Stages* metric (Trace capture).

### API-specific shipping settings
- **Vulkan**: pass `VK_PIPELINE_CREATE_LINK_TIME_OPTIMIZATION_BIT_EXT` in shipping builds.
  Prefer **uniform buffers over push constants** for performance on Adreno.
- **GLES**: use the latest ES version available; enable `KHR_no_error` in shipping builds;
  avoid `glFenceSync` / `glClientWaitSync` (swap already synchronizes) unless doing GPU
  write-back (itself discouraged).
- On `VK_ERROR_DEVICE_LOST`, only `VK_EXT_device_fault` may be called; everything else is
  undefined.

### Shader / pipeline switching
- Minimize pipeline and compute-kernel switches; each can force internal synchronization.
- **Separate graphics and compute**: issue a run of graphics submits, then a run of compute
  dispatches — not alternating.
- Within the graphics phase, batch by pipeline: `A, A, B` beats `A, B, A`.

### Images
- Make Vulkan image layouts **as specific as possible** — more important on Adreno than
  on many GPUs.
- Avoid `VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT` (strongly so on devices before Adreno 750).

### Buffers
- Mark buffers read-only wherever possible.
- Data source preference: **vertex buffers** > **uniform buffers** (if the *sum* of all UBOs a
  shader uses stays under ~**7,372 bytes**, i.e. 90% of 8 KB) > **textures** for larger data >
  SSBOs. `maxUniformBufferRange` is a correctness limit, not a performance limit.
- If a UBO exceeds the optimal size, use **static indexing** so the compiler can map only the
  accessed portion into constant RAM.
- **Vulkan**: allocate attachments never read outside the render pass (typical depth buffers,
  MSAA attachments) with `VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT`.

### Swapchain (Android)
- `VK_PRESENT_MODE_FIFO_KHR` with `minImageCount = 3`. `MAILBOX` can render frames that are
  never shown, costing battery and heat.
- Implement **surface pre-rotation** in Vulkan.

### Triangle size
- Aim for every triangle to cover **at least ~4 pixels**; tune LOD accordingly.
- Avoid many triangles much larger than a bin: a triangle spanning several bins is rasterized
  once per bin.

### Features to avoid
- `VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT`
- `VK_EXT_conditional_rendering` (high overhead unless skipping lots of work)
- `VK_EXT_vertex_input_dynamic_state` beyond minimal use (static pipelines are faster)
- `primitiveRestartEnable` (multiple draws almost always faster)
- Tessellation stages, geometry shaders, user clip planes, client-side vertex arrays

### Fragment-bound relief valves
Upscaling (§4), Variable Rate Shading, and framerate extrapolation (Qualcomm sample can nearly
double framerate for fragment-bound apps) — often with little visible quality loss.

---

## 3. Tile-based rendering

### Minimize bins
Fewer bins → less binning overhead. Levers: lower render resolution, VRS / foveation, fewer
MSAA samples (**MSAA 2× is usually close to free**), fewer simultaneous render targets.

### Anti-aliasing
Prefer **MSAA** over post-process AA; on high-density phone screens consider **no AA**.

### What pushes the driver into direct mode (FlexRender)
Heuristics are hidden, but these tend to trigger direct mode:
- High ratio of **vertex-shader texture samples** to vertices
- Very few vertices and/or draws
- Tessellation or geometry shaders

### Concurrent binning
Automatic, but only possible when the render graph has gaps. To keep it working:
- Issue draws that give enough fragment work to overlap the next draw's binning.
- Minimize dependencies — render-pass ordering, barriers, **depth clears** — that force
  synchronous binning. A later pass whose vertex stage depends on an earlier pass's output
  serializes binning.
- **Depth buffer reuse**: either reuse one depth buffer across passes *without clearing or
  invalidating* it, or give each pass its own depth buffer. Re-clearing one shared depth
  buffer within a frame blocks concurrent binning.
- If VSync-limited with one geometry-heavy first surface, schedule independent work before it.
- If CPU-bound and one extra frame of latency is acceptable, keep the GPU queue deeper
  (submit frame N+1 while N is still rendering) so binning overlaps.

### Tile shading Vulkan extensions (manual GMEM control)
- **`VK_QCOM_tile_memory_heap`**: place images/buffers that fit tile memory and are reused
  across passes (e.g. deferred G-buffer, intermediate results) in GMEM. Declare usage with
  `VkTileMemorySizeInfoQCOM`; alias successive resources into the largest needed size.
- **`VK_QCOM_tile_shading`**: always enable **together with** `tile_memory_heap` (alone, the
  driver uses far less GMEM). Always set `VK_DEPENDENCY_BY_REGION_BIT` on subpass
  dependencies and barriers inside per-tile blocks, or tile shading silently deactivates.
- Per-tile draws are for **GPU-driven** rendering (per-tile compute writes an indirect buffer,
  per-tile `vkCmdDrawIndirect*` consumes it). Regular CPU-driven draws inside per-tile blocks
  usually get slower. Per-tile draws skip the visibility pass, so only submit primitives that
  cover the current tile.
- Not supported: fragment-shader image stores to color attachments; any shader stores to
  depth/stencil, resolve or input attachments. Compute stores to color attachments are allowed.
- If the driver chooses direct mode for a surface containing per-tile blocks, performance is
  very poor — restructure to stay binned.

---

## 4. Render surfaces

### Color formats (fastest first)
1. **R10G10B10A2** — hardware-optimized
2. **R11G11B10** — more color depth, no alpha
3. **RGBA16** — when graduated alpha or more depth is needed

Use **sRGB** textures and targets. Vulkan handles sRGB natively; GLES defaults to linear and
needs extra setup.

### Upscaling (fragment-bound content)
Render below native resolution and upscale. Preference order:
1. **Adreno Neural Fusion (ANF)** on Adreno 850+: super resolution and/or frame generation
   (Unity 6.6+ plugin, Unreal 5 plugin, Vulkan C++ SDK).
2. **Snapdragon Game Super Resolution (SGSR)** — single-pass spatial upscaler.
3. **Framebuffer blits**: `vkCmdBlitImage` (hardware-accelerated) or GLES 3.0
   `glBlitFramebuffer`. Qualcomm says a blit is faster than drawing a full-screen quad.
4. **Android SurfaceFlinger**: render at a smaller buffer size and let the compositor do an
   efficient bilinear upscale — `GLSurfaceView.getHolder().setFixedSize(w, h)` (Java) or
   `ANativeWindow_setBuffersGeometry` (native).

> Note: Qualcomm (blit preferred) and Samsung (full-screen quad preferred over
> `vkCmdBlitImage`) disagree on upscale method. Profile on the target device.

### Bandwidth
- Compress textures (4×4-block formats fetch 16 texels per access).
- Use packed vertex formats and indexed draws with the smallest index type.
- Never use client-side vertex arrays in GLES.

### Keep UBWC (bandwidth compression) enabled
`VK_IMAGE_TILING_OPTIMAL` normally uses UBWC. These almost certainly disable it:
- compute-shader access to the image
- `VK_IMAGE_TILING_LINEAR`
- CPU readback, incl. `VK_EXT_host_image_copy` / `VK_IMAGE_USAGE_HOST_TRANSFER_BIT`
- `VK_KHR_fragment_shading_rate`, `VK_EXT_fragment_density_map`
- `VK_IMAGE_CREATE_ALIAS_BIT`, `VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT`
- any sparse binding / residency / aliasing flags

---

## 5. Depth: formats, LRZ, early-Z, Fast-Z

### Depth format (fastest first; all UBWC-compatible)
1. **D16** if no stencil and precision suffices (often true with a well-tuned reversed-Z)
2. **D24_S8** if stencil is needed
3. **D32** if no stencil and D16 is too imprecise

### Things that disable LRZ (low-resolution Z)
- **Until the next depth clear** (test + write off), if followed by a depth write: changing
  depth direction; depth func `ALWAYS` or `NOT_EQUAL`.
- **LRZ writes off until next clear**: fixed-function blending, logic ops, color-masked writes,
  or partial MRT writes followed by a depth write in the same draw; a depth write plus reading
  an attachment modified in an earlier subpass of the same pass; almost any stencil use;
  framebuffer fetch; advanced blend extensions.
- **For the current draw only** (test + write off): fragment shader writes to a UAV/SSBO,
  depth or stencil.
- **Writes off for the current draw**: alpha-to-coverage; fragment shader uses `discard` or
  outputs sample coverage.
- Vulkan secondary command buffers disable LRZ on GPUs **before Adreno 650**.
- LRZ still works in direct mode but helps much less.

### Things that disable early-Z
Shader depth writes, `discard`, shader stencil writes, alpha-to-coverage. Adreno can reject
occluded pixels at up to **4× fill rate**, so keeping early-Z matters.

### Fast-Z
Depth-only passes: empty fragment shader + color writes masked off. For indirect draws with
SSBOs, force it with `layout(early_fragment_tests) in;` in the fragment shader.

---

## 6. Vertex and index buffers

- Bind **one vertex buffer** laid out as: first an interleaved block of only the attributes
  needed to compute **position** (often just `xyz`), then one interleaved block of all other
  attributes. The binning pass then fetches only positions.
- Compress attributes to the smallest acceptable format. Hardware formats: `BYTE`/`UBYTE`,
  `SHORT`/`USHORT`, `FIXED`, `FLOAT`, `HALF_FLOAT`, `INT_2_10_10_10_REV`/
  `UNSIGNED_INT_2_10_10_10_REV` (good for normals). GLES half-float vertices need
  `GL_OES_vertex_half_float`.
- Order vertices/indices for vertex-cache locality (cache sizes are in the spec sheets).
- **Batch VBO updates**: perform all buffer updates before the draws that use them; interleaving
  update → draw → update can make the driver keep multiple copies of the whole VBO.
- **Indices**: Adreno supports 8/16/32-bit. Prefer 8-bit, then 16-bit; avoid 32-bit.

---

## 7. Textures

- **Vulkan**: use `VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER` (bindless fast path). Separate
  samplers showed **2–5% lower fill rate**.
- Use **ASTC** compression, in sRGB formats for color data.
- Multitexturing in one pass beats extra passes (less overdraw, fewer vertex transforms).
- FP16 textures with linear filtering via `GL_OES_texture_half_float(_linear)`; FP32 via
  `GL_OES_texture_float`.
- Video: Android `SurfaceTexture` or `OES_EGL_image`.

### Texture-pipe bottleneck checklist
- Use VBOs instead of SSBOs for vertex data (GPU-driven renderers often overload the texture
  pipe because SSBO reads go through it).
- Use UBOs instead of textures/SSBOs when data fits the ~7.3 KB budget.
- Fewer fetches; neighbouring texel access within 2×2 quads; avoid 3D textures.
- Stay under per-shader limits on samplers and on *textures + SSBOs combined* (shared hardware).
- Compress and mipmap everything.
- Filtering cost: bilinear/nearest < trilinear < anisotropic. Anisotropic is adaptive — on
  average under 2× isotropic, but up to N× for N× aniso. Explicit gradients (`dFdx`/`dFdy`)
  cost more than a normal sample and aren't reused across lookups.
- **Read-only SSBOs** can be routed through the texture pipe for latency hiding. The driver may
  choose either path. Monitor texture-pipe vs shader-pipe busy % in Snapdragon Profiler.
- **HLSL→SPIR-V (DXC/glslang)** may turn buffers into storage buffers, unexpectedly loading the
  texture pipe. Check the generated SPIR-V.

---

## 8. Shaders

| Rule | Detail |
|---|---|
| **Maximize half precision** | fp16 (`mediump`, strict half types) can double throughput and halve power vs fp32 on the scalar ALU. `RelaxedPrecision` often yields fp16 too. |
| **Fit the instruction cache** | Per-device limits in spec sheets (binning, vertex, fragment, compute; LPAC compute slightly larger). Low *% Wave Context Occupancy* in Snapdragon Profiler suggests I-cache or GPR thrashing. |
| **Minimize GPRs** | Fewer registers → more waves in flight. Saving one instruction can save a GPR. Loop unrolling hoists texture fetches and raises GPR use. |
| **Über-shaders** | Only with **Vulkan specialization constants** (dead branches stripped at compile time). Otherwise prefer specialized shaders. |
| **Split oversized shaders** | Too many instructions/GPRs → split into passes. Best: Vulkan subpasses or tile-shading extensions (stay in GMEM). Alternative: write to texture/SSBO or blend, but only with texture-pipe headroom; profile before and after. |
| **Avoid type casts** | Keep types consistent (`vec4` from `texture()` stays `vec4`; `int + 1` not `int + 1.0`). Mixed-type math can turn 1 instruction into 8. Same for fp32↔fp16 conversions. |
| **Control flow cost** (best → worst) | Specialization constant → compile-time constant → uniform → value computed in the shader (divergence executes both sides). |
| **Pack varyings** | Each varying uses a 4-component register; pack (e.g. two `vec2` UVs → one `vec4`). Use uniforms for values constant across the draw. |
| **Pack scalar constants** | `vec2 scaleBias` instead of two floats enables `mad` instructions. |
| **Use built-ins** | Prefer GLSL built-ins. In Vulkan GLSL use `gl_InstanceIndex` (`gl_VertexID`/`gl_InstanceID` differ per `GL_KHR_vulkan_glsl`). |
| **Avoid `discard`** | Rarely speeds anything up, varies by driver, disables early-Z/LRZ. If unavoidable, draw those objects after all opaques. |
| **Don't write depth in fragment shaders** | Same reason. |
| **Respect resource limits** | Per-shader limits on unique vertex buffers, UBOs, samplers, textures + SSBOs (spec sheets). |
| **Minimize vertex-shader texture fetches** | They run twice (position-only binning shader + full vertex shader) and can push the surface into direct mode. If unavoidable: compressed, cache-coherent fetches. |
| **Compile at init** | Vulkan: all `vkCreateGraphicsPipelines` / `vkCreateComputePipelines` during load. GLES: compile/link at load, then cache with `glGetProgramBinary(OES)` / `glProgramBinary(OES)`. Adreno drivers never silently recompile programs for state changes. |
| **Use the Adreno Offline Compiler** | Inspect instruction count and GPR use per shader. |

---

## 9. Compute

- **Prefer fragment shaders to compute** where possible. Fragment output uses concurrent
  resolve hardware; compute must write to memory before the next kernel starts. Compute access
  also tends to disable UBWC.
- Same I-cache / GPR rules as other shaders.
- Tune workgroup **size** (by stall behaviour) and **count** (by whether groups read each other's
  memory), using device multiples from the spec sheets.
- **GLES `glDispatchComputeIndirect`: use a workgroup size of at least 64 threads** (e.g.
  `local_size_x = 64`). Smaller sizes can force a CPU-waits-on-GPU command-buffer flush.
- Avoid cross-thread synchronization; if needed, prefer **atomics** over barriers.
- Keep compute dispatches grouped, separate from graphics submits.

### LPAC (Low-Priority Async Compute), Adreno 740+
Requires `VK_KHR_global_priority`. Request a compute+transfer-only queue with
`VK_QUEUE_GLOBAL_PRIORITY_LOW_EXT`; it runs alongside the graphics pipe at lower priority, with a
slightly larger instruction cache. Use it to load-balance compute or mesh work.

---

## 10. GPU-driven rendering, mesh shading, raytracing

- **Instancing**: `vkCmdDraw*` `instanceCount` / `glDraw*Instanced`.
- **Indirect draws**: cache draw arguments in buffers at load time (`glDraw*Indirect`,
  `vkCmdDraw*Indirect`). Vertex streaming (vertex buffers) beats manual attribute fetching
  from SSBOs.
- **Mesh shading**: avoid amplification/task shaders unless needed; use the optimal wave count
  from the spec sheets; prefer per-vertex attributes to per-primitive (`perprimitiveEXT`); keep
  payloads under device limits; consider LPAC.
- **Raytracing**: prefer **ray queries** (`VK_KHR_ray_query`) over ray-tracing pipelines; build
  and serialize acceleration structures **on the GPU**; amortize refits/rebuilds over frames.
  [summary only] Minimize `rayQueryProceedEXT()` calls; use one minimally sized ray-query object
  and reuse it; read results via intrinsics; avoid `proceed()` loops for "accept first hit"
  non-opaque traversal; use the optimal subgroup size; use 16-bit precision where possible.

---

## 11. Other topics [summary only]

- **Queries**: use occlusion queries correctly for accuracy and efficiency, and GPU timestamp
  queries correctly for accurate timing (see source for the specific rules).
- **HDR (Qualcomm True HDR)**: use HDR on capable OLED devices; setup involves EGL surface
  format, color space, metadata, and querying display luminance on Android.
- **Variable Rate Shading**: maximize use where quality allows (shades fewer pixels, reduces
  bins). Note VRS (`VK_KHR_fragment_shading_rate`) disables UBWC — weigh the trade-off.
- **XR**: use foveated rendering; stereo rendering guidance in source.
- **Driver workarounds**: query the driver version (Vulkan driver properties, or `adb`) to
  gate workarounds for older drivers.
- **2D hardware acceleration**: use API-level blits and convolution paths that map to Adreno 2D
  hardware.

---

## 12. Tools

- **Snapdragon Profiler**: *Rendering Stages* (binned vs direct, subpass merge), *% Wave
  Context Occupancy*, *% Texture Pipes Busy*, shader/texture pipe balance.
- **Adreno GPU Offline Compiler**: per-shader instruction and register stats.
- Qualcomm sample frameworks (GitHub `quic/adreno-gpu-vulkan-code-sample-framework`,
  `quic/adreno-gpu-opengl-es-code-sample-framework`): SubPass, shaderResolveTonemap,
  hdrSwapchain, avoid_gmem_loads, reduce_gmem_stores, amfe_power_saving.

---

## 13. Review checklist

- [ ] Vulkan chosen (or GLES justified); `KHR_no_error` / LTO bit in release builds
- [ ] Render passes merged; subpass-merge checklist satisfied; verified "binned" in profiler
- [ ] Load/store ops: `CLEAR`/`DONT_CARE` everywhere possible; transient attachments lazily allocated
- [ ] No `discard` / depth writes / alpha-to-coverage / stencil in the opaque path; depth func and direction stable
- [ ] Depth format D16 → D24S8 → D32 by need
- [ ] Color target R10G10B10A2 / R11G11B10 / RGBA16; sRGB
- [ ] No mutable-format, linear, aliased, or sparse images on hot render targets (UBWC kept)
- [ ] Single vertex buffer, positions-first; compressed attributes; 8/16-bit indices
- [ ] VBO updates batched before draws
- [ ] Combined image samplers; ASTC; mipmaps
- [ ] UBO total per shader ≤ ~7.3 KB; read-only buffers flagged
- [ ] fp16 maximized; shaders fit I-cache and GPR budgets (Offline Compiler)
- [ ] Über-shaders only via specialization constants; no type-cast churn; varyings packed
- [ ] No / few vertex-shader texture fetches
- [ ] Graphics and compute work grouped; pipelines batched (A,A,B)
- [ ] GLES indirect dispatch workgroup ≥ 64
- [ ] Pipelines created at load; GLES program binaries cached
- [ ] FIFO, 3 images, pre-rotation
- [ ] Triangles ≥ ~4 px on screen
- [ ] Concurrent binning not blocked by mid-frame depth clears or needless barriers
