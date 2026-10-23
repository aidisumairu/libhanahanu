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
  (open until `present`), `releaseLater` (freed when the frame is done), `waitForGpu`, `setGameTexture`.
- Textures an engine made on a backend are gone with it: `gpu::getGeneration` changes.

## Dependencies

Fetched at configure time, nothing of them in the repo: SDL3 (pinned release, or `HANAHANU_USE_SYSTEM_SDL3=ON`), Dear
ImGui (docking branch, pinned). The Vulkan SDK's headers (`find_package(Vulkan)`; the API is loaded at run time); with
`HANAHANU_BUILD_SHADERS=ON` its glslangValidator remakes the committed SPIR-V. On Windows the system's Direct3D 11 / 12,
DXGI and D3DCompiler (the Direct3D backends compile their HLSL, `shaders/present_rules.hlsl`, when they start: ~50 ms,
logged). `HANAHANU_D3D_DEBUG` set in the environment turns on the Direct3D debug layer (Windows' Graphics Tools) and
logs its messages.

## Building on its own

```
cmake --preset msvc
cmake --build --preset msvc-debug
```

The engines build it as part of themselves (`add_subdirectory`).
