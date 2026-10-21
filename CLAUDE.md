# libhanahanu

The base shared by Hanatoka Engine (`../hanatoka-engine`, Windows XP-era PC games) and Hanuka Engine
(`../hanuka-engine`, Sega consoles), sibling checkouts of this one; both have it as the `libhanahanu` submodule (and
build against the sibling checkout while their submodule folder is empty). Read [README.md](README.md).

Rules (the user's, as in both engines):

- **Only what both engines can use belongs here** (user, 2026-10-20): core, platform, the dev mode's shell. An engine's
  application, renderer, input mapping or dev viewers stay in the engine; an engine draws its own way through a
  backend extension (README.md).
- **The graphics backends of both engines live here** (user, 2026-10-21: "update libhanahanu to support the 4 because
  on hanatoka there is a plan to add direct x too"): software, opengl-software, opengl, vulkan; a later Direct3D
  backend (Hanatoka's plan) goes here too. An engine's own GPU drawing stays an extension.
- A change here must keep both engines building: say which engine was checked (Hanatoka is switched over first; Hanuka
  adopts it in its own session).
- Don't commit unless asked; give the commit message at the end of a session (the user commits).
- MIT; credit the user as "aidisumairu".
- Before reporting back: a Debug build without warnings, and the engines' tests passing.
