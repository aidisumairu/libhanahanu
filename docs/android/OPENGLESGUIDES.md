# OPENGLESGUIDES.md — OpenGL ES 2.0 on Android: Agent Guide

Rules and checklists for agents writing or reviewing OpenGL ES 2.0 code on Android
(Java/Kotlin via `GLES20`, or C/C++ via the NDK). Distilled from the Android lesson
series at https://www.learnopengles.com/ (Lessons 1, 3, 4, 6, 7, 8), rewritten as
actionable guidance. Where the site's advice is dated (Froyo, Dalvik), this guide
says so and gives the current position.

---

## 0. TL;DR — Rules an agent must never break

1. **All GL calls run on the GL thread.** Only inside `GLSurfaceView.Renderer`
   callbacks or a `Runnable` passed to `glSurfaceView.queueEvent(...)`.
2. **Create GL resources no earlier than `onSurfaceCreated()`.** A valid context must exist.
3. **Treat `onSurfaceCreated()` as "context may be brand new."** It is called again after
   context loss — reload every shader, texture, and buffer there. Never cache GL handles
   across context loss.
4. **Forward lifecycle:** Activity `onResume()` → `glSurfaceView.onResume()`;
   Activity `onPause()` → `glSurfaceView.onPause()`.
5. **Vertex data goes through direct, native-order buffers:**
   `ByteBuffer.allocateDirect(n).order(ByteOrder.nativeOrder())`, then reset `position(0)`.
6. **Stride and offsets are in BYTES, not elements.** Getting this wrong usually renders
   nothing with no error.
7. **Always check shader compile and program link status;** log
   `glGetShaderInfoLog` / `glGetProgramInfoLog` on failure and fail loudly.
8. **Index buffers in ES 2.0 are `GL_UNSIGNED_SHORT` or `GL_UNSIGNED_BYTE` only**
   (≤ 65,535 vertices per indexed draw unless `OES_element_index_uint` is present).
9. **Do not call `glEnable(GL_TEXTURE_2D)`** — it is an ES 1.x leftover and is an invalid
   enum in ES 2.0.
10. **Animate by elapsed time, never by frame count.**

---

## 1. Project & context setup

### Manifest
Declare the requirement so stores hide the app from incapable devices:

```xml
<uses-feature android:glEsVersion="0x00020000" android:required="true" />
```

### Requesting the context
```java
glSurfaceView = new GLSurfaceView(context);
ConfigurationInfo info = ((ActivityManager) getSystemService(ACTIVITY_SERVICE))
        .getDeviceConfigurationInfo();
if (info.reqGlEsVersion >= 0x20000) {
    glSurfaceView.setEGLContextClientVersion(2);   // must be before setRenderer
    glSurfaceView.setRenderer(renderer);
} else {
    // fallback or bail out
}
setContentView(glSurfaceView);
```

- `setEGLContextClientVersion(2)` **must** precede `setRenderer()`.
- Some emulators misreport `reqGlEsVersion`, and some fail with "No config chosen".
  If that happens in an emulator only, set an explicit config
  (`setEGLConfigChooser(8, 8, 8, 8, 16, 0)`) rather than removing the device check
  in production code.
- Use `android.opengl.Matrix`, **not** `android.graphics.Matrix` (common import bug).
- Use the static `GLES20` methods; the `GL10` parameter in renderer callbacks is unused
  in ES 2.0.

### Why `GLSurfaceView`
It gives a dedicated render thread (keeps the UI thread free), continuous or on-demand
rendering, and handles EGL setup. Prefer it unless you need `TextureView` composition
or your own EGL management.

---

## 2. Renderer lifecycle — what goes where

| Callback | When | Put here |
|---|---|---|
| `onSurfaceCreated` | First creation **and after context loss** | Clear color, compile/link programs, look up attribute/uniform locations, load textures, create VBOs/IBOs, set view matrix |
| `onSurfaceChanged` | After creation, and on every resize/rotation | `glViewport(0,0,w,h)`, rebuild projection matrix from aspect ratio |
| `onDrawFrame` | Every frame | `glClear`, update model matrices, bind state, issue draws |

Rules:
- Set state that never changes (e.g. clear color) once in `onSurfaceCreated`.
- Rebuild the projection matrix only in `onSurfaceChanged`:
  `ratio = (float) width / height; Matrix.frustumM(proj, 0, -ratio, ratio, -1, 1, near, far);`
- Look up attribute/uniform locations **once** after linking and cache the ints; don't call
  `glGet*Location` every frame.
