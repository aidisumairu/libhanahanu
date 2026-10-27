# libhanahanu

The base shared by Hanatoka Engine (`../hanatoka-engine`, Windows XP-era PC games) and Hanuka Engine
(`../hanuka-engine`, Sega consoles), sibling checkouts of this one; both have it as the `libhanahanu` submodule (and
build against the sibling checkout while their submodule folder is empty). Read [README.md](README.md).

Rules (the user's, as in both engines):

- **Only what both engines can use belongs here** (user, 2026-10-20): core, platform, the dev mode's shell. An engine's
  application, renderer, input mapping or dev viewers stay in the engine; an engine draws its own way through a
  backend extension (README.md).
- **The graphics backends of both engines live here** (user, 2026-10-21: "update libhanahanu to support the 4 because
  on hanatoka there is a plan to add direct x too"): software, opengl-software, opengl, vulkan, d3d11 and d3d12
  (Windows; d3d12 asked for with d3d11, 2026-10-23). An engine's own GPU drawing stays an extension.
- **Before any graphics backend or renderer work, read and follow both of these** (user, 2026-10-23): they are the
  reference for every backend here (software aside) and for the engines' renderers on them (their extensions):
  - [docs/GRAPHICS_BACKENDS.md](docs/GRAPHICS_BACKENDS.md), the **must reference**: "target the latest, floor at the
    minimum" (the version matrix: floors and targets per API; never raise or lower a floor without asking),
    capabilities queried once into a capability struct with tiers (logged at start-up, a force-floor switch to test the
    floor path), the modern path first and the floor's fallback tested, shaders compiled offline (DXBC for Direct3D 11,
    DXIL for Direct3D 12, SPIR-V for Vulkan), debug / validation layers on in Debug builds, the per-API best practices
    and the "do not" list; update it when a version fact turns out wrong or a feature row is added.
  - [docs/gpu_backend_design.md](docs/gpu_backend_design.md): measure first; shaders and pipelines prepared before
    they're needed (never mid-frame) and cached; no needless CPU-GPU waits; explicit lifetimes; creation, caches and
    waits observable; small, measured steps.
  Where the code doesn't follow them yet, the gap is listed in README.md ("Graphics backends: where they stand") until
  it's closed. The dependencies they name are in the repo as the user added them (2026-10-23), extracted in `deps/` (git-ignored):
  `D3D12MemoryAllocator-3.2.0`, `VulkanMemoryAllocator-3.4.0`, `volk-1.4.350`, `microsoft.direct3d.d3d12.1.619.6` (the
  Agility SDK: cmake/HanahanuAgility.cmake, `hanahanu_use_agility(<executable>)`). Other new dependencies need the user's
  yes first.
- **Android work follows [docs/android/](docs/android/)** (user, 2026-10-27): SCREENGUIDE.md (orientation, insets,
  configuration changes, input methods), TOUCHCONTROLSGUIDE.md (the touch router, stick, buttons), and for the OpenGL
  ES / Vulkan paths on Android the GPU guides (OPENGLESGUIDES*.md, ADRENOGPUGUIDE.md, MALIGPUGUIDE.md,
  VULKANGUIDESSAMSUNG.md). The general parts are built here; README.md's "Android" lists where they stand. The engines'
  earlier decisions win over a guide's defaults (Hanatoka: arm64-v8a APKs only, OpenGL ES first).
- `shaders/present_rules.glsl` and `present_rules.hlsl` are the same rules in two languages: change both.
- A change here must keep both engines building: say which engine was checked (Hanatoka is switched over first; Hanuka
  adopts it in its own session).
- Don't commit unless asked; give the commit message at the end of a session (the user commits).
- MIT; credit the user as "aidisumairu".
- Before reporting back: a Debug build without warnings, and the engines' tests passing.
