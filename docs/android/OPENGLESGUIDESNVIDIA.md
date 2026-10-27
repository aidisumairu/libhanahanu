# OPENGLESGUIDESNVIDIA.md — OpenGL ES Performance Rules (NVIDIA) for Agents

Performance-focused rules for agents writing, reviewing, or optimizing OpenGL ES 2.0+
code. Distilled and rewritten from NVIDIA's *OpenGL ES Programming Tips*
(Jetson Linux Developer Guide r36.5.2):
https://docs.nvidia.com/jetson/archives/r36.5.2/DeveloperGuide/SD/Graphics/GraphicsProgramming/OpenglEsProgrammingTips.html

> **Scope warning — read first.** The source document targets **NVIDIA Jetson (Linux,
> NVIDIA GPU)**, not Android. Most rules are API-level and apply to Android unchanged, but
> a few are NVIDIA-specific or behave differently on the tile-based GPUs common in Android
> phones (Arm Mali, Qualcomm Adreno, Imagination PowerVR). Those are flagged
> **[Android note]** below. Companion guide for Android fundamentals (lifecycle, threading,
> buffers, textures): `OPENGLESGUIDES.md`.

Rule IDs (S1, G1, P1, T1, M1) match the NVIDIA document so findings can be cross-referenced.

---

## 0. Ground rules for any optimization task

1. **Benchmark, then change, then benchmark again — and look at the rendered image.**
   Several rules below trade against each other (CPU vs. memory vs. bandwidth vs. shader
   ALU vs. precision vs. quality). No rule is free; measurements decide.
2. **Find the bottleneck stage before optimizing.** Work backwards from the end of the
   pipeline (fragment → raster → vertex → CPU/driver), since upstream work drives
   downstream load.
3. **Make subsystems individually toggleable** (terrain, sky, UI, water, icons…) so their
   cost can be isolated by disabling them one at a time.
4. **Cheap probe for shader bottlenecks:** multiply a shader's output by zero (the compiler
   strips the now-dead work) and see if frame rate rises. If it does, that shader is on the
   critical path. Conversely, adding dummy ALU/texture work and seeing no drop shows
   headroom.
5. Report what you measured, on which device, and the before/after numbers.

---

## 1. State management (CPU/driver overhead)

| ID | Rule | Agent action |
|---|---|---|
| **S1** | Never set state redundantly. | Move constant state (`glClearDepthf`, `glColorMask`, `glViewport`, `glClearColor`, `glEnable(GL_CULL_FACE)`, `glFrontFace`…) to init / surface-change. Don't "reset to defaults" after each draw in production code. |
| **S2** | Don't query GL state in the render loop. | Remove `glGet*` / `glIs*` from per-frame code. Query extensions, limits, and uniform/attribute locations once at init. The app should track its own state. Keep `glGetError` checks to debug builds. |
| **S3** | Batch draws on shared state. | Sort draws by program first (program switches are expensive), then by texture/uniform/blend state within each program. |
| **S4** | Don't re-apply per-object state on bind. | Texture filter/wrap params are stored *in the texture object* — set them once at creation, not on every bind. Skip `glUniform*` calls whose value hasn't changed since that program was last used (cache last-set values per program). |
| **S5** | Enable back-face culling whenever back faces are invisible. | `glEnable(GL_CULL_FACE)` once at init; it's off by default. Disable only for genuinely two-sided geometry. |

**Smell to grep for:** `glTexParameteri` inside draw code; `glGetUniformLocation` /
`glGetAttribLocation` / `glGetIntegerv` in `onDrawFrame`; `glUseProgram` interleaved
A-B-A-B.

```
Bad:  Use(21) DrawX1  Use(59) DrawY1  Use(21) DrawX2  Use(59) DrawY2
Good: Use(21) DrawX1 DrawX2           Use(59) DrawY1 DrawY2
```

