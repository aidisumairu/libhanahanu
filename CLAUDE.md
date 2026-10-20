# libhanahanu

The base shared by Hanatoka Engine (`E:\Code\hanatoka-engine`, Windows XP-era PC games) and Hanuka Engine
(`E:\Code\hanuka-engine`, Sega consoles); both have it as the `libhanahanu` submodule. Read [README.md](README.md).

Rules (the user's, as in both engines):

- **Only what both engines can use belongs here** (user, 2026-10-20): core, platform, the dev mode's shell. An engine's
  application, renderer, input mapping or dev viewers stay in the engine; an engine draws its own way through a
  backend extension (README.md).
- A change here must keep both engines building: say which engine was checked (Hanatoka is switched over first; Hanuka
  adopts it in its own session).
- Don't commit unless asked; give the commit message at the end of a session (the user commits).
- MIT; credit the user as "aidisumairu".
- Before reporting back: a Debug build without warnings, and the engines' tests passing.