- Always clear both color and depth when depth testing is on:
  `glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT)`.
- If only one program is used, `glUseProgram` can be called once; with several, call it
  per draw group in `onDrawFrame`.

### Threading
- UI → GL thread: `glSurfaceView.queueEvent(runnable)`.
- GL thread → UI: `view.post(...)` / `runOnUiThread(...)`.
- `requestRender()` is asynchronous. Calling it in a loop does **not** produce one frame per
  call. For multi-frame animations, put the renderer into an "animating" state, switch to
  `RENDERMODE_CONTINUOUSLY`, advance the state in `onDrawFrame`, and switch back to
  `RENDERMODE_WHEN_DIRTY` when done.
- Heavy CPU work (mesh generation, decoding) can run on a background thread, but the
  resulting `glBufferData` / `texImage2D` upload must happen on the GL thread.

---

## 3. Shaders & programs

### Compile → check → link → check
```java
int compile(int type, String src) {
    int s = GLES20.glCreateShader(type);
    if (s == 0) throw new RuntimeException("glCreateShader failed");
    GLES20.glShaderSource(s, src);
    GLES20.glCompileShader(s);
    int[] ok = new int[1];
    GLES20.glGetShaderiv(s, GLES20.GL_COMPILE_STATUS, ok, 0);
    if (ok[0] == 0) {
        String log = GLES20.glGetShaderInfoLog(s);
        GLES20.glDeleteShader(s);
        throw new RuntimeException("Shader compile failed: " + log);
    }
    return s;
}
```
Then: `glCreateProgram` → `glAttachShader` ×2 → (optional) `glBindAttribLocation` →
`glLinkProgram` → check `GL_LINK_STATUS` → on failure log `glGetProgramInfoLog`,
delete the program, throw.

- `glBindAttribLocation` only takes effect if called **before** `glLinkProgram`.
- Store shader source in `res/raw/*.glsl` (read via `openRawResource`) rather than
  concatenated Java strings — easier to edit and diff. If you inline strings, keep `\n`
  at line ends so compiler error line numbers stay meaningful.

### Precision
- Fragment shaders **must** declare a default float precision; `precision mediump float;`
  is the usual choice. Vertex shaders default to `highp`.
- Use `highp` in fragment shaders only where needed (large coordinates, precise UV math)
  and remember it is optional in ES 2.0 fragment shaders.

### Uniforms vs. attributes vs. varyings
- **uniform**: constant for a draw (MVP matrix, light position, sampler unit).
- **attribute**: per-vertex input (position, color, normal, UV). Undefined `w` defaults
  to 1.0 for `vec4` attributes fed with 3 components.
- **varying**: vertex → fragment, linearly interpolated across the triangle.

### Do work at the cheapest stage that is still correct
- Combine matrices on the CPU once per object (`Matrix.multiplyMM`) and upload one
  `u_MVPMatrix`, rather than multiplying three matrices per vertex.
  Order: `MV = View × Model`, `MVP = Projection × MV`. Don't alias input and output
  arrays in `multiplyMM` — use a temp array.
- Only linear quantities interpolate correctly via varyings. Positions interpolate fine;
  **distances, dot products, falloff do not** — compute those in the fragment shader from
  the interpolated position/normal.
- **Re-normalize interpolated normals** in the fragment shader; interpolation shortens them.
- Transforming normals by the MV matrix is only valid for rotation + translation +
  **uniform** scale. With non-uniform scale, upload a normal matrix
  (inverse-transpose of the upper 3×3 of MV).
- Per-vertex (Gouraud) lighting is cheaper but shows triangle seams and misses highlights
  on large triangles. Per-fragment lighting fixes this at higher fragment cost. Use
  per-vertex for soft/large-scale surfaces (terrain), per-fragment where the light is close
  to geometry.
- Watch the alpha channel: `gl_FragColor = color * diffuse;` scales alpha too. Multiply
  only `.rgb` if blending is enabled and you don't want light to change opacity.
- Branches (`if`) in shaders are allowed but cost parallelism; keep them cheap
  (e.g. `gl_FrontFacing` for two-sided lighting).

---

## 4. Vertex data

### Client-side direct buffers
```java
FloatBuffer fb = ByteBuffer.allocateDirect(data.length * 4)
        .order(ByteOrder.nativeOrder())
        .asFloatBuffer();
fb.put(data).position(0);
```
- Native byte order is mandatory; Java's default is big-endian.
- `buffer.position(n)` is Java's stand-in for pointer arithmetic — set it before each
  `glVertexAttribPointer` call when using client-side packed buffers.
