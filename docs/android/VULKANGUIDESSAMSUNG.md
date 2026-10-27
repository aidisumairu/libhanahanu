# VULKANGUIDESSAMSUNG.md — Samsung Galaxy Vulkan Usage Rules for Agents

Rules for agents writing or reviewing Vulkan code meant to run well **across Galaxy devices**
(Arm Mali, Qualcomm Adreno, and Samsung Xclipse — all tile-based). Distilled and rewritten
from Samsung's *Vulkan Usage Recommendations* (Galaxy GameDev):
https://developer.samsung.com/galaxy-gamedev/resources/articles/usage.html

The source assumes familiarity with Vulkan and tile-based rendering. Vendor-specific detail:
`ADRENOGPUGUIDE.md`, `MALIGPUGUIDE.md`. GLES counterpart: `OPENGLESGUIDESSAMSUNG.md`.

---

## 0. TL;DR

1. Query version, limits, features and extensions at run time; implement fall-backs.
2. Run the **full, latest Khronos validation layers** during development on **multiple
   devices**; fix every message before release.
3. **Create all pipelines early**; one shared `VkPipelineCache`, saved to disk between runs.
   Skip pipeline derivatives.
4. **Build descriptor sets early**; per-swapchain-image descriptor pools; **dynamic offsets**
   for frequently changing buffer offsets.
5. Vertex data in **two buffers**: positions, then everything else interleaved.
6. Uniforms: `HOST_VISIBLE` memory, persistently mapped on unified-memory devices; split by
   update frequency; align to `minUniformBufferOffsetAlignment`.
7. Constants: **specialization constants** for static branches/values; **dynamic UBO offsets**
   for per-bind data; **push constants** only if ≤ 128 bytes are guaranteed (else UBO fallback).
8. Attachments: `LOAD_OP_DONT_CARE` by default, `CLEAR` to clear, `LOAD` only if required;
   `STORE_OP_DONT_CARE` unless needed; never-stored images are **transient + lazily allocated**.
9. Swapchain: **`FIFO`, `minImageCount = 3`**; semaphores between graphics and present;
   fences between GPU and host; **poll fences**, don't block in the frame loop.
10. Barriers: source stage as early as possible, destination as late as possible, scopes narrow,
    batched; `WaitIdle` only at teardown; `robustBufferAccess` only in development.

---

## 1. Know your target

- Query max Vulkan version, `VkPhysicalDeviceLimits`, features, and extensions. Provide
  fall-backs for anything optional.
- Account for GPU architecture differences; test on many devices, chipsets and vendors early.
- Undefined behaviour is easy to hit. Use the validation layers and graphics debugging tools.
- Read Samsung's *Game Asset Optimization Recommendations*:
  https://developer.samsung.com/galaxy-gamedev/resources/articles/asset.html

---

## 2. Shader precision

- Decorate reduced-precision values with SPIR-V `RelaxedPrecision` (GLSL `mediump`): faster
  ALU, lower power.
- Compilers may **promote** relaxed values to fp32. A shader fine on device A (promotes) can
  show artifacts on device B (honours it). Reduced precision on some devices can also **hide**
  real bugs. Test across vendors early.

---

## 3. Pipelines

- **Create pipelines as early as possible** (load time). Creating at draw time causes stutter.
- If the engine can't pre-create, create once on demand and **cache in a map keyed by a hash of
  the pipeline state**.
- Use **one `VkPipelineCache`** for all pipeline creation so the driver can reuse work across
  all of them; **serialize it to a file** (`vkGetPipelineCacheData`) and reload on the next run.
- **Avoid pipeline derivatives** — most mobile GPUs gain from pipeline caches, not derivatives.

---

## 4. Descriptor sets

- Build descriptor sets as early as possible — ideally at asset-build time, else at app or
  level load.
- The app must ensure the host never updates a set the GPU may still read. Simplest pattern:
  **one descriptor pool per swapchain image index**, and share sets between draws with identical
  bindings.
