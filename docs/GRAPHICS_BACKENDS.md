# Graphics Backends: Agent Guide (OpenGL · D3D11 · D3D12 · Vulkan)

> **Purpose.** Rules for AI agents (and humans) writing or changing renderer code.
> The policy is **"target the latest, floor at the minimum"**: every backend is written
> against the newest API version and its modern idioms, and it still runs on a declared
> minimum version through runtime capability detection and tiered fallbacks. Old APIs are never
> the *design* baseline. They are only the *compatibility* floor.
>
> **Snapshot date:** October 2026. Version numbers below go stale. Before adding a feature that
> depends on a specific version, check the official registry or SDK page (see §9) and update this
> file.

---

## 0. TL;DR for agents

1. **Never hard-code an API version check scattered through the code.** Query capabilities once at
   device creation, store them in a `BackendCaps` struct, and select a **tier**. All code reads the
   struct.
2. **Write the modern path first.** Then add the fallback for the floor. Do not write
   lowest-common-denominator code "because it works everywhere".
3. **Every fallback must be reachable in testing.** Each backend has a `--force-floor` (or env var)
   that caps the detected tier to the floor, and CI runs it.
4. **Prefer the core-promoted form of a feature, and use the extension/alias when the core version is
   missing.** (e.g. Vulkan `vkCmdBeginRendering` on 1.3+, `vkCmdBeginRenderingKHR` on 1.2 with
   `VK_KHR_dynamic_rendering`.)
5. **Never ship preview SDKs or provisional extensions in default paths.** Gate them behind an
   explicit opt-in flag.
6. **When unsure whether a feature is core in a version, look it up. Do not guess.** Record the source
   in the PR/commit message.

---

## 1. Version matrix

| Backend | Minimum (floor) | Target (latest) | Notes |
|---|---|---|---|
| **OpenGL** | 3.3 Core Profile | 4.6 Core Profile | 4.6 (2017) is the final GL version; GL is frozen. macOS caps at 4.1 (deprecated). |
| **Direct3D 11** | Feature Level 11_0, D3D11.0 runtime, DXGI 1.2 | D3D11.4 runtime (`ID3D11Device5`), DXGI 1.6 | D3D11 is feature-frozen. "Latest" means latest interfaces and swap-chain model. |
| **Direct3D 12** | Feature Level 11_0, Shader Model 6.0, inbox runtime | Agility SDK 1.619.x (retail), Shader Model 6.9, FL 12_2 (DX12 Ultimate) | Agility SDK ships the runtime with the app. Previews (1.7xx) are opt-in only. |
| **Vulkan** | 1.1 (Android) / 1.2 (desktop) | 1.4 + Roadmap 2026 profile | Spec patch releases are ongoing (1.4.34x as of early 2026). `VK_EXT_descriptor_heap` is new (Jan 2026). Treat it as top-tier opt-in. |

> Project owners may raise a floor. Agents must **not** raise or lower a floor on their own. If a
> change needs a higher floor, stop and ask, or put the feature behind a tier gate.

---

## 2. Cross-backend architecture rules

### 2.1 Capability struct and tiers

```cpp
enum class Tier : uint8_t { Floor = 0, Mid = 1, Modern = 2, Cutting = 3 };

struct BackendCaps {
    Tier tier;                 // derived, never set by hand except by --force-floor
    // Feature bits. Each one is set from a real query, never from a version guess.
    bool bindless;             // descriptor indexing / SM6.6 heaps / GL bindless (optional)
    bool computeShaders;
    bool indirectDrawCount;    // GPU-driven draw count
    bool meshShaders;
    bool rayTracing;
    bool timelineSync;         // timeline semaphores / D3D12 fences / GL sync objects
    bool persistentMapping;
    bool dynamicRendering;     // Vulkan; always "true" in spirit on GL/D3D
    bool enhancedBarriers;     // D3D12 / Vulkan sync2
    uint32_t maxBoundTextures;
    uint32_t shaderModel;      // D3D: e.g. 0x69 for SM 6.9; Vulkan/GL: SPIR-V version
    // ...
};
```

