# libhanahanu

The base shared by **Hanatoka Engine** (native rebuilds of Windows XP-era PC games) and **Hanuka Engine** (Sega
consoles): what both engines need and nothing that belongs to one kind of game. Each engine has it as the `libhanahanu`
git submodule. MIT; by aidisumairu.

## What is in it

| Library | Contents |
|---|---|
| `hanahanu::core` | Integer types (global), logging, asserts, JSON, files, SHA-1, PNG images, the framebuffer, state archives. The C++ standard library only. |
| `hanahanu::platform` | Everything that talks to SDL3: start-up and paths, the window and its presentation (scaling, aspect, filters, screen shaders), input (raw keys, mouse, gamepads), audio output, file and folder dialogs; the graphics backends (`gpu/`: OpenGL 3.3 / OpenGL ES 3.0 and Vulkan 1.1) that present the game's image and draw the dev UI. |
| `hanahanu::dev` | The dev mode's shell: Dear ImGui windows over the game (performance, log, time control); each engine adds its own viewers. |

## What stays in the engines

Their applications (start-up flow, menus, frame timing: a console's fixed rate and pacing, a PC game's variable step),
their renderers (Hanuka's frame description and software backends, Hanatoka's 3D renderer), their input mappings
(Hanuka's pads) and their dev viewers. Something moves here only when both engines can use it.

## An engine's own drawing on a backend

A backend presents an image; an engine that draws its own way (on the GPU) adds an **extension** to each backend:

- `gpu::BackendExtension`: the engine's object on a backend. `Window::setExtensionFactory` makes one for every backend
  that starts (and at once for the current one); the backend destroys it first in its `destroy()`, while its device is
  still there. `GpuBackend::getExtension` finds it.
- The extension reaches the device through the concrete backend: `OpenGlBackend::getGl` (the context's functions),
  `isEs`, and `setGameTexture` (a texture of its own presented as the game's image instead of the uploaded one).
  Vulkan's accessors come when an engine's renderer needs them.
- Textures an engine made on a backend are gone with it: `gpu::getGeneration` changes.

## Dependencies

Fetched at configure time, nothing of them in the repo: SDL3 (pinned release, or `HANAHANU_USE_SYSTEM_SDL3=ON`), Dear
ImGui (docking branch, pinned). The Vulkan SDK's headers (`find_package(Vulkan)`; the API is loaded at run time); with
`HANAHANU_BUILD_SHADERS=ON` its glslangValidator remakes the committed SPIR-V.

## Building on its own

```
cmake --preset msvc
cmake --build --preset msvc-debug
```

The engines build it as part of themselves (`add_subdirectory`).
