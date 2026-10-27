# libhanahanu

The base shared by **Hanatoka Engine** (native rebuilds of Windows XP-era PC games) and **Hanuka Engine** (Sega
consoles): what both engines need and nothing that belongs to one kind of game. Each engine has it as the `libhanahanu`
git submodule. MIT; by aidisumairu.

State (2026-10-25): Hanatoka runs on it (its three AirStrike games: every backend, the dev mode); Hanuka adopts it in
its own session. The gaps against the graphics reference are listed below.

## What is in it

| Library | Contents |
|---|---|
| `hanahanu::core` | Integer types (global), logging, asserts, JSON, files, SHA-1, PNG images, the framebuffer, state archives. The C++ standard library only. |
| `hanahanu::platform` | Everything that talks to SDL3: start-up and paths, the window and its presentation (scaling, aspect, filters, screen shaders), input (raw keys, mouse, gamepads), audio output, file and folder dialogs; the graphics backends (`gpu/`: software (SDL_Renderer), opengl-software and opengl (OpenGL 3.3 / OpenGL ES 3.0), vulkan (Vulkan 1.1), on Windows d3d11 (Direct3D 11) and d3d12 (Direct3D 12); falling back d3d12 -> d3d11 -> opengl and vulkan -> opengl -> opengl-software -> software) that present the game's image and draw the dev UI. |
| `hanahanu::dev` | The dev mode's shell: Dear ImGui windows over the game (performance, log, time control, input, display); each engine adds its own lines to them (`DevContext::mDrawOverlay` / `mDrawPerformance` / `mDrawInput` / `mDrawDisplay`) and its own panels (`addPanel`, `isPanelShown`). |

## What stays in the engines