Rules:
- **Tiers are derived from feature bits, not from version numbers alone.** A Vulkan 1.3 device
  without `descriptorIndexing` features is not "Modern" for bindless.
- **One code path per tier per subsystem.** Prefer `if (caps.bindless) BindlessPath(); else
  SlotPath();` at a subsystem boundary to `if` checks inside inner loops.
- **Floor path must stay correct, not fast.** Optimize the target path. Keep the floor path simple and
  readable.
- **Log the selected tier and every feature bit at startup.** Bug reports need it.

### 2.2 Shader toolchain

- Single source language (HLSL or Slang preferred) compiled offline to:
  - **DXIL** (DXC) for D3D12. Compile one variant per required shader model (e.g. SM 6.0 floor,
    SM 6.6 bindless, SM 6.9 target).
  - **DXBC** (FXC, SM 5.0) for D3D11. D3D11 cannot consume DXIL. SM 5.1 is D3D12-only.
  - **SPIR-V** for Vulkan. Match the SPIR-V version to the target env: 1.3 for Vulkan 1.1, 1.5 for 1.2,
    1.6 for 1.3+. Pass `--target-env vulkan1.x` per variant.
  - **GLSL 330 core** for the GL floor; **SPIR-V via `GL_ARB_gl_spirv`** (core in 4.6) or GLSL 460
    for the GL target.
- Never rely on a driver compiling a newer SPIR-V or shader model than it reports. Pick the variant at
  load time from `BackendCaps`.
- Run the SPIR-V validator (`spirv-val`) and DXC validation in CI.

### 2.3 Synchronization model

- Design the renderer around **explicit frames-in-flight** (typically 2–3) and **timeline-style
  fences**, even on D3D11/GL. Implement the abstraction with the native primitive per backend:
  - Vulkan: timeline semaphore (1.2 core / `VK_KHR_timeline_semaphore`). Fallback is binary semaphores
    + fences.
  - D3D12: `ID3D12Fence` (already timeline-style).
  - D3D11: `ID3D11Query` (`D3D11_QUERY_EVENT`), or `ID3D11Fence` on 11.3+ when supported.
  - GL: `glFenceSync` / `glClientWaitSync`.

### 2.4 Memory and uploads

- Ring-buffer per-frame dynamic data on every backend.
- Use persistent mapping where available (GL 4.4 `glBufferStorage`, Vulkan host-visible memory, D3D12
  upload/GPU upload heaps). Fall back to map/discard (D3D11, GL 3.3).
- Vulkan: use **VMA** (Vulkan Memory Allocator). D3D12: use **D3D12MA**. Don't write a custom
  allocator unless told to.

### 2.5 Debugging

- Debug builds always enable: GL `KHR_debug` callback (when present), D3D11 debug layer, D3D12 debug
  layer (+ GPU-based validation in a separate CI job), Vulkan validation layers (including sync
  validation).
- Name every object (`glObjectLabel`, `SetName`/`SetPrivateData`, `vkSetDebugUtilsObjectNameEXT`).
- Use RenderDoc/PIX markers in all backends.

---

## 3. OpenGL (floor 3.3 Core → target 4.6 Core)

### 3.1 Context creation

- Request a **Core Profile** context, highest first: 4.6 → 4.5 → … → 3.3. Never use a compatibility
  profile for new code.
- Enable `GL_CONTEXT_FLAG_DEBUG_BIT` in debug builds. Consider `KHR_no_error` (core 4.6) in release
  builds **only** after validation is clean.
- Load functions with a loader that reports extensions (glad2, GLEW, or similar). Never call a 4.x entry
  point without checking it was loaded.
- macOS: maximum is 4.1 and GL is deprecated. On macOS, prefer the Vulkan (MoltenVK/KosmicKrisp) or
  Metal backend if the engine has one.

### 3.2 Feature → version/extension map