- **Don't bind resources draws don't use.**
- For buffer offsets that change at high frequency (per draw), use
  `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC` / `STORAGE_BUFFER_DYNAMIC` and pass `pDynamicOffsets`
  to `vkCmdBindDescriptorSets` instead of rewriting the set.
- Avoid high-frequency descriptor updates. If unavoidable, synchronize them carefully.
- Design around the **spec-minimum `maxUniformBufferRange`** — sharing one big buffer across
  descriptors hits it easily.

---

## 5. Buffers

- **Vertex attributes: two buffers** — one for **positions only**, one with all other
  attributes **interleaved** (unless those update at different rates). Mobile GPUs can then
  run the position-only/binning stage efficiently.
- Allocate uniform buffers early; **don't allocate per frame** (reuse). Use fences to ensure
  in-flight frames are done with a range before overwriting it.
- **Don't mix update frequencies in one UBO**: static data and per-frame data (e.g. matrices) go
  in separate buffers. Data shared by many draws goes in one shared buffer.
- Uniform memory: `VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT` so the host writes directly via
  `vkMapMemory` (one copy fewer than a staging buffer).
  - On **unified-memory** devices (phones), prefer **persistent mapping** with
    `HOST_COHERENT` over repeated map/unmap or explicit flushes.
  - Persistent mapping makes capture tools worse at tracking writes. Keep a non-persistent path
    for debugging and for discrete-memory platforms.
- Align offsets to `VkPhysicalDeviceLimits::min*Alignment` (e.g. `minUniformBufferOffsetAlignment`).
- Relevant limits: `maxUniformBufferRange`, `maxDescriptorSetUniformBuffers`,
  `maxDescriptorSetUniformBuffersDynamic`, `maxPerStageDescriptorUniformBuffers`.
- **Prefer uniform buffers over storage buffers** for shader inputs.
- **Uniform types must match exactly.** Unlike GLES, Vulkan does no implicit conversion — the
  buffer bytes must match the shader's declared types and layout (std140/std430).

---

## 6. Setting shader constants

| Situation | Mechanism |
|---|---|
| Branch known when generating SPIR-V | Separate SPIR-V per path (e.g. `#define` variants) |
| Branch / value known at pipeline creation | **Specialization constants** |
| Data shared by several draws after one `vkCmdBindDescriptorSets` | **Dynamic uniform buffer + dynamic offset** |
| Data that changes **per draw** | **Push constants** — only if the engine guarantees ≤ **128 bytes** (spec minimum `maxPushConstantsSize`); otherwise fall back to dynamic UBO offsets |

Where available, prefer dynamic UBO offsets over push constants. Query `maxPushConstantsSize`.

> Vendor note: Qualcomm's Adreno guide likewise prefers uniform buffers over push constants.

---

## 7. Draw submission

- **View-frustum culling** on the CPU — the cheapest draw is one never submitted.
- **Instancing**: one draw with `instanceCount` and a per-instance vertex binding
  (`VkVertexInputBindingDescription::inputRate = VK_VERTEX_INPUT_RATE_INSTANCE`). Never loop
  draws for identical objects.
- **Overdraw**: early depth/stencil tests on; opaque draws sorted **front-to-back**, then
  transparent. An approximate sort is fine — balance CPU cost vs savings.
- **Avoid redundant API calls** (e.g. re-setting state without drawing).

---

## 8. Command buffers

- **Prefer primary command buffers.** Some drivers need a render pass's commands contiguous and
  **memcpy secondary buffers** into the primary before execution.
- To multithread, first **record multiple primary command buffers in parallel**; consider
  secondaries only after that.
- **Avoid secondaries on GPU-limited devices.**
- If using secondaries, partition carefully (chunking hurts global sort order and state
  batching), and decide at run time whether the secondary path is actually faster.

> Vendor note: on Adreno GPUs before Adreno 650, secondary command buffers also disable LRZ.

---

## 9. Clearing attachments

| When | Use |
|---|---|
| Start of a render pass | `VK_ATTACHMENT_LOAD_OP_CLEAR` (most efficient) |
| Inside a subpass | `vkCmdClearAttachments` |
| Outside any render pass | `vkCmdClearColorImage` / `vkCmdClearDepthStencilImage` — **least efficient on tilers**; avoid |