Their applications (start-up flow, menus, frame timing: a console's fixed rate and pacing, a PC game's variable step),
their renderers (Hanuka's frame description and software backends, Hanatoka's 3D renderer), their input mappings
(Hanuka's pads) and their dev viewers. Something moves here only when both engines can use it.

## An engine's own drawing on a backend

A backend presents an image; an engine that draws its own way (on the GPU) adds an **extension** to each backend:

- `gpu::BackendExtension`: the engine's object on a backend. `Window::setExtensionFactory` asks for one on every
  backend that starts (and at once for the current one); the factory decides by the backend's type (null: none, e.g.
  for software and opengl-software, which present the engine's own image). The backend destroys it first in its
  `destroy()`, while its device is still there. `GpuBackend::getExtension` finds it.
- The extension reaches the device through the concrete backend: `OpenGlBackend::getGl` (the context's functions),
  `isEs`, `startTiming` (its GPU work counted in the GPU time) and `setGameTexture` (a texture of its own presented as
  the game's image instead of the uploaded one); `VulkanBackend`'s "For an engine's extension" part: the functions and
  device, textures (`ensureTexture`, `copyToTexture`, ...), buffers, the pass's command buffer (`beginRecording`,
  `submitAndWait`, `barrier`), `createShaderModule` / `createQuadPipeline`, and `setGameTexture`. Hanuka's frame
  renderer uses both (Hanatoka's 3D renderer the OpenGL and Vulkan ones). `D3d11Backend`: `getDevice`, `getContext`,
  `startTiming`, `setGameTexture` (a shader resource view); `D3d12Backend`: `getDevice`, `getQueue`, `getCommandList`
  (open until `present`), `releaseLater` (freed when the frame is done), `waitForGpu`, `getFrameSlot` / `getFrameNumber` (when an extension's per-frame resources are free again), `setGameTexture`; `D3dCommon.h`'s `createRootSignature` (1.1 where supported) and `setDebugName`.
- Textures an engine made on a backend are gone with it: `gpu::getGeneration` changes.

## Graphics backends: where they stand

The reference is [docs/GRAPHICS_BACKENDS.md](docs/GRAPHICS_BACKENDS.md) (with
[docs/gpu_backend_design.md](docs/gpu_backend_design.md)); this lists what follows it and what doesn't yet (2026-10-26).
Every GPU backend reports `GpuBackend::getCaps()` (`BackendCaps`: tier, API, feature bits), logged at the start;
`HANAHANU_FORCE_FLOOR=1` caps it to the floor. `HANAHANU_D3D_DEBUG` turns the Direct3D debug layers on in a Release build
(they're on in Debug builds); `HANAHANU_WARP=1` puts d3d11 and d3d12 on WARP (Windows' software rasterizer); `HANAHANU_D3D12_GBV=1` adds d3d12's GPU-based validation to its debug layer. Every backend has
debug markers (`GpuBackend::beginMarker` / `endMarker`, `ScopedMarker`) for RenderDoc, PIX and the drivers' tools.

| Backend | Follows | Not yet |
|---|---|---|
| d3d11 | Floor FL 11_0 (11_1 asked first); the highest `ID3D11Device` and DXGI factory; options queried (constant buffer offsets with no-overwrite maps, fences, tearing) into the caps and a tier; the adapter by GPU preference; flip-discard, else flip-sequential; tearing without V-Sync; a frame-latency waitable object (its wait timed: `getCpuWaitMs`); shaders DXBC 5.0 compiled at build time (`cmake/HanahanuHlsl.cmake`); debug layer in Debug builds; object names; markers (`ID3DUserDefinedAnnotation`); WARP (`HANAHANU_WARP`) | HDR, by choice (below) |
| d3d12 | The Agility SDK 1.619.6 (retail; `hanahanu_use_agility` in an engine's executable: the exports, `D3D12\D3D12Core.dll` beside it, the SDK layers in Debug builds; the caps say "Agility SDK 619" or "inbox runtime"); floor FL 11_0 + SM 6.0 (DXIL compiled at build time); the highest `ID3D12Device`; feature level, shader model, root signature 1.1, binding tier, enhanced barriers queried; root signature 1.1 where supported (1.0 at the floor); **enhanced barriers** where supported (`transition`: the states' layouts, sync and access; textures made with their initial layout through D3D12MA's `CreateResource3`), legacy transitions at the floor; **bindless** where supported (SM 6.6 + binding tier 3: an extension's own choice, e.g. Hanatoka's renderer: heap-indexed textures and samplers by root constants), descriptor tables at the floor; two frames in flight on fences, upload rings and releases after their fence; tearing; a frame-latency waitable object; debug layer in Debug builds (its messages logged; the clear-value hint filtered); object names; memory through D3D12MA (`createResource`, for the engines' extensions too); markers (command-list events, as PIX's); WARP (`HANAHANU_WARP`); **DRED** with the debug layer (breadcrumbs and page faults, logged once if the device is removed); **GPU-based validation** with `HANAHANU_D3D12_GBV=1` (a separate run: slow); the memory budget (D3D12MA's, refreshed each present: `getGpuMemory`, the dev mode's Performance window; going over it and back under logged, `isOverBudget` for an extension); the backend's presentation **bindless** where supported (`d3d_present.hlsl`'s Shader Model 6.6 variant: the textures by heap index in the root constants), a descriptor table at the floor | HDR, by choice (below); ImGui's DX12 backend binds by descriptor table (its own) |
| vulkan | Two frames in flight on a **timeline semaphore** (1.2 core; fences at the floor); SPIR-V committed (built offline); the instance at 1.3, the version used the lower of it and the device's; features through `vkGetPhysicalDeviceFeatures2` (1.2 / 1.3 chains) into the caps and a tier (logged); only what's used enabled: **dynamic rendering** (core on 1.3, `VK_KHR_dynamic_rendering` on 1.2; optional entry points by core name or alias) for the backend's present pass and ImGui's Vulkan backend (the swapchain image's barriers its own) and an extension's drawing (Hanatoka's renderer; render passes at the floor); memory through **VMA** 3.4.0 (`getAllocator`, `cmake/HanahanuVma.cmake`); `VkPipelineCache` functions for an extension (Hanatoka's renderer persists one); **synchronization2** (1.3 core, `VK_KHR_synchronization2` on 1.2: `pipelineBarrier` and `vkQueueSubmit2`; the legacy calls at the floor); markers (`VK_EXT_debug_utils` labels where the loader has it); **`VK_EXT_memory_budget`** where the device has it (VMA's budget the OS's, refreshed each present: `getGpuMemory`, the dev mode's Performance window; going over it and back under logged, `isOverBudget`) | HDR, by choice (below); volk (the run-time table `VulkanFunctions` does its job: docs/GRAPHICS_BACKENDS.md 6.1 "volk or similar"); validation is the environment's (`VK_INSTANCE_LAYERS`), not turned on by Debug builds |
| opengl, opengl-software | The highest core context first (4.6, 4.5, 4.3, 4.1, then the 3.3 floor; 3.3 only when forced) / ES 3.0; the version, context flags and extensions queried into the caps (logged); a debug context in Debug builds (`HANAHANU_GL_DEBUG` in Release) with the `KHR_debug` callback logging its messages; markers (debug groups); buffer storage (4.4 / `ARB_buffer_storage`: persistent mapping with sync objects) and immutable textures (4.2 / `ARB_texture_storage`, ES 3.0) queried for an extension (Hanatoka's renderer: a persistently mapped ring, `glTexStorage2D`, sampler objects; tier Mid); **DSA** (4.5 / `ARB_direct_state_access`: the backend's textures made with immutable storage, written and bound without binding to edit) and **SPIR-V** (4.6 / `ARB_gl_spirv`: the presentation from `opengl_quad.vert` / `opengl_present.frag`, committed like vulkan's, GLSL if the driver refuses it): tier Modern with both; bind-to-edit and GLSL 3.30 at the floor | GPU-driven draws (nothing needs them); an extension's own drawing keeps its ways (Hanatoka's renderer: bind-to-edit) |

Also: ImGui's DX11 / DX12 backends (the dev UI only) compile their own shaders at run time with D3DCompile.

**HDR, by choice** (docs/GRAPHICS_BACKENDS.md 4.2): no backend asks for an HDR swap chain. The engines' images are 8-bit
SDR, and Windows composes an SDR swap chain on an HDR display itself; an HDR one would only add a paper-white mapping to
get the same picture. Worth it once an engine draws in HDR.

## Android: where it stands

The reference is [docs/android/](docs/android/) (user, 2026-10-27). Built (2026-10-27; general, so Hanuka can use it;
compiled for Android, not yet run on a device):

- `Window`: landscape and reverse landscape only (`SDL_HINT_ORIENTATIONS` at default priority), `getSafeArea()` (cutouts,
  gesture bars; SDL's immersive fullscreen draws into the cutouts), `setFrameRate()` (the surface's frame rate, API 30+,
  so a 120 / 144 Hz phone leaves 60; re-applied on a new surface).
- `Input`: `hasMouse` / `hasKeyboard` (physical) / `hasTouchscreen`, re-read each second (Android: `InputDevice` by JNI).
- `Touch.h`: `TouchControls` (a finger owns its control until it lifts, all released on cancel / focus loss /
  background; a fixed stick with a radius clamp and a rescaled dead zone; buttons with a hit area past the art, held
  while drifting) and `touchUnit` (the short edge's fraction, at least 48 dp). SDL's finger events: Windows and Linux
  touchscreens too (the Steam Deck's), the mouse's and pen's fingers ignored. The engines draw the controls and turn
  SDL's touch-to-mouse events off once they read fingers.

**The OpenGL ES path against the GPU guides** (checked 2026-10-27; OPENGLESGUIDES, the NVIDIA, Samsung, Adreno and Mali
guides). Follows: an ES 3.0 context (the driver gives its highest compatible one), version and extensions queried;
KHR_debug where present (core in ES 3.2, else its KHR-suffixed functions), the debug context in Debug builds; timer
queries only with `EXT_disjoint_timer_query` (its EXT functions; a disjoint frame's result dropped): ES 3.0 has no
`GL_TIME_ELAPSED`, and `eglGetProcAddress` may return a pointer for a function the driver lacks, so the ES-only paths
go by the extension list; shaders compiled and linked once at start with their logs; the default framebuffer
colour-only, cleared whole at the start of the present pass; immutable textures (`glTexStorage2D`, ES 3.0 core);
16-bit indices; `glInvalidateFramebuffer` (`GlFunctions`, optional) for an extension's attachments it won't need
(Hanatoka's renderer drops its depth at each frame's end); `glReadPixels` only for a screenshot.

Gaps, left on purpose for now (to revisit if a device shows a cost):

- **Persistent mapping only with `EXT_buffer_storage`** (read since 2026-10-27: `glBufferStorageEXT`, base-vertex draws
  core in ES 3.2 or by EXT / OES; tier mid): without it an extension re-specifies its buffers per draw (`glBufferData`).
  On an Adreno 840 that per-draw path cost Hanatoka's renderer 22 ms of CPU a frame in a heavy scene; the ring, 2 ms.
- **Precision**: the shaders are `highp` throughout (correct first; the guides want `mediump` for colours).
- **No program binary cache** (`glGetProgramBinary`): a handful of programs, linked once at start.
- **No `KHR_no_error`** in Release builds.
- An extension's shader that needs `discard` (Hanatoka's alpha test, the originals' blending) disables LRZ / early-Z
  on those draws: the games' look needs it.
- Vulkan is the guides' first choice on Adreno; Hanatoka's Android default is OpenGL ES (its choice).

**Vulkan pre-rotation** (2026-10-28, seen right on an Adreno 840): `preTransform = currentTransform`, the swapchain the
panel's way round, and the backend draws turned: the present quad (its uv by the push constants' rotation, the CRT
mask's column the window's x), ImGui's draw lists (turned before the ImGui backend draws them), `readOutput` turned back.
A turn of the phone (90 ↔ 270) comes as `VK_SUBOPTIMAL_KHR`, which remakes the swapchain.

## Dependencies

Fetched at configure time, nothing of them in the repo: SDL3 (pinned release, or `HANAHANU_USE_SYSTEM_SDL3=ON`), Dear
ImGui (docking branch, pinned). The Vulkan SDK's headers (`find_package(Vulkan)`; the API is loaded at run time); with
`HANAHANU_BUILD_SHADERS=ON` its glslangValidator remakes the committed SPIR-V. On Windows the system's Direct3D 11 / 12 and
DXGI, and the Windows SDK's FXC and DXC at build time (`cmake/HanahanuHlsl.cmake`: the Direct3D backends' HLSL to DXBC
and DXIL; also used by the engines for their renderers' shaders).

In `deps/`, as extracted releases (added by the user, 2026-10-23; the folder is git-ignored: a fresh clone needs them added): the DirectX 12 Agility SDK 1.619.6
(`deps/microsoft.direct3d.d3d12.1.619.6`, Microsoft's license; `cmake/HanahanuAgility.cmake`: its headers ahead of the
Windows SDK's, `hanahanu_use_agility(<executable>)` for the exports and the runtime copied into `D3D12\` after each
build; an executable with the exports must ship that folder, or Direct3D 12 doesn't start and the backend falls back),
D3D12MemoryAllocator 3.2.0 (MIT; `cmake/HanahanuD3d12Ma.cmake`: `hanahanu::d3d12ma`, used by the d3d12 backend), VulkanMemoryAllocator 3.4.0 (MIT; `cmake/HanahanuVma.cmake`: `hanahanu::vma`, used by the vulkan backend) and volk 1.4.350 (MIT; not used: `VulkanFunctions` loads the API).

## Building on its own

```
cmake --preset msvc
cmake --build --preset msvc-debug
```

The engines build it as part of themselves (`add_subdirectory`).

## Credits and licenses

libhanahanu is by **aidisumairu** (MIT, [LICENSE](LICENSE)). It builds on (none of it in this repo; an engine's
packages ship their notices):

| Library | Version | Used for | License |
|---|---|---|---|
| [SDL3](https://libsdl.org) | 3.4.18 | the platform layer: window, input, gamepads, audio, dialogs | zlib (Sam Lantinga and contributors) |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.92.9b (docking) | the dev mode's windows | MIT (Omar Cornut) |
| [Vulkan headers](https://github.com/KhronosGroup/Vulkan-Headers) | Vulkan SDK 1.4 | the vulkan backend (the API loaded at run time) | Apache-2.0 or MIT (The Khronos Group) |
| [VulkanMemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | 3.4.0 | the vulkan backend's memory | MIT (Advanced Micro Devices) |
| [D3D12MemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator) | 3.2.0 | the d3d12 backend's memory | MIT (Advanced Micro Devices) |
| [DirectX 12 Agility SDK](https://devblogs.microsoft.com/directx/directx12agility/) | 1.619.6 | the d3d12 backend's runtime (`D3D12\` beside the executable) | Microsoft's DirectX SDK license |
| [volk](https://github.com/zeux/volk) | 1.4.350 | in `deps/`, not used yet | MIT (Arseny Kapoulkine) |

Build tools: the Windows SDK's FXC and DXC, the Vulkan SDK's glslangValidator (with `HANAHANU_BUILD_SHADERS=ON`). The
PNG writer and SHA-1 in `hanahanu::core` are its own.