| Feature | Core in | Extension fallback | Floor behavior |
|---|---|---|---|
| Debug output | 4.3 | `KHR_debug` | No callback; use `glGetError` in debug builds |
| Compute shaders, SSBOs | 4.3 | `ARB_compute_shader`, `ARB_shader_storage_buffer_object` | Disable GPU-driven paths; CPU culling |
| Multi-draw indirect | 4.3 | `ARB_multi_draw_indirect` | Loop of `glDrawElementsInstancedBaseVertex` |
| Persistent mapped buffers | 4.4 | `ARB_buffer_storage` | `glMapBufferRange` + `GL_MAP_INVALIDATE_BUFFER_BIT`/`UNSYNCHRONIZED` ring |
| Direct State Access | 4.5 | `ARB_direct_state_access` | Bind-to-edit wrapped in a helper that restores state |
| Clip control (reverse-Z) | 4.5 | `ARB_clip_control` | Standard Z with tighter near plane |
| Draw count from buffer | 4.6 | `ARB_indirect_parameters` | CPU-known draw count |
| SPIR-V shaders | 4.6 | `ARB_gl_spirv` | GLSL source |
| Anisotropic filtering | 4.6 | `EXT/ARB_texture_filter_anisotropic` | Trilinear |
| `gl_DrawID`/`gl_BaseInstance` | 4.6 | `ARB_shader_draw_parameters` | Per-draw uniform/vertex attrib |

### 3.3 Best practices on 4.6

- **Use DSA everywhere** (`glCreate*`, `glNamedBufferStorage`, `glTextureStorage2D`,
  `glVertexArrayVertexBuffer`). No bind-to-edit.
- **Immutable storage only**: `glBufferStorage` / `glTextureStorage*`. Never `glBufferData` /
  `glTexImage*` for resources that persist.
- **Separate vertex format from buffers** (`glVertexArrayAttribFormat` + `glVertexArrayAttribBinding`).
- **GPU-driven rendering**: `glMultiDrawElementsIndirectCount` + SSBOs + `gl_DrawID`.
- **Reverse-Z**: `glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE)` + float depth + `GL_GREATER`.
- **Sampler objects** instead of per-texture sampler state.
- **UBO/SSBO with `std140`/`std430`** and explicit `layout(binding = N)`. Don't call
  `glGetUniformLocation` in hot code.
- Avoid: `glGet*` in the frame loop, `glFinish`, `glReadPixels` into client memory without a PBO,
  redundant state changes (cache state in the backend).

### 3.4 Floor (3.3) notes

- No explicit binding layout in GLSL 330 for UBO/samplers without `ARB_shading_language_420pack`. Set
  bindings once after linking with `glUniformBlockBinding` / `glUniform1i`.
- No compute: every compute-dependent feature needs a raster or CPU fallback, or must be disabled.

---

## 4. Direct3D 11 (floor FL 11_0 / D3D11.0 → target D3D11.4 / DXGI 1.6)

### 4.1 Device and interfaces

- Call `D3D11CreateDevice` with a feature-level array, highest first:
  `{ 11_1, 11_0 }` (add `10_x` only if the project floor says so).
- Use `D3D11_CREATE_DEVICE_BGRA_SUPPORT` if D2D/DirectWrite interop is needed, and
  `D3D11_CREATE_DEVICE_DEBUG` in debug builds.
- `QueryInterface` **down the chain** and keep the highest interface obtained:
  `ID3D11Device5` → `4` → `3` → `2` → `1` → `ID3D11Device`. Same for `ID3D11DeviceContext4…`.
- Get optional features via `CheckFeatureSupport`:
  `D3D11_FEATURE_D3D11_OPTIONS` (constant-buffer offsetting, partial updates),
  `D3D11_FEATURE_D3D11_OPTIONS1`…`OPTIONS5`, `D3D11_FEATURE_THREADING`, etc. **Do not infer them from
  the feature level alone.**

### 4.2 Swap chain (DXGI)

- Target: **flip model**. `DXGI_SWAP_EFFECT_FLIP_DISCARD` (Windows 10+). Fall back to
  `FLIP_SEQUENTIAL` (Windows 8+), and to `DISCARD` only on the explicit legacy floor.