- After uploading to a VBO, drop the Java `float[]` and the client buffer.
- Avoid re-creating direct buffers per frame. Allocate once, reuse.

### Separate vs. interleaved (packed)
- **Interleaved** (`X,Y,Z, NX,NY,NZ, S,T, ...`): better GPU cache locality; preferred for
  static meshes. Keep attributes 4-byte aligned.
- **Separate buffers**: easier to update one attribute dynamically.

### Stride/offset math (bytes!)
```java
final int BYTES_PER_FLOAT = 4;
final int STRIDE = (POS + NORMAL + UV) * BYTES_PER_FLOAT;   // e.g. (3+3+2)*4 = 32
// position at offset 0, normal at POS*4, uv at (POS+NORMAL)*4
```

### Vertex Buffer Objects (VBOs)
Upload once, draw many times — avoids copying from client memory every frame.

```java
int[] vbo = new int[1];
GLES20.glGenBuffers(1, vbo, 0);
GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, vbo[0]);
GLES20.glBufferData(GLES20.GL_ARRAY_BUFFER, fb.capacity() * 4, fb, GLES20.GL_STATIC_DRAW);
GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, 0);   // unbind when done

// draw
GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, vbo[0]);
GLES20.glEnableVertexAttribArray(aPos);
GLES20.glVertexAttribPointer(aPos, 3, GLES20.GL_FLOAT, false, STRIDE, 0);           // offset, not buffer
GLES20.glVertexAttribPointer(aNormal, 3, GLES20.GL_FLOAT, false, STRIDE, 3 * 4);
// ... glDrawArrays / glDrawElements
GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, 0);
```
- With a VBO bound, the last arg of `glVertexAttribPointer` is a **byte offset** (int).
  With no VBO bound, it is a client `Buffer`. Mixing them up is a classic bug.
- Usage hints: `GL_STATIC_DRAW` for data that never changes; `GL_DYNAMIC_DRAW` /
  `GL_STREAM_DRAW` + `glBufferSubData` for data updated frequently.
- Unbind (`glBindBuffer(..., 0)`) after drawing from VBOs if any later draw uses
  client-side arrays — a still-bound VBO makes client pointers be read as offsets.
- Free with `glDeleteBuffers` when no longer needed (not needed after context loss — the
  handles are already gone).
- **Bad VBO data/offsets can crash the GPU driver natively** (sometimes the whole device)
  with no Java exception. Validate counts, offsets, and sizes before drawing.

> Dated note: the site's use of libgdx JNI bindings was a workaround for broken
> `GLES20` VBO bindings on Android 2.2 (Froyo). It is unnecessary on any device you will
> target today — use `GLES20` directly.

### Index Buffer Objects (IBOs)
Store each unique vertex once and reference it by index. Big win for meshes that share
vertices (grids, height maps); little or none when vertices don't repeat (e.g. hard-edged
meshes needing per-face normals), since indexing adds an extra fetch.

```java
GLES20.glBindBuffer(GLES20.GL_ELEMENT_ARRAY_BUFFER, ibo[0]);
GLES20.glBufferData(GLES20.GL_ELEMENT_ARRAY_BUFFER, sb.capacity() * 2, sb, GLES20.GL_STATIC_DRAW);
...
GLES20.glDrawElements(GLES20.GL_TRIANGLE_STRIP, indexCount, GLES20.GL_UNSIGNED_SHORT, 0);
```
- Index data must be `short[]`/`ShortBuffer` (or bytes). No `int` indices in core ES 2.0.
- Java `short` is signed; indices up to 65,535 are fine when cast and read as unsigned,
  but split meshes larger than that.

### Triangle strips & degenerate triangles
- A strip reuses the previous two vertices per triangle. OpenGL swaps the first two
  vertices of every even triangle so all triangles keep the same winding.
- To draw a whole grid in **one** `glDrawElements` call, join rows with degenerate
  (zero-area) triangles: after a row, **repeat the row's last index and the next row's
  first index** (two duplicates → four degenerate triangles, an even count, so winding is
  preserved). Repeating only one breaks both the geometry and the winding.
- Grid index generation — use the **row width (xLength)** to compute indices. The site's
  sample used `yLength` in places and only worked because the grid was square:

