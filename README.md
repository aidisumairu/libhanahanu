# libhanahanu

The base shared by **Hanatoka Engine** (native rebuilds of Windows XP-era PC games) and **Hanuka Engine** (Sega
consoles): what both engines need and nothing that belongs to one kind of game. Each engine has it as the `libhanahanu`
git submodule. MIT; by aidisumairu.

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
[docs/gpu_backend_design.md](docs/gpu_backend_design.md)); this lists what follows it and what doesn't yet (2026-10-23).
Every GPU backend reports `GpuBackend::getCaps()` (`BackendCaps`: tier, API, feature bits), logged at the start;
`HANAHANU_FORCE_FLOOR=1` caps it to the floor. `HANAHANU_D3D_DEBUG` turns the Direct3D debug layers on in a Release build
(they're on in Debug builds).

| Backend | Follows | Not yet |
|---|---|---|
| d3d11 | Floor FL 11_0 (11_1 asked first); the highest `ID3D11Device` and DXGI factory; options queried (constant buffer offsets with no-overwrite maps, fences, tearing) into the caps and a tier; the adapter by GPU preference; flip-discard, else flip-sequential; tearing without V-Sync; a frame-latency waitable object (its wait timed: `getCpuWaitMs`); shaders DXBC 5.0 compiled at build time (`cmake/HanahanuHlsl.cmake`); debug layer in Debug builds; object names | PIX / RenderDoc markers; HDR; a WARP run |
| d3d12 | The Agility SDK 1.619.6 (retail; `hanahanu_use_agility` in an engine's executable: the exports, `D3D12\D3D12Core.dll` beside it, the SDK layers in Debug builds; the caps say "Agility SDK 619" or "inbox runtime"); floor FL 11_0 + SM 6.0 (DXIL compiled at build time); the highest `ID3D12Device`; feature level, shader model, root signature 1.1, binding tier, enhanced barriers queried; root signature 1.1 where supported (1.0 at the floor); two frames in flight on fences, upload rings and releases after their fence; tearing; a frame-latency waitable object; debug layer in Debug builds (its messages logged; the clear-value hint filtered); object names; memory through D3D12MA (`createResource`, for the engines' extensions too) | **The modern paths** (enhanced barriers, bindless SM 6.6): the code runs the floor's (legacy barriers, descriptor tables) on every tier; DRED; PIX markers; GPU-based validation; a WARP run |
| vulkan | Two frames in flight on fences; SPIR-V committed (built offline) | **No caps queried** (reports "not queried yet"); 1.1 / 1.2 / 1.4 feature chains; dynamic rendering, synchronization2, timeline semaphores (render passes and binary sync now); `VkPipelineCache` persisted for the backend's own pipeline (an extension can keep one: the table has the vkPipelineCache functions); VMA and volk (in the repo, not used yet: VulkanFunctions and findMemoryType now); validation in Debug builds by default (the layer is used through the environment now) |
| opengl, opengl-software | 3.3 core / ES 3.0 (the floor) | **No caps queried**; the 4.6 target paths (DSA, immutable storage, `KHR_debug` callback, SPIR-V); shaders compiled at run time (GLSL: the floor's way) |

Also: ImGui's DX11 / DX12 backends (the dev UI only) compile their own shaders at run time with D3DCompile.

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
D3D12MemoryAllocator 3.2.0 (MIT; `cmake/HanahanuD3d12Ma.cmake`: `hanahanu::d3d12ma`, used by the d3d12 backend), VulkanMemoryAllocator 3.4.0 and volk 1.4.350 (MIT; not built yet).

## Building on its own

```
cmake --preset msvc
cmake --build --preset msvc-debug
```

The engines build it as part of themselves (`add_subdirectory`).