- Flip model rules: buffer count ≥ 2, no MSAA back buffer (resolve into it), formats limited to
  `R8G8B8A8_UNORM`, `B8G8R8A8_UNORM`, `R10G10B10A2_UNORM`, `R16G16B16A16_FLOAT`. Use an `_SRGB` **RTV**
  on a non-sRGB swap-chain buffer.
- Variable refresh / tearing: query `IDXGIFactory5::CheckFeatureSupport(
  DXGI_FEATURE_PRESENT_ALLOW_TEARING)`, set `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`, and present with
  `DXGI_PRESENT_ALLOW_TEARING` when vsync is off.
- Use a frame-latency waitable object (`DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT`) to cut
  input latency.
- Adapter selection: `IDXGIFactory6::EnumAdapterByGpuPreference` with a fallback to `EnumAdapters1`.
- HDR: `IDXGISwapChain3/4::SetColorSpace1` + `SetHDRMetaData` when `IDXGIOutput6` reports HDR.

### 4.3 Best practices

- **Constant buffers:** group by update frequency (per-frame / per-pass / per-draw). On 11.1+ with
  `ConstantBufferOffsetting`, use one large dynamic CB and `*SetConstantBuffers1` with offsets. On the
  floor, use small per-draw CBs with `MAP_WRITE_DISCARD`.
- **Dynamic buffers:** `MAP_WRITE_NO_OVERWRITE` while appending, `MAP_WRITE_DISCARD` when wrapping.
  Never `MAP_WRITE` on a resource the GPU might be reading.
- **Usage flags:** `IMMUTABLE` for static data, `DEFAULT` + `UpdateSubresource` (or staging copy) for
  rarely updated data, `DYNAMIC` for per-frame data.
- **Create state objects once** (blend/raster/depth/sampler) and cache them. They are deduplicated
  but creation is not free.
- **Deferred contexts:** avoid them by default. Driver command-list support is
  inconsistent (`D3D11_FEATURE_THREADING`), and the gains are rarely real. Multithread resource
  creation instead, which is free-threaded.
- **Shaders:** SM 5.0 (FXC). Precompile. Never compile at runtime in shipping builds.
- **Unbind before rebind as output:** unbind SRVs before binding the same resource as RTV/UAV to avoid
  silent nulling by the runtime (the debug layer warns about this).

---

## 5. Direct3D 12 (floor FL 11_0 + SM 6.0 → target Agility SDK 1.619 + SM 6.9)

### 5.1 Agility SDK

- Ship the **retail** Agility SDK runtime with the app and export:

  ```cpp
  extern "C" { __declspec(dllexport) extern const UINT D3D12SDKVersion = 619; }
  extern "C" { __declspec(dllexport) extern const char* D3D12SDKPath = ".\\D3D12\\"; }
  ```

- Preview SDKs (1.7xx) need Developer Mode and are **never** shipped by default. Put them behind a
  build flag.
- On an OS too old for the Agility SDK, the inbox runtime loads. **Feature checks are still
  required.** Agility gives you newer *runtime* APIs, but GPU/driver support still varies.
- Use `CD3DX12FeatureSupport` (from `d3dx12`) to query everything in one place.

### 5.2 Device creation and queries

- `D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, ...)`, then query
  `D3D12_FEATURE_FEATURE_LEVELS` for the highest supported level.
- `QueryInterface` down from the newest `ID3D12DeviceN` your headers define to `ID3D12Device`. Keep the
  highest one. Same for `ID3D12GraphicsCommandListN`.
- **Shader model:** call `CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL)` with `HighestShaderModel`
  set to the newest you have DXIL for (e.g. 6.9). The runtime lowers it to what is supported. Pick the
  DXIL variant from the result.

### 5.3 Feature → query → fallback

