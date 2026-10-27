# OPENGLESGUIDESSAMSUNG.md — Samsung Galaxy OpenGL ES Usage Rules for Agents

Rules for agents writing or reviewing OpenGL ES code meant to run well **across the Galaxy
device range** (which mixes Arm Mali, Qualcomm Adreno, and Samsung Xclipse GPUs — all
tile-based). Distilled and rewritten from Samsung's *OpenGL ES Usage Recommendations*
(Galaxy GameDev): https://developer.samsung.com/galaxy-gamedev/resources/articles/opengl.html

The source assumes familiarity with GLES and with tile-based rendering (TBR). For basics see
`OPENGLESGUIDES.md`. For vendor specifics see `MALIGPUGUIDE.md` and `ADRENOGPUGUIDE.md`.

---

## 0. TL;DR

1. **Query, don't assume**: GLES version, limits (e.g. max texture size), and extensions at run
   time, with fall-backs. Test on many devices and GPU vendors.
2. **Debug builds**: `KHR_debug` / debug output (core in ES 3.2) + `glGetError`.
   **Release builds**: consider `GL_KHR_no_error`.
3. **Upload all textures and compile all shaders at load time**; never in the render loop.
4. **Prefer immutable textures** (`glTexStorage*` + `glTexSubImage*`); on ES 2.0, warm up
   textures with off-screen dummy draws.
5. **Cache program binaries** (`glGetProgramBinary` / `glProgramBinary`) and rebuild from source
   if a cached binary fails to link (driver OTA updates invalidate them).
6. **Batch buffer and texture updates**; split resources by update frequency to avoid
   silent **orphaning** (which can cause out-of-memory).
7. **Bind each framebuffer once per pass** and submit all its draws together.
8. **Draw order**: opaque front-to-back → alpha-test / `discard` → blended back-to-front.
9. **Never stall**: no synchronous `glReadPixels`; use PBOs + fence syncs.
10. **`glClear` at frame start** (skip loading old contents) and
    **`glInvalidateFramebuffer`** (ES 3.0+) / `EXT_discard_framebuffer` (ES 2.0) for attachments
    you don't need stored.

---

## 1. Know your target

- Query at run time: maximum GLES version, capabilities/limits, and extensions. Implement
  fall-back paths for anything optional.
- Account for GPU architecture differences between vendors.
- Undefined behaviour is easy to hit when the spec isn't followed exactly. Catch it with
  `KHR_debug`, `glGetError()`, and GPU debugging tools.
- Debug checking has a run-time cost. Strip it from release builds; consider `GL_KHR_no_error`.
- Test on a wide spread of devices, chipsets and GPU architectures, early.
- Read Samsung's *Game Asset Optimization Recommendations* first:
  https://developer.samsung.com/galaxy-gamedev/resources/articles/asset.html

---

## 2. Buffer updates and orphaning

GL calls are asynchronous: the GPU may still be reading a buffer for frame N−1 when the app
writes it for frame N. The driver either **stalls** until the GPU is done, or **orphans** the
buffer (silently allocates a fresh copy behind the same handle). Orphaning avoids the stall but
raises memory use and **can cause out-of-memory errors without warning**.

**Rules**
- Batch updates to a buffer so it changes as few times per frame as possible.
- Split data by update frequency (e.g. per-frame cloth positions in one buffer, static UVs in
  another).
- When loading from files, prefer **mapped buffer** writes (`glMapBufferRange`) — fewer copies.
- Consider explicit **multi-buffering** (ring of N buffers + fences) so you control which copy
  the GPU is reading instead of relying on implicit orphaning.

---

## 3. Texture uploads

### Why mutable textures stutter
`glTexImage*` lets an app change a level's size/format later. So drivers usually **defer** the
copy from driver memory to GPU-optimized (tiled/twiddled) memory until the **first draw that
samples the texture**. That deferral shows up as a frame hitch mid-game.

### Immutable textures (ES 3.0+, or `EXT_texture_storage`)
`glTexStorage2D` allocates all mip levels with a fixed format and size. Fill them with
`glTexSubImage2D`. The driver can start the GPU-side copy immediately, so there's no draw-time
hitch.

```c
glBindTexture(GL_TEXTURE_2D, tex);
glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, w, h);    // immutable allocation
for (int l = 0; l < levels; ++l)
    glTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, w >> l, h >> l, GL_RGBA, GL_UNSIGNED_BYTE, pixels[l]);
```

Even immutable textures must be **created during loading**. Creating them in the render loop
still costs host-to-device transfer time.

### Texture warm-up (ES 2.0 / no immutable storage)
After loading a level, issue **off-screen dummy draws that sample every new texture**. This
forces the deferred upload at load time instead of during gameplay.

### Texture orphaning
Same mechanism as buffers, and **more common** (textures are read later in the pipeline).
Typical cause: a texture atlas updated many times per frame.
- Split atlases by update frequency: **static**, **updated on level load**, **updated every
  frame**.
- **Texture arrays** may be one contiguous allocation in the driver, so touching one layer can
  orphan the **whole array**. Split arrays by update frequency too.
- Batch texture updates; consider explicit multi-buffering.

---

## 4. Shader precision

- Use `lowp` / `mediump` where acceptable: faster ALU, lower power.
- **Compilers may promote precision** (e.g. run `mediump` at fp32) when conversions would cost
  more. A shader that looks perfect on a device that promotes can show **artifacts on a device
  that honours `mediump`**. Conversely, some devices' low precision can hide real bugs.
- Therefore: test precision-sensitive shaders on many devices (several vendors) early.

---

## 5. Shader compilation and caching