---

## 10. Render pass load/store ops (bandwidth)

**Load op** (how tile memory is initialized):
- `VK_ATTACHMENT_LOAD_OP_DONT_CARE` — cheapest. Use when every pixel will be overwritten
  (sky box, full-screen pass).
- `VK_ATTACHMENT_LOAD_OP_CLEAR` — very cheap on tilers; use to clear.
- `VK_ATTACHMENT_LOAD_OP_LOAD` — most expensive (reads the image from system memory). Only when
  previous contents are truly needed.

**Store op**:
- `VK_ATTACHMENT_STORE_OP_DONT_CARE` — cheapest. Use for anything not needed after the pass
  (usually depth/stencil).
- `VK_ATTACHMENT_STORE_OP_STORE` — writes tile memory back to system memory; only when needed.

**Transient attachments**: if an image is never loaded or stored, create it with
`VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT` and bind memory with
`VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT`, so it may never need real backing memory.

Advanced multi-subpass use (deferred lighting): Samsung's *Introduction to Vulkan Render
Passes*: https://developer.samsung.com/galaxy-gamedev/resources/articles/renderpasses.html

---

## 11. Upscaling

- Only render below native resolution if **fragment-bound** (the upscale costs bandwidth).
- Pattern: pass A renders the scene at reduced resolution; pass B (native) upscales, then draws
  the UI.
- Samsung prefers a **full-screen quad that samples the image** in pass B over
  `vkCmdBlitImage`. A blit is an explicit image-to-image copy (possibly an extra GPU pass); the
  quad needs only a layout transition.

> Vendor disagreement: Qualcomm says blits are faster on Adreno. Profile on targets.

---

## 12. Synchronization

### Terminology
- **Synchronization scope** — set of operations, usually defined by stage masks.
- **Execution dependency** — first scope finishes before second starts.
- **Availability / visibility operations** — writes made available, then visible to later
  accesses.
- **Layout transition** — image `oldLayout → newLayout` between availability and visibility.
- **Memory dependency** — availability + visibility (+ optional transition).

### Semaphores — GPU queue ↔ GPU queue
Always use semaphores between the **graphics and present** queues:
`vkAcquireNextImageKHR` signals `acquireSem` → submit waits on it at
`VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT` and signals `renderSem` → `vkQueuePresentKHR`
waits on `renderSem`.

### Fences — GPU → host
- Always use fences to know when the GPU has finished with frame resources.
- Keep per-frame dynamic resources in a **ring sized to the number of swapchain images**
  (1:1 mapping) and reuse an entry only after its fence signals.
- **Don't block on `vkWaitForFences` in the frame loop** (Samsung measured 1–3 fps losses).
  Poll `vkGetFenceStatus` while doing small CPU jobs (< 1 ms each); only wait if jobs run out.
  Create fences with `VK_FENCE_CREATE_SIGNALED_BIT` so the first frames don't block.

```cpp
vkAcquireNextImageKHR(dev, swapchain, UINT64_MAX, acquireSem, VK_NULL_HANDLE, &img);
while (!smallJobs.empty() && vkGetFenceStatus(dev, fences[img]) != VK_SUCCESS)
    smallJobs.runOne();                              // keep each job < 1 ms
vkWaitForFences(dev, 1, &fences[img], VK_TRUE, UINT64_MAX);   // only if still not ready
vkResetFences(dev, 1, &fences[img]);
vkQueueSubmit(gfxQueue, 1, &submit, fences[img]);
vkQueuePresentKHR(presentQueue, &present);
```

### Barriers — within a queue / subpass
- **`srcStageMask` as early as possible, `dstStageMask` as late as possible**, and both as
  **narrow** as possible.
- On tilers, a barrier inside a subpass with `BOTTOM_OF_PIPE` → `TOP_OF_PIPE` flushes
  everything before it and stalls everything after it.
- `TOP_OF_PIPE` in `srcStageMask` / `BOTTOM_OF_PIPE` in `dstStageMask` mean an **empty** scope.
  Use only when other sync (e.g. semaphores) already covers the dependency.