```java
for (int y = 0; y < yLength - 1; y++) {
    if (y > 0) idx[o++] = (short) (y * xLength);                         // degenerate begin
    for (int x = 0; x < xLength; x++) {
        idx[o++] = (short) (y * xLength + x);
        idx[o++] = (short) ((y + 1) * xLength + x);
    }
    if (y < yLength - 2) idx[o++] = (short) ((y + 1) * xLength + (xLength - 1)); // degenerate end
}
```

### Batching
- Start simple (one draw per object with a model matrix). If draw calls become the
  bottleneck, batch: pre-transform many objects into one VBO and draw them in one call,
  grouping by shader/texture.

---

## 5. Textures

### Loading
```java
int[] tex = new int[1];
GLES20.glGenTextures(1, tex, 0);
if (tex[0] == 0) throw new RuntimeException("glGenTextures failed");

BitmapFactory.Options opts = new BitmapFactory.Options();
opts.inScaled = false;                       // stop density-based rescaling
Bitmap bmp = BitmapFactory.decodeResource(res, resId, opts);

GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, tex[0]);
GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR_MIPMAP_NEAREST);
GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR);
GLUtils.texImage2D(GLES20.GL_TEXTURE_2D, 0, bmp, 0);
GLES20.glGenerateMipmap(GLES20.GL_TEXTURE_2D);   // only if a *_MIPMAP_* min filter is used
bmp.recycle();                                    // free native pixel memory now
```

- **Set `inScaled = false`** or Android may resample the image based on screen density
  and which `drawable-*` folder it's in (breaking power-of-two sizes).
- **Recycle the Bitmap** right after upload; its pixels live in native memory and lingering
  bitmaps cause OOMs.
- **Use power-of-two dimensions** (64, 128, 256, 512, 1024; may be non-square like
  256×512). In ES 2.0, NPOT textures only work with `GL_CLAMP_TO_EDGE` wrap and no
  mipmaps; otherwise they sample as **black/white**. If a texture renders black or white,
  check size first.
- Set filters explicitly. The default min filter expects mipmaps; if you use a mipmap min
  filter without generating mipmaps, the texture is incomplete and samples black.
- PNG vs JPG doesn't matter to GL; alpha does matter for blending/shader output.

### Coordinate orientation
GL texture `t` points up; image rows start at the top. Either flip `t` in your UVs
(cheap, what the site does) or flip the image at load. Pick one convention project-wide.

### Binding to samplers
For each texture used in a draw:
1. `glActiveTexture(GL_TEXTURE0 + unit)`
2. `glBindTexture(GL_TEXTURE_2D, handle)`
3. `glUniform1i(samplerLocation, unit)` — **`glUniform1i`, not `glUniform1f`**.

- For a single texture per draw, stay on unit 0 and just rebind between draws.
- Multiple units are for **multitexturing in one draw**. Check `GL_MAX_TEXTURE_IMAGE_UNITS`
  before assuming more than 8.
- Textured and untextured objects → use two programs rather than branching in the shader.

### Filtering choices
| MIN filter | MAG filter | Look | Use for |
|---|---|---|---|
| `GL_NEAREST` | `GL_NEAREST` | Blocky, aliased | Pixel art, no scaling/rotation, max speed |
| `GL_LINEAR` | `GL_LINEAR` | Smooth up close; shimmers when minified | Textures never drawn smaller than native |
| `GL_LINEAR_MIPMAP_NEAREST` | `GL_LINEAR` | Bilinear + mipmaps; slight banding at mip switches | **Default for mobile**, 2D games with scaling |
| `GL_LINEAR_MIPMAP_LINEAR` | `GL_LINEAR` | Trilinear; smoothest; can look over-soft at oblique angles | 3D scenes with depth |

- MAG filter only accepts `GL_NEAREST` / `GL_LINEAR`.
- Mipmaps cost ~33% more memory but often render **faster** when minified (better texture
  cache hits) and remove shimmer.
- Anisotropic filtering (`EXT_texture_filter_anisotropic`) is an optional extension —
  query before use.

---

## 6. Culling, depth, two-sided surfaces

- Enable `GL_DEPTH_TEST` for 3D and `GL_CULL_FACE` for closed meshes. Keep winding
  consistent (default front face = CCW).
- For open surfaces visible from both sides (height maps, planes), disable culling and in
  the fragment shader flip the normal when `!gl_FrontFacing` so the back side lights
  correctly.
- If a camera inside a closed mesh sees nothing, culling is removing the inside faces.

---

## 7. Memory & the native heap

