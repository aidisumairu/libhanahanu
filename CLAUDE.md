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
- **The GPU backends follow [docs/gpu_backend_design.md](docs/gpu_backend_design.md)** (user, 2026-10-23): measure
  first, shaders and pipelines made before they're needed (never while drawing) and cached, no needless CPU-GPU waits,
  explicit lifetimes (nothing freed or reused while a frame in flight can read it), creation and waits observable,
  the APIs' differences kept; small, measured steps.
- `shaders/present_rules.glsl` and `present_rules.hlsl` are the same rules in two languages: change both.
- A change here must keep both engines building: say which engine was checked (Hanatoka is switched over first; Hanuka
  adopts it in its own session).
- Don't commit unless asked; give the commit message at the end of a session (the user commits).
- MIT; credit the user as "aidisumairu".
- Before reporting back: a Debug build without warnings, and the engines' tests passing.