- Compile and link **every** shader at load time. Compiling mid-game causes stutter (it's CPU-
  and memory-heavy).
- Android's `EGL_ANDROID_blob_cache` caches compiled shaders automatically, but the cache is
  **small and its size can't be queried** — large games can't rely on it.
- Cache binaries yourself:
  1. Compile and link all programs during loading.
  2. `glGetProgramBinary` (ES 3.0 core; `OES_get_program_binary` on ES 2.0) → save to app storage.
  3. On later runs, `glProgramBinary` from the file instead of compiling.
  4. **Check `GL_LINK_STATUS` after `glProgramBinary`.** If it failed (e.g. a driver OTA update
     changed the binary format), discard the cache and recompile from source.

```c
glProgramBinary(prog, fmt, blob, len);
GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
if (!ok) { /* delete cache file, compile + link from GLSL source, re-save binary */ }
```

---

## 6. Do less work

### View-frustum culling
The cheapest draw is one never submitted. Cull on the CPU against bounding volumes before
issuing draws in any complex 3D scene.

### Minimize overdraw
With depth testing on, sort **opaque** draws **front-to-back** so early depth tests reject
hidden fragments. The sort doesn't need to be perfect — balance CPU sorting cost against the
overdraw it saves (e.g. coarse depth buckets).

---

## 7. State changes

### Framebuffer binding
On tile-based GPUs, switching the bound framebuffer before finishing its draws can trigger
partial renders: extra flushes, overdraw, and costly loads/stores to system memory.
**Bind a framebuffer once per render pass and submit all its draws before switching.**

### Draw order by type

| Draw type | Depth write | Depth test |
|---|---|---|
| Opaque | on | on |
| Alpha test / `discard` | on | on |
| Blended | **off** | on |

1. **Opaque first** — builds the depth buffer so later fragments can be rejected early.
2. **Alpha-tested / `discard`** next — these may stall depth/stencil-dependent draws until
   visibility is resolved, so keep them few and after opaques.
3. **Blended / transparent last** (back-to-front as blending requires).

### Shader patching
Some fixed-function state (e.g. blending) may be emulated in shader code. The driver patches
compiled shaders with state at draw time. This is usually cheap, but it's one more reason to
**keep state changes to a minimum**.

---

## 8. Don't stall the pipeline

The CPU queues work while the GPU processes earlier frames. Android's window system keeps 2–3
buffers queued to keep both busy. Anything that makes the CPU wait for the GPU breaks this.

- **Synchronous `glReadPixels` drains the pipeline** and blocks the CPU.
- Use a **pixel buffer object**: bind `GL_PIXEL_PACK_BUFFER`, call `glReadPixels` (returns
  immediately), insert `glFenceSync`, and map the PBO a few frames later once
  `glClientWaitSync` / `glGetSynciv` reports the fence signalled.
- PBO data still arrives late and the copy has a bandwidth cost — use only when needed
  (screenshots, readback features).

```c
glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo[i]);
glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, 0);   // async into PBO
fence[i] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
// ...frames later, when fence[i] is signalled:
void* px = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, size, GL_MAP_READ_BIT);
```

---

## 9. Framebuffer load and store (bandwidth)

Memory bandwidth is limited and power-hungry. Tell the driver what it does **not** need to
load or store.

- **Avoid loading old contents**: `glClear` each attachment at the start of the pass. Many
  drivers treat a clear as "previous contents not needed" and take a fast path. (Samsung notes
  to drop this if a specific GPU vendor advises against it.)
- **Avoid storing unneeded results** (e.g. depth/stencil after the pass):
  - ES 3.0+: `glInvalidateFramebuffer(GL_FRAMEBUFFER, n, attachments)` before unbinding or
    swapping.
  - ES 2.0: `glDiscardFramebufferEXT` (`GL_EXT_discard_framebuffer`).
  - This helps on **all** GPU architectures.

```c
// end of pass: keep color, drop depth/stencil
const GLenum drop[] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, drop);
```

> Source typo: the page says "glValidateFramebuffer"; the correct call is
> `glInvalidateFramebuffer`.

---

## 10. Review checklist

- [ ] Version, limits and extensions queried at run time; fall-backs present
- [ ] `KHR_debug` in debug builds; `KHR_no_error` considered for release
- [ ] All textures created and uploaded at load; immutable storage where available; ES 2.0 warm-up draws
- [ ] Atlases and texture arrays split by update frequency
- [ ] Buffer updates batched; static/dynamic data split; mapped writes for file loads; multi-buffering where needed
- [ ] All programs compiled at load; binaries cached; link status checked after `glProgramBinary`
- [ ] Precision lowered, and tested on devices that honour `mediump`
- [ ] CPU frustum culling
- [ ] Opaque front-to-back → alpha-test → blended; blended draws have depth write off
- [ ] One framebuffer bind per pass
- [ ] No synchronous `glReadPixels`; PBO + fence for readback
- [ ] `glClear` at pass start; `glInvalidateFramebuffer` / `EXT_discard_framebuffer` at pass end
- [ ] Tested on Mali, Adreno and Xclipse Galaxy devices

### Related Samsung / Arm resources
- Samsung GPU architecture articles: https://developer.samsung.com/galaxy-gamedev/resources/articles/gpu-technologies.html ,
  https://developer.samsung.com/galaxy-gamedev/resources/articles/gpu-framebuffer.html
- Arm Mali Best Practices (GLES + Vulkan): https://developer.arm.com/documentation/101897/latest
- Arm OpenGL ES SDK for Android samples: https://github.com/ARM-software/opengl-es-sdk-for-android