- Direct buffers and Bitmap pixels live outside the Java heap. Large allocate/free churn can
  trigger `OutOfMemoryError` even when the Java heap looks fine (deferred native cleanup,
  fragmentation).
- Mitigations: allocate big buffers once and reuse; free client buffers right after GPU
  upload; recycle bitmaps; generate meshes off the GL thread but upload on it; catch
  `OutOfMemoryError` around large allocations and degrade gracefully.
- Process heap limits are far lower than physical/GPU memory; `android:largeHeap="true"`
  raises them but is a diagnostic aid, not a fix.
- No `GL_OUT_OF_MEMORY` from `glBufferData` does not prove you're safe; test on low-end
  devices.

> Dated note: much of this was written for Dalvik (2012). ART's compacting GC improves
> fragmentation, but the "allocate once, free deliberately" discipline still applies.

---

## 8. Debugging checklist (when nothing / the wrong thing renders)

1. Shader compile/link logs checked and empty of errors?
2. `glGetError()` after suspicious calls (wrap in a debug-only helper).
3. Stride and offsets in **bytes**?
4. Correct attribute locations (and `glBindAttribLocation` before link)?
5. `glEnableVertexAttribArray` called for every used attribute?
6. VBO bound when passing an offset / unbound when passing a client buffer?
7. Index type `GL_UNSIGNED_SHORT` and index count correct?
8. Geometry inside the frustum? (Final clip coords must land in −w..w; check near/far and
   view translation.)
9. `glViewport` set in `onSurfaceChanged`?
10. Texture power-of-two, filters set, mipmaps generated if a mipmap filter is used,
    sampler set with `glUniform1i`?
11. Culling hiding faces (wrong winding, camera inside mesh)?
12. Using `android.opengl.Matrix`?
13. Fragment shader has `precision mediump float;`?
14. Resources recreated after context loss in `onSurfaceCreated`?

Native crash with no stack trace and the activity silently restarting → suspect bad buffer
sizes/offsets/index ranges passed to the driver.

---

## 9. Performance guidance (summary)

- Prefer VBOs (+ IBOs where vertices repeat) for anything drawn more than once.
- Interleave static vertex data; 4-byte align attributes.
- Minimize per-frame allocations, `glGet*Location` lookups, and state changes; sort draws
  by program then texture.
- Precompute on the CPU what is constant per draw (combined MVP); push per-vertex work to
  the vertex shader and keep fragment shaders as light as the visual requires.
- Mipmap anything that gets minified.
- Batch draws once draw-call count is the measured bottleneck — not before.
- A steady 30 fps beats a jittery 60 fps; occasional GC hitches won't show in an average
  FPS counter, so measure frame-time variance too.
- **Measure on real, low-end devices**; emulator GPU behavior is not representative.

---

## 10. Agent workflow for an OpenGL ES task

1. Confirm target: ES 2.0 vs 3.x, Java/Kotlin `GLES20` vs NDK, `GLSurfaceView` vs custom EGL.
2. Scaffold: manifest feature, version check, `setEGLContextClientVersion(2)`, lifecycle
   forwarding.
3. Write a `ShaderHelper` (compile/link/log) and `TextureHelper` (inScaled=false, filters,
   mipmaps, recycle) before scene code.
4. Build meshes as interleaved `float[]` + `short[]` indices → direct buffers → VBO/IBO in
   `onSurfaceCreated`.
5. Cache all locations; compute MVP on CPU; draw in `onDrawFrame` using elapsed time.
6. Run the §8 checklist before reporting done; state which device/emulator it was verified on.

---

### Source lessons
- [Lesson One: Getting Started](https://www.learnopengles.com/android-lesson-one-getting-started/)
- [Lesson Three: Per-Fragment Lighting](https://www.learnopengles.com/android-lesson-three-moving-to-per-fragment-lighting/)
- [Lesson Four: Basic Texturing](https://www.learnopengles.com/android-lesson-four-introducing-basic-texturing/)
- [Lesson Six: Texture Filtering](https://www.learnopengles.com/android-lesson-six-an-introduction-to-texture-filtering/)
- [Lesson Seven: Vertex Buffer Objects](https://www.learnopengles.com/android-lesson-seven-an-introduction-to-vertex-buffer-objects-vbos/)
- [Lesson Eight: Index Buffer Objects](https://www.learnopengles.com/android-lesson-eight-an-introduction-to-index-buffer-objects-ibos/)
- Sample code: https://github.com/learnopengles/Learn-OpenGLES-Tutorials