Tooling: capture an API call trace to spot poor batching. On Android use a GPU capture /
trace tool (e.g. AGI, RenderDoc, or the GPU vendor's profiler); NVIDIA's doc mentions
PerfHUD ES.

---

## 2. Geometry (vertex fetch, transform, draw calls)

### G1 — Use indexed primitives
The GPU caches transformed vertices (post-transform cache) and can only reuse them when
it recognizes the same index. Draw with `glDrawElements`. For complex meshes where vertex
processing is the bottleneck, **reorder indices for cache locality** offline (e.g. Tom
Forsyth's *Linear-Speed Vertex Cache Optimisation*; meshoptimizer-style tools implement
this). Note: the cache holds a fixed number of *bytes/attributes*, not vertices — fat
vertices hit it less often.

### G2 — Shrink vertex attributes
Use the smallest type that preserves quality; it saves bandwidth and improves the
pre-transform cache:

| Attribute | Instead of `GL_FLOAT` ×N, try |
|---|---|
| Positions (simple/small objects) | 3× `GL_BYTE` or 3× `GL_SHORT` (+ scale in the model matrix) |
| Positions needing float | half-floats via `OES_vertex_half_float` (query first) |
| Colors | 3–4× `GL_UNSIGNED_BYTE`, `normalized = true` |
| Texture coords (non-tiling) | `GL_UNSIGNED_SHORT`/`BYTE`, `normalized = true` (cube-map lookups needn't be normalized) |
| Normals | 3× `GL_SHORT`, `normalized = true`; or 2 components and reconstruct z in the vertex shader when the sign is known: `z = sqrt(1.0 - x*x - y*y)` |

- Derive data when the shape allows it (a unit sphere's normal = its normalized position).
- **Constant attribute for a whole draw?** Don't replicate it per vertex:
  `glDisableVertexAttribArray(loc); glVertexAttrib4f(loc, ...)`.
- Benchmark: if vertex processing is already saturated, extra shader unpacking can cost
  more than the bandwidth saved.

> Correction: the NVIDIA page writes the reconstruction as `(1 − x² + y²)^½`; the correct
> formula is `sqrt(1 − x² − y²)`.

### G3 — Pack attributes
Attribute slots are limited (`GL_MAX_VERTEX_ATTRIBS`, often 8–16) and are **not** packed
automatically (unlike varyings/uniforms). Combine unrelated small attributes — e.g. two
`vec2` UV sets → one `vec4` — and swizzle in the shader (swizzling is ~free).

### G4 — Layout: array of structures (interleaved) by default
- **Interleaved (AoS)**: preferred; one contiguous fetch per vertex. Always use for static
  data.
- **Separate arrays (SoA)**: only for attributes updated dynamically. Then **split**: static
  attributes interleaved in one VBO, dynamic attributes in their own small VBO(s) (grouped
  by update frequency) so updates are sequential writes.

### G5 — Pick one winding convention and keep it
Decide CW vs. CCW up front for all assets. Don't toggle `glFrontFace` between batches.

### G6 — Always use VBOs and IBOs
- No client-side vertex arrays in production: every `glDrawArrays` /`glDrawElements` should
  source from a bound `GL_ARRAY_BUFFER`, and every `glDrawElements` from a bound
  `GL_ELEMENT_ARRAY_BUFFER`.
- Default to `GL_STATIC_DRAW`, **even for buffers updated every few frames**. Switch to
  `GL_DYNAMIC_DRAW`/`GL_STREAM_DRAW` only after a benchmark shows a win.

> [Android note] `OPENGLESGUIDES.md` shows client-side arrays for teaching; treat that as
> legacy. Production code follows G6.

### G7 — Fewer, bigger draw calls
Each draw has roughly fixed CPU cost. If a frame issues **hundreds to thousands** of
draws, consolidate:
- Put many models with the same vertex layout into one large VBO; select subsets with
  index buffers / offsets (`first` in `glDrawArrays`, byte offset in `glDrawElements`).
- Stitch disconnected strips with degenerate triangles (or `NV_primitive_restart2` where
  available; ES 3.0+ has primitive restart in core).
- If batches split only because of texture changes, use an atlas (T5).

### G8 — Smallest index type
`GL_UNSIGNED_BYTE` when a buffer has ≤ 256 unique vertices, else `GL_UNSIGNED_SHORT`
(32-bit only via `OES_element_index_uint` / ES 3.0). If batching (G7) forces a larger index
type, batching still wins.

### G9 — No buffer allocation in the render loop
- Preallocate sufficiently large buffers at init: `glBufferData(target, size, NULL, usage)`,
  then fill with `glBufferSubData`.
- Writing to a buffer the GPU is still reading causes pipeline stalls — **round-robin 2–3
  buffers** for per-frame dynamic data.

### G10 — Cull on the CPU first
Before optimizing a heavy vertex shader, reject off-screen objects on the CPU with a
bounding volume vs. view-frustum test:
- **Sphere**: cheapest test; best for roughly rotationally symmetric objects.
- **Box (AABB/OBB)**: slightly costlier, much tighter for most shapes.
- Use hierarchies (BVH, octree, quadtree) when object counts are large.

---

## 3. Shader programs

Treat shaders as the innermost loop of the program. Before tuning a vertex shader, confirm
CPU culling (G10). Before tuning a fragment shader, confirm you aren't generating excess
fragments (overdraw, P4).

| ID | Rule | Details |
|---|---|---|
| **P1** | Move work up the pipeline. | Cost grows by orders of magnitude CPU → vertex → fragment. Per-draw constants belong on the CPU (uniforms); per-vertex/primitive work in the vertex shader. Example: transform the light vector to eye space and pre-normalize it on the CPU, pass as a uniform. |
| **P2** | Write small, specialized shaders. | Don't branch on uniforms to emulate multiple shaders ("über-shaders"); compile variants instead (assemble source per variant at the app level via `glShaderSource`). Many small fast shaders beat a few slow general ones, even at the cost of more program switches. Beware generic shared helper functions that hide shortcuts. |
| **P3** | Exploit app-specific knowledge. | Screen-aligned quads (UI, post-FX): give vertices in NDC [-1,1] and write `gl_Position` directly — no matrix. If the model-view matrix is orthonormal (no non-uniform scale), skip the inverse-transpose normal matrix. |
| **P4** | Optimize for early depth/stencil reject. | Draw opaque geometry **front-to-back** with depth test on. Reduce UI overdraw with depth or stencil masking. Measure depth complexity by incrementing the stencil buffer. When fragment-bound and vertex has headroom, try a **depth pre-pass**: pass 1 `glColorMask(false×4)` depth only; pass 2 color on with `glDepthMask(GL_FALSE)` and `GL_LEQUAL`/`GL_EQUAL`. Gains of 10× are possible in fragment-bound scenes. |
| **P5** | Avoid `discard` and shader depth writes. | Both can disable early-Z. Restrict alpha-tested (`discard`) geometry to where it's needed, ideally with depth writes off. Avoid `gl_FragDepth`-style writes (`GL_NV_fragdepth`/`EXT_frag_depth`). |
| **P6** | Avoid conditionals, especially in fragment shaders. | Fragments run in groups; both sides of a branch may execute. Prefer math: `clamp(nDotL, 0.0, 1.0)` instead of `if (nDotL > 0.0)`. **Never sample mipmapped textures inside a branch that depends on run-time values** — derivatives become undefined. `texture*Lod` variants work around it but are costlier. |
| **P7** | Use precision qualifiers deliberately. | Start `highp`, lower to `mediump`/`lowp` until artifacts appear. Need `highp`: positions, `exp`/`pow`/trig, large-texture UVs. Often fine at `lowp`/`mediump`: colors, normals, texture samples, many uniforms. Float-texture samples need more than `lowp`. Fragment shaders have no default precision — always declare one. |
| **P8** | Use built-ins. | `gl_FrontFacing`, `reflect()`, `normalize()`, `dot()`, `mix()`, `clamp()` etc. may map to hardware; don't hand-roll them. |
| **P9** | Consider LUT textures for heavy math. | When a shader is ALU-bound and ALU ops far exceed texture ops, encode sub-expressions in a 1D/2D texture sampled with `GL_NEAREST`. Benchmark — the old "normalization cube map" trick is usually a loss on modern GPUs. |
| **P10** | Limit dependent (indirect) texture reads. | A fetch whose coordinates come from another fetch serializes latency and scatters cache access. Trade memory to remove them where it benchmarks well. |
| **P11** | Don't let GLSL sugar hide math. | Use `mat3 * vec3` for rotations, not `mat4 * vec4`. Rotations about a principal axis can be a few `sin`/`cos` multiplies on specific components. Count scalar ops, not lines. |
| **P12** | Normalize only when it matters. | Normalize interpolated normals in the fragment shader (interpolation shortens them) when they feed a lighting dot product. Skip normalizing *before* interpolation if the normal matrix is rotation-only. Don't normalize "just in case." |

---

## 4. Textures (memory & bandwidth)

### T1 — Compress textures
Less memory, less bandwidth, better cache efficiency, faster loading — often allowing
*higher* resolution at equal memory. Compress offline.

| NVIDIA doc recommends | Use for |
|---|---|
| S3TC/DXT (`EXT_texture_compression_s3tc`) — 8:1 / 4:1 | Photographic, smooth color images (anything JPEG handles well). Poor for hard edges. |
| LATC (`EXT_texture_compression_latc`) — 2:1 | Two-channel data, high-quality normal maps (reconstruct z in shader). |

> **[Android note]** S3TC/LATC are desktop/NVIDIA formats and are **not available on most
> Android GPUs**. On Android use **ETC2/EAC** (guaranteed in ES 3.0+, the safe default),
> **ASTC** (`KHR_texture_compression_astc_ldr`, widely supported on modern devices, best
> quality/size flexibility), or **ETC1** for ES 2.0-only devices (RGB, no alpha). Always
> query `GL_EXTENSIONS` before using an optional format, and ship a fallback.

### T2 — Mipmap when texels don't map 1:1 to pixels
- Minification without mipmaps = sparse sampling = poor cache use and aliasing.
- Debug trick: tint each mip level a different color to see how much minification occurs;
  if most of the texture is always minified, it's too big (T3).
- `glGenerateMipmap` uses a fast box filter. **Generate mip chains offline** with better
  filters (Lanczos/sinc) for static assets; use `glGenerateMipmap` for dynamic textures.
- Skip mipmaps only for strictly 1:1 content (typically 2D UI). Cost: +33% memory.

### T3 — Smallest texture size that looks acceptable
Size for the projected on-screen footprint, not the source asset. Full-screen overlays
and blended effects can often use a smaller, magnified texture.

### T4 — Smallest format / type
- UI art that compresses badly but has few colors → `GL_UNSIGNED_SHORT_5_6_5` (or
  `4_4_4_4` / `5_5_5_1` with alpha).
- Grayscale → `GL_LUMINANCE` (ES 2) / `GL_R8` (ES 3). Tinted grayscale: luminance + tint
  uniform.
- Normal maps that don't compress well → two channels in `GL_LUMINANCE_ALPHA`, derive z.
- RGB (24-bit) is usually **not** smaller/faster than RGBA (32-bit) in GPU memory — use the
  spare alpha channel for a useful mask (specular/reflectance, water/glass areas).

### T5 — Texture atlases / arrays
Pack many images into one texture object so differently-textured objects share a draw
call (G7).
- With mipmapping, pad sub-images enough that lower mips don't bleed neighbors.
- Images needing `GL_REPEAT`/`GL_MIRRORED_REPEAT` tiling should stay outside the atlas
  (emulating wrap in the shader costs ALU).
- Same-size images (icons) → **array textures** (ES 3.0 `GL_TEXTURE_2D_ARRAY`) avoid atlas
  bleeding/wrap problems.

### T6 — Avoid float textures
Expensive in memory and bandwidth, may support only `GL_NEAREST` filtering, and need
high-precision samplers. Prefer fixed-point + scale; e.g. pack a 16-bit value into two
8-bit channels (LA8/RG8) and unpack in the shader.

### T7 — Prefer power-of-two textures
ES 2.0 NPOT textures: `GL_CLAMP_TO_EDGE` only and no mipmaps (unless
`OES_texture_npot` or ES 3.0). Hardware may pad NPOT internally anyway, so the memory
saving is real only for large textures (hundreds of texels per side).

### T8 — Update textures sparingly
Ask whether it must change every frame. Environment maps and shadow maps can often be
refreshed every N frames or only when the scene changes enough.

### T9 — Update textures efficiently
- Use `glTexSubImage2D` instead of re-specifying with `glTexImage2D`.
- Pass the **same format and type** the texture was created with to avoid conversion.
- Uploading a sub-rectangle of a larger client image: set `GL_UNPACK_ROW_LENGTH`
  (`EXT_unpack_subimage` in ES 2, core in ES 3.0) and upload in one call instead of
  row-by-row.

### T10 — Split opaque and blended rendering
Draw opaque geometry with blending **off** (front-to-back, P4), then transparent geometry
with blending on in the required back-to-front order. Benchmark — it reduces batching.

### T11 — Filter only as much as the image needs
Start with the cheapest filter, inspect the output, and only escalate:
nearest (1 texel) → bilinear (≤4) → trilinear (≤8) → anisotropic (most expensive).
Mipmaps don't automatically justify trilinear. Anisotropic only helps surfaces at steep
angles to the view (ground planes, roads). Record the measured cost of each step.

### T12 — Exploit tiling
Store one repeating tile with `GL_REPEAT`, or a quarter tile with `GL_MIRRORED_REPEAT`.
Break visible repetition with a cheap low-frequency grayscale modulation texture.

### T13 — Render to texture with FBOs
Avoid `glCopyTexImage2D`/`glCopyTexSubImage2D`. Attach the texture to a framebuffer
object and render into it directly. Always check
`glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE`. In ES 2.0 not every
format is color-renderable (e.g. `LUMINANCE`/`ALPHA` generally aren't) — use RGB/RGBA
targets or fall back to copies for those formats.

---

## 5. Miscellaneous framebuffer rules

| ID | Rule | Details |
|---|---|---|
| **M1** | Avoid framebuffer readback. | `glReadPixels` flushes the pipeline and kills CPU/GPU parallelism. If unavoidable (e.g. color-ID picking), read a minimal region, ideally at the start of the next frame. Use `GL_PACK_ROW_LENGTH` (`NV_pack_subimage` / ES 3.0) for sub-rectangles. On ES 3.0, consider async readback via pixel buffer objects. |
| **M2** | Don't clear needlessly. | If every pixel is overwritten each frame, the NVIDIA doc says skip the color clear; restrict partial updates with `glScissor`. See Android note. |
| **M3** | Disable blending when not needed. | Blending reads and writes the framebuffer — roughly doubling bandwidth for those fragments. Keep blended fragment counts low. |
| **M4** | Minimize memory fragmentation. | Reuse buffer and texture objects; preallocate pools at init; round-robin 2 objects for dynamic data (also avoids sampling a texture while rendering into it, which is undefined). See §6. |

> **[Android note on M2]** On tile-based mobile GPUs (most Android phones), the
> recommendation reverses for full-frame passes: **call `glClear` on color, depth *and*
> stencil at the start of every frame / render-target bind**, even if you overwrite every
> pixel. The clear lets the driver skip loading the previous contents from memory into
> tile memory, which *saves* bandwidth. Likewise, invalidate depth/stencil you won't need
> after the pass (`glInvalidateFramebuffer` in ES 3.0, `EXT_discard_framebuffer` in ES 2.0)
> so they aren't written back. The scissor advice for partial updates still applies.

---

## 6. Video memory allocation & fragmentation

GPU memory is more constrained than system memory: multiple memory types, banking (e.g.
alternating mip levels in different banks), and alignment rules. NVIDIA does not offer
multiple independent heaps, so the application must avoid fragmenting it.

**Calls that allocate long-lived GPU memory:** `glBufferData`, `glTexImage2D`,
`glCopyTexImage2D` (when allocating), `eglCreateWindowSurface`,
`eglCreatePbufferSurface`, `eglCreatePixmapSurface`.
**Calls that free it:** `glDeleteBuffers`, `glDeleteTextures`, `eglDestroySurface`.
Treat them like `malloc`/`free`.

**Calls that reuse/update in place (no allocation):** `glBufferSubData`,
`glTexSubImage2D`, `glCopyTexSubImage2D`; restrict rendering with `glViewport` /
`glScissor`; draw a sub-range with `first`/offsets; sample a sub-region via texture
coordinates.

### Practices (in priority order)
1. **Allocate large buffers early**, at startup, before free space gets broken up.
2. **Combine many small allocations into few large ones** — multiple meshes end-to-end in
   one VBO, many images in one atlas. This also reduces bind calls.
3. **Standardize allocation sizes**, ideally one size (or a small set of power-of-two
   size classes; use the smallest class that fits). Wasting < ~5% per buffer is fine.
4. **Reuse instead of free + reallocate** — reload buffers with new data, including across
   mode/level switches; size the shared buffer for the worst case.
5. **Keep allocation out of the frame loop.**
6. If dynamic allocation is unavoidable, **group related allocations and frees together**
   (allocate → use → free before the next allocation, where possible).

> [Android note] On Android the GPU usually shares system RAM (unified memory), and the
> context can be destroyed when the app is backgrounded. Pools must be rebuilt in
> `onSurfaceCreated` after context loss (see `OPENGLESGUIDES.md`). The pooling rules above
> still reduce driver overhead and allocation hitches.

---

## 7. Platform-specific item (Jetson only)

High reported graphics-driver CPU usage on **Jetson Linux** may actually be yield time.
NVIDIA suggests `export __GL_YIELD=USLEEP`. This is an NVIDIA Linux driver environment
variable — **it does not apply to Android**; don't add it to Android projects.

---

## 8. Review checklist (use when auditing a renderer)

**State**
- [ ] No constant state set per frame; no "reset to default" blocks (S1)
- [ ] No `glGet*`/`glIs*`/location lookups per frame (S2)
- [ ] Draws sorted by program, then texture/state (S3)
- [ ] Texture params set at creation only; uniform writes cached (S4)
- [ ] Back-face culling enabled at init (S5)

**Geometry**
- [ ] Indexed draws, cache-optimized index order for complex meshes (G1)
- [ ] Compact attribute types with `normalized` where applicable (G2)
- [ ] Constant-per-draw attributes via `glVertexAttrib*` (G2)
- [ ] Attributes packed; under `GL_MAX_VERTEX_ATTRIBS` with headroom (G3)
- [ ] Static data interleaved; dynamic data in separate small VBOs (G4)
- [ ] Single winding convention (G5)
- [ ] All draws from bound VBO/IBO; `GL_STATIC_DRAW` unless benchmarked otherwise (G6)
- [ ] Draw-call count reasonable (not hundreds/thousands of tiny draws) (G7)
- [ ] Smallest index type (G8)
- [ ] No buffer allocation in loop; dynamic buffers round-robined (G9)
- [ ] CPU frustum culling with bounding volumes (G10)

**Shaders**
- [ ] Per-draw math on CPU, per-vertex math in VS (P1)
- [ ] Specialized shader variants, no uniform-driven über-branches (P2)
- [ ] NDC passthrough for full-screen/UI quads (P3)
- [ ] Opaque front-to-back; depth pre-pass evaluated if fragment-bound (P4)
- [ ] `discard` / depth writes minimized (P5)
- [ ] Branches replaced with `clamp`/`mix`/`step`; no mip-sampling in dynamic branches (P6)
- [ ] Precision lowered where artifact-free (P7)
- [ ] Built-ins used (P8); LUTs considered for ALU-bound shaders (P9)
- [ ] Dependent texture reads minimized (P10)
- [ ] `mat3` for rotations, minimal scalar ops (P11)
- [ ] Normalization only where visible (P12)

**Textures**
- [ ] Compressed formats supported on the target (Android: ETC2/ASTC/ETC1) (T1)
- [ ] Offline-filtered mipmaps for static minified textures (T2)
- [ ] Sizes match on-screen footprint (T3); minimal formats (T4)
- [ ] Atlases/array textures to merge draws (T5)
- [ ] No float textures without justification (T6); POT preferred (T7)
- [ ] Updates infrequent and via `glTexSubImage2D` with matching format/type (T8, T9)
- [ ] Opaque and blended passes separated (T10)
- [ ] Filtering escalated only after visual inspection (T11); tiling exploited (T12)
- [ ] Render-to-texture via complete FBOs, no copy-tex (T13)

**Framebuffer & memory**
- [ ] No mid-frame `glReadPixels` (M1)
- [ ] Clear strategy correct for the GPU type (Android: clear + invalidate) (M2)
- [ ] Blending off for opaque draws (M3)
- [ ] Pools allocated early, fixed sizes, reused, rebuilt after context loss (M4, §6)

---

## 9. How these rules relate to `OPENGLESGUIDES.md`

| Topic | `OPENGLESGUIDES.md` (Learn OpenGL ES) | This guide (NVIDIA) |
|---|---|---|
| Client-side arrays | Shown for teaching | Never in production (G6) |
| Vertex format | Float everything | Shrink with normalized byte/short/half (G2) |
| Mipmap generation | `glGenerateMipmap` | Prefer offline-filtered chains for static assets (T2) |
| Filtering default | Bilinear + mipmaps suggested | Start cheapest, escalate after inspection (T11) |
| Lighting branch (`gl_FrontFacing`) | `if` in fragment shader | Acceptable, but prefer branch-free math where possible (P6) |
| Clearing | Clear color + depth each frame | NVIDIA: skip when fully overwritten; **Android tilers: keep clearing** (M2 note) |
| Normalization | Re-normalize interpolated normals | Agrees — but don't normalize elsewhere needlessly (P12) |

When the two conflict, prefer this guide for performance decisions on shipping code, keep
the Android lifecycle/threading rules from `OPENGLESGUIDES.md`, and let benchmarks on the
target device settle the rest.

---

### Further reading cited by NVIDIA
- Tom Forsyth, *Linear-Speed Vertex Cache Optimisation*: https://tomforsyth1000.github.io/papers/fast_vert_cache_opt.html
- Bittner & Wonka, *Visibility in Computer Graphics*: https://www.cg.tuwien.ac.at/research/publications/2003/Bittner-2003-VCG/TR-186-2-03-03Paper.pdf
- Cem Cebenoyan, *Graphics Pipeline Performance*, GPU Gems ch. 28: https://developer.download.nvidia.com/books/HTML/gpugems/gpugems_ch28.html