| Feature | Query | Fallback |
|---|---|---|
| Root signature 1.1 | `D3D12_FEATURE_ROOT_SIGNATURE` | Version 1.0 |
| Bindless via `ResourceDescriptorHeap[]` (SM 6.6 dynamic resources) | SM ≥ 6.6 **and** `ResourceBindingTier` = 3 | Descriptor tables with unbounded ranges (tier 2+) or bounded tables (tier 1) |
| Enhanced Barriers | `OPTIONS12.EnhancedBarriersSupported` | Legacy `ResourceBarrier` state tracking |
| Mesh/amplification shaders | `OPTIONS7.MeshShaderTier` | Vertex shader + compute culling + indirect draw |
| Raytracing (DXR 1.0/1.1/1.2) | `OPTIONS5.RaytracingTier` (check your SDK header for the 1.2 tier; SER/OMM need SM 6.9) | Lower DXR tier → screen-space / raster techniques |
| Variable rate shading | `OPTIONS6.VariableShadingRateTier` | Full-rate shading |
| Sampler feedback | `OPTIONS7.SamplerFeedbackTier` | CPU-driven streaming heuristics |
| Work graphs | `OPTIONS21.WorkGraphsTier` | `ExecuteIndirect` pipelines |
| GPU upload heaps (ReBAR) | `OPTIONS16.GPUUploadHeapSupported` | Upload heap + copy queue |
| Wave intrinsics / 16-bit ops | `OPTIONS1.WaveOps`, `OPTIONS4.Native16BitShaderOpsSupported` | Non-wave / 32-bit shader variants |

### 5.4 Best practices on the target

- **Barriers:** use Enhanced Barriers (`Barrier()` with layouts, sync and access scopes) when supported.
  Batch barriers. Never issue one per resource inside a loop. Keep legacy barrier code in its own
  module.
- **Bindless by default** on SM 6.6 + Tier 3: one shader-visible CBV/SRV/UAV heap and one sampler
  heap, set once per command list, with indices passed in root constants.
- **Root signatures:** keep them small. Root constants for per-draw indices, root CBV for per-pass data,
  one table (or none with bindless).
- **PSOs:** compile at load time on worker threads. Use a PSO cache (`ID3D12PipelineLibrary`) and
  Advanced Shader Delivery when the platform supports it. Never create PSOs on the render thread
  mid-frame.
- **Command lists:** one allocator per thread per frame-in-flight. Reset allocators only after their
  fence completes. Record in parallel and submit in few `ExecuteCommandLists` calls.
- **Queues:** use a dedicated copy queue for streaming and async compute where profiling proves a
  gain. Synchronize with fences, not CPU waits.
- **Memory:** use D3D12MA. Prefer placed resources in large heaps. Track the budget with
  `IDXGIAdapter3::QueryVideoMemoryInfo` and react to budget changes.
- **GPU-driven:** use `ExecuteIndirect` with count buffers.
- **Debugging:** debug layer + GPU-based validation (separate CI job), DRED for device-removed
  diagnostics, PIX markers.

### 5.5 Floor notes (FL 11_0, SM 6.0, possibly inbox runtime)

- Resource binding tier may be 1: bounded descriptor tables only. Keep a non-bindless material path.
- No Enhanced Barriers: legacy state tracking per subresource.
- No mesh shaders, DXR or VRS: the paths in §5.3 must exist and be tested.

---

## 6. Vulkan (floor 1.1 Android / 1.2 desktop → target 1.4 + Roadmap 2026)

### 6.1 Instance and device versions

- Get the loader version with `vkEnumerateInstanceVersion`. If the function is missing, the loader is
  1.0.
- Set `VkApplicationInfo::apiVersion` to the **highest version the app is written against**
  (`VK_API_VERSION_1_4`), but if the loader is 1.0, pass `VK_API_VERSION_1_0` (a 1.0 loader may reject
  anything higher with `VK_ERROR_INCOMPATIBLE_DRIVER`).
- The usable version is `min(instance apiVersion, VkPhysicalDeviceProperties::apiVersion)`.
  **Core features of version N exist only if the device reports ≥ N.** Otherwise enable the matching
  KHR/EXT extension.
- Load entry points with **volk** (or similar). Use the core name when the device version has it, and
  the KHR alias otherwise.
- Portability (MoltenVK/KosmicKrisp on Apple): enumerate with
  `VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR` and enable `VK_KHR_portability_subset` when the
  device exposes it.