- **Prefer global memory barriers** over buffer memory barriers unless you need a specific range.
- **Batch** image and buffer barriers that share scopes into a single `vkCmdPipelineBarrier`.
- Reference: Khronos Synchronization Examples —
  https://github.com/KhronosGroup/Vulkan-Docs/wiki/Synchronization-Examples

### Events
- **Prefer barriers to events.**
- Events allow host → queue sync (e.g. late-latched VR head pose before time-warp). Use with
  extreme caution: a submission that waits too long may be killed by the OS as hung.

### Wait idle
`vkQueueWaitIdle` / `vkDeviceWaitIdle` are very heavy. **Use only at teardown.**

---

## 13. Swapchain

- **`VK_PRESENT_MODE_FIFO_KHR`**. `MAILBOX` can smooth pacing but discards finished frames,
  wasting GPU work and power. Profile and optimize under FIFO; use MAILBOX only when minimal
  latency is essential.
- **`minImageCount = 3`**. Android allows 2 (less memory, but a missed vsync stalls the
  pipeline); more than 3 costs memory for little gain.
- Semaphores for graphics ↔ present, fences for GPU → host (§12).

> Vendor note: Qualcomm also recommends implementing surface **pre-rotation** on Android.

---

## 14. Robustness and validation

- **`robustBufferAccess`**: always available, catches out-of-bounds access, but can cost
  significant performance on some GPUs. **Enable in development, disable in release.**
- **Validation layers**:
  - Run the Khronos validation layers regularly, **all** of them, **latest release**.
  - Run on **multiple Galaxy devices** — engines take different paths per device (e.g. texture
    formats).
  - Fix every message before release.
  - Error codes categorize issues; they aren't unique message IDs. **Don't parse layer output**
    (codes and text change between releases).
  - If a message is unclear, read the layer source. Report false positives or misses upstream.
- Arm **PerfDoc** / the Khronos layer's Arm best-practice checks
  (`VALIDATION_CHECK_ENABLE_VENDOR_SPECIFIC_ARM`) flag Mali-unfriendly patterns.

---

## 15. Review checklist

- [ ] Limits, features and extensions queried; fall-backs present
- [ ] Validation layers (all, latest) clean on several devices; `robustBufferAccess` off in release
- [ ] All pipelines created at load (or hashed and cached once); single pipeline cache persisted to disk; no derivatives
- [ ] Descriptor sets prebuilt; per-image pools; unused bindings removed; dynamic offsets for per-draw offsets
- [ ] Positions in their own vertex buffer; other attributes interleaved
- [ ] UBOs preallocated, split by update rate, aligned, host-visible (persistently mapped on unified memory)
- [ ] UBOs preferred over SSBOs for inputs; buffer types match shader layout exactly
- [ ] Specialization constants for static branches; push constants ≤ 128 B or UBO fallback
- [ ] CPU frustum culling; instanced draws; opaque front-to-back then transparent
- [ ] Primary command buffers recorded in parallel; secondaries only if measured faster
- [ ] Clears via `LOAD_OP_CLEAR`; no out-of-pass `vkCmdClear*Image` in hot paths
- [ ] Load/store ops minimal; transient + lazily allocated attachments where never stored
- [ ] Upscale only when fragment-bound; method profiled (quad vs blit)
- [ ] Semaphores graphics↔present; fences GPU→host; fence polling, no blocking waits in the loop
- [ ] Barriers narrow, early-src/late-dst, batched, global where possible; no events unless essential
- [ ] No `WaitIdle` outside teardown
- [ ] `FIFO`, `minImageCount = 3`

### Related resources
- Khronos Vulkan Samples: https://github.com/KhronosGroup/Vulkan-Samples
- Arm Mali Best Practices (Vulkan + GLES): https://developer.arm.com/documentation/101897/latest
- Arm PerfDoc: https://github.com/ARM-software/perfdoc
- LunarG Validation Layers deep dive: https://www.lunarg.com/wp-content/uploads/2016/09/LunarG-Layers-Webinar-Sept-2016.pdf