- Use **Vulkan Profiles** (`VP_KHR_roadmap_2024`, the Roadmap 2026 profile, Android Baseline) to check
  a whole tier in one call and to configure tests.

### 6.2 Feature enablement

- Query with `vkGetPhysicalDeviceFeatures2` and a `pNext` chain of `VkPhysicalDeviceVulkan11Features`,
  `…12Features`, `…13Features`, `…14Features` (include each struct only if the device version supports
  it). Otherwise use the per-extension feature structs.
- **Enable only what you use, and only what is reported as supported.** Store the enabled set in
  `BackendCaps`.

### 6.3 Feature → core version → fallback

| Feature | Core in | Extension | Fallback |
|---|---|---|---|
| Timeline semaphores | 1.2 | `VK_KHR_timeline_semaphore` | Binary semaphores + fences |
| Buffer device address | 1.2 | `VK_KHR_buffer_device_address` | Descriptor-bound buffers |
| Descriptor indexing (bindless) | 1.2 (features optional) | `VK_EXT_descriptor_indexing` | Per-material descriptor sets |
| Draw indirect count | 1.2 | `VK_KHR_draw_indirect_count` | CPU-known draw count |
| Dynamic rendering | 1.3 | `VK_KHR_dynamic_rendering` | `VkRenderPass` + `VkFramebuffer` |
| Synchronization2 | 1.3 | `VK_KHR_synchronization2` | Legacy `vkCmdPipelineBarrier` |
| Extended dynamic state 1/2 | 1.3 | `VK_EXT_extended_dynamic_state(2)` | More PSO permutations |
| maintenance4 | 1.3 | `VK_KHR_maintenance4` | — |
| Push descriptors | 1.4 | `VK_KHR_push_descriptor` | Per-draw descriptor set allocation |
| maintenance5 / 6 | 1.4 | `VK_KHR_maintenance5/6` | — |
| Dynamic rendering local read | 1.4 | `VK_KHR_dynamic_rendering_local_read` | Subpasses or separate passes |
| Host image copy | 1.4 (optional feature; required by Roadmap 2026) | `VK_EXT_host_image_copy` | Staging buffer + `vkCmdCopyBufferToImage` |
| Variable rate shading | Roadmap 2026 | `VK_KHR_fragment_shading_rate` | Full-rate shading |
| Mesh shaders | — | `VK_EXT_mesh_shader` | Vertex + compute culling |
| Ray tracing | — | `VK_KHR_acceleration_structure`, `_ray_tracing_pipeline`, `_ray_query` | Raster techniques |
| Shader objects | — | `VK_EXT_shader_object` | Pipelines (+ pipeline library) |
| Descriptor buffer | — | `VK_EXT_descriptor_buffer` | Descriptor sets |
| Descriptor heap (new, 2026) | — | `VK_EXT_descriptor_heap` | Descriptor buffer → descriptor indexing → sets. **Opt-in only** until driver support is broad. |

### 6.4 Best practices on the target

- **Dynamic rendering** everywhere. No `VkRenderPass`/`VkFramebuffer` objects in the modern path.
  Use local read for tile-based deferred tricks on mobile.
- **Synchronization2** (`vkCmdPipelineBarrier2`, `vkQueueSubmit2`) with precise stage/access masks. No
  `ALL_COMMANDS`/`MEMORY_READ|WRITE` barriers except while debugging.
- **Timeline semaphores** as the single frame/queue sync primitive.
- **Bindless:** one large descriptor set with `UPDATE_AFTER_BIND` + `PARTIALLY_BOUND` + variable count,
  indices in push constants, data via buffer device address.
- **Pipelines:** use a `VkPipelineCache` that persists to disk, compile on worker threads, use dynamic
  state (EDS1/2/3) to cut permutations, and use graphics pipeline libraries where available.
- **Memory:** VMA. Sub-allocate. Respect `maxMemoryAllocationCount`. Use `VK_EXT_memory_budget`.
- **Swapchain:** `MAILBOX` when available for low-latency uncapped, `FIFO` (always supported) as
  default vsync. Handle `VK_SUBOPTIMAL_KHR`/`VK_ERROR_OUT_OF_DATE_KHR` by recreating. Use
  `VK_EXT_swapchain_maintenance1` (or its KHR form) when present for present fences and mode switching.
- **Mobile:** respect tiling. Use `LOAD_OP_CLEAR`/`DONT_CARE` and `STORE_OP_DONT_CARE` for transient
  attachments, with `LAZILY_ALLOCATED` memory.
- **Validation:** run with validation layers, synchronization validation, and GPU-assisted validation in
  CI. Zero validation errors is a merge requirement.

### 6.5 Floor notes (1.1 / 1.2)

- 1.1: no timeline semaphores, BDA or descriptor indexing unless the extensions are present. Many
  Android 1.1 devices lack them. Keep the descriptor-set material path.
- No dynamic rendering on the floor: a render-pass compatibility layer is required. Keep it inside the
  backend so higher layers only see "begin pass with these attachments".
- SPIR-V 1.3 maximum on 1.1 devices.

---

## 7. Agent checklist when adding or changing a rendering feature

1. **Identify the feature's availability per backend** (core version, extension, feature bit, tier).
   Cite the source.
2. **Add a `BackendCaps` field** populated from a real query in each backend's device init.
3. **Implement the target path** with modern idioms (§3.3, §4.3, §5.4, §6.4).
4. **Implement or reuse the fallback** for every backend whose floor lacks the feature, or explicitly
   disable the feature on that tier and document it in the table above.
5. **Add shader variants** if the feature needs a newer SM/SPIR-V/GLSL version.
6. **Test with `--force-floor`** on each backend, plus validation/debug layers.
7. **Update this file** if you added a feature row, changed a floor/target, or found a version fact was
   wrong.

### Do not

- Do not use `#ifdef` on API version to choose runtime behavior. Headers being new does not mean the
  driver is.
- Do not assume a feature from the feature level / GL version / Vulkan version when a dedicated query
  exists.
- Do not silently drop a feature on the floor. Log it once at startup.
- Do not copy code between backends by translating API calls one-to-one. Each backend uses its own
  idioms behind the shared abstraction.
- Do not enable every supported Vulkan feature "just in case". It can disable driver optimizations.
- Do not ship with debug/validation layers enabled, or with preview Agility SDKs.

---

## 8. Testing matrix (minimum)

| Backend | Floor run | Target run | Extra |
|---|---|---|---|
| OpenGL | 3.3 core context (or `--force-floor`) | 4.6 core | Mesa llvmpipe in CI |
| D3D11 | FL 11_0 via `--force-floor` | FL 11_1, DXGI 1.6 | WARP adapter in CI |
| D3D12 | FL 11_0 + SM 6.0, legacy barriers | Agility 1.619, SM 6.9 | WARP; GPU-based validation job |
| Vulkan | 1.1/1.2 via profile layer or `--force-floor` | 1.4 + Roadmap 2026 profile | lavapipe/SwiftShader in CI; Profiles layer to simulate devices |

---

## 9. Authoritative sources (check before trusting version numbers here)

- OpenGL 4.6 spec & extension registry: https://registry.khronos.org/OpenGL/
- Vulkan spec, feature/extension tables, roadmap profiles: https://docs.vulkan.org/
- Vulkan SDK release notes (LunarG): https://vulkan.lunarg.com/doc/view/latest/windows/release_notes.html
- Vulkan Profiles: https://github.com/KhronosGroup/Vulkan-Profiles
- DirectX 12 Agility SDK downloads & release notes: https://devblogs.microsoft.com/directx/directx12agility/
- DirectX-Specs (feature specs, shader models): https://microsoft.github.io/DirectX-Specs/
- Direct3D 11 docs: https://learn.microsoft.com/windows/win32/direct3d11/atoc-dx-graphics-direct3d-11
- DXGI flip model guidance: https://learn.microsoft.com/windows/win32/direct3ddxgi/for-best-performance--use-dxgi-flip-model
