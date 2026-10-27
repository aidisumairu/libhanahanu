# SCREENGUIDE.md — Screens, Form Factors & Input Models for Android Games (Agent Guide)

Rules for agents building or reviewing an Android game (native/NDK, Java/Kotlin, or a custom
engine) that must run on **phones, tablets, foldables, ChromeOS and Android TV**, survive
**resizes, rotations and fold/unfold**, and adapt to **touch, keyboard, mouse, touchpad and
controllers**. Distilled and rewritten from Android Developers' *Develop games for all screens*:
https://developer.android.com/games/develop/all-screens

Sections marked **[Added]** are not in that page; they're standard Android practice included
because a game needs them and the source doesn't cover them. Companion guide for on-screen
controls: `TOUCHCONTROLSGUIDE.md`. GPU guides: `OPENGLESGUIDES*.md`, `VULKANGUIDESSAMSUNG.md`,
`ADRENOGPUGUIDE.md`, `MALIGPUGUIDE.md`.

---

## 0. TL;DR — rules an agent must apply by default

1. **Handle configuration changes yourself.** Declare
   `android:configChanges="screenSize|smallestScreenSize|screenLayout|orientation|keyboard|keyboardHidden"`
   on the game activity and react in `onConfigurationChanged()` instead of letting the activity
   (and your GL/Vulkan context, scene and assets) be destroyed and rebuilt.
2. **Never assume a fixed resolution, aspect ratio or density.** Size can change mid-session
   (fold/unfold, window resize, multi-window, ChromeOS freeform).
3. **Never assume rotation `0` = portrait.** It's relative to the device's natural orientation.
4. **Support wide aspect ratios** (≥ 21:9 on folded foldables): target API 26+, be resizable, or
   at minimum declare `android.max_aspect` so you're letterboxed instead of broken.
5. **Detect input *methods*, not devices**, at startup and after every config change; input
   availability can change at any moment.
6. **Every action must be reachable without touch** (keyboard, and ideally controller) — it's an
   accessibility requirement, not an extra.
7. **Ship an Android App Bundle**, include **x86_64** (and arm64) native libs, and **prefer Vulkan**
   where available.
8. **Test** resize, rotate, minimize/maximize, input hot-plug and multi-resume on real devices and
   emulators (foldable, ChromeOS, tablet).

---

## 1. Know the range of experiences

Design for all of:

| Dimension | Variants |
|---|---|
| Form factors | Phones, tablets, foldables (size changes during a session), ChromeOS (Android container, windowed by default), Android TV, multi-window / display-extension setups |
| Input | Touchscreen, mouse, touchpad, keyboard, game controller |
| Hardware | Rear camera, GPS, network etc. may be **absent** — degrade gracefully, don't crash or block |

---

## 2. Configuration changes (the most important rule)

**Default behaviour:** on a screen size, orientation or input change Android **destroys and
recreates** the activity. State can be saved with `onSaveInstanceState()` /
`onRestoreInstanceState()`, but every service and resource reloads. A normal session has several
such changes, so games should not rely on this.

**Do this instead:**

```xml
<activity
    android:name=".GameActivity"
    android:configChanges="screenSize|smallestScreenSize|screenLayout|orientation|keyboard|keyboardHidden|density|uiMode" />
```

> The source example lists `screenSize|orientation|keyboard|keyboardHidden`.
> **[Added]** `smallestScreenSize` and `screenLayout` are also needed so multi-window/fold changes
> don't restart the activity (Android sends them together with `screenSize`). Add `density` and
> `uiMode` only if your code handles density and dark/TV mode changes itself.

Then the system calls `onConfigurationChanged()` and the activity keeps running:

```kotlin
override fun onConfigurationChanged(newConfig: Configuration) {
    super.onConfigurationChanged(newConfig)
    val density = resources.displayMetrics.density
    val widthPx  = (newConfig.screenWidthDp  * density).toInt()
    val heightPx = (newConfig.screenHeightDp * density).toInt()
    val orientation = newConfig.orientation           // ORIENTATION_PORTRAIT / ORIENTATION_LANDSCAPE
    val rotation = display?.rotation                  // ROTATION_0/90/180/270 (API 30+)
    // 1. Recompute render resolution / viewport / projection and UI scale.
    // 2. Re-layout HUD and touch controls (see TOUCHCONTROLSGUIDE.md).
    // 3. Re-detect input methods (§5).
}
```

- The source uses `windowManager.defaultDisplay.rotation`; **[Added]** that is deprecated —
  use `context.display` (API 30+) or `WindowManager` / Jetpack `WindowMetricsCalculator`.
- **Rotation caution:** `ROTATION_0` is the device's natural orientation — portrait on most phones,
  landscape on many tablets/ChromeOS devices. Derive "portrait vs landscape" from width/height or
  `Configuration.orientation`, never from the rotation value alone.
- **Foldables:** folding/unfolding changes size and possibly density **even in fullscreen**.
- For performance you can sometimes **scale the UI along one dimension only** instead of a full
  re-layout.
- **[Added]** Size the swapchain / `GLSurfaceView` from the new surface size reported by
  `surfaceChanged` / `onSurfaceChanged` (or `ANativeWindow_getWidth/Height`), and recreate the
  Vulkan swapchain on `VK_ERROR_OUT_OF_DATE_KHR` / `VK_SUBOPTIMAL_KHR`.

---

## 3. Screen qualities

### Fullscreen
- On ChromeOS and large screens apps are windowed and resizable by default.
- Always-fullscreen games may set `android:resizeableActivity="false"` (API 24+). This also blocks
  size-based config changes, so the source recommends it **only as a temporary testing fix** unless
  the game truly must be fullscreen.
- **[Added]** Note that recent Android versions (large screens, API 36+) can ignore
  `resizeableActivity="false"` and orientation locks on large displays — code must cope with
  resizing regardless.

### Orientation lock
If gameplay depends on sensors in a given orientation (tilt controls), set e.g.
`android:screenOrientation="landscape"` (or `sensorLandscape` to allow both landscape directions)
to avoid unexpected flips.

### Aspect ratio
Foldables support ~**21:9** when folded. Do at least one of:
1. **Target Android 8.0 (API 26)+** (wide ratios allowed by default), or
2. **Be resizable** (`android:resizeableActivity="true"`, API 24+) and lay out dynamically, or
3. **Cap the ratio** — wider screens get letterboxed:

```xml
<application>
    <meta-data android:name="android.max_aspect" android:value="2.4" />
</application>
```

Best: support any ratio — extend the visible world/field of view (or add side decoration) rather
than stretching, and anchor HUD to edges (§6).

### Multiple visible activities (split-screen, PiP, large displays)
- Android 9 (API 28)+ can keep all visible top activities **resumed** — requires opt-in from the
  game *and* the OEM:

```xml
<application>
    <meta-data android:name="android.allow_multiple_resumed_activities" android:value="true" />
</application>
```

- Without both opt-ins only the last-touched activity is resumed; others are paused. Verify on
  several devices.
- **[Added]** Don't pause the game loop/audio merely on focus loss when still visible; pause on
  `onPause`/`onStop` as appropriate and respect `onTopResumedActivityChanged`.

---

## 4. Build & architecture

- **Android App Bundle (AAB)**, not individual APKs: one artifact covering densities and ABIs
  (base APK ≤ **150 MB**; the bundle as a whole can be many GB via asset packs).
- **Include x86 (x86_64) native libraries** so ChromeOS/emulator x86 devices don't translate ARM
  code. **[Added]** Always ship `arm64-v8a`; Play requires 64-bit.
- **Prefer Vulkan** for graphics where supported (fall back to GLES).

---

## 5. Input models

Handle `keyboard` and `keyboardHidden` in `configChanges`. Then:

- **Detect input methods, not specific devices.**
- Include **`keyboardHidden`** — catches keyboards attached but unusable (e.g. folded back).
- Call `InputManager.getInputDeviceIds()` **at startup and after every config change**; inspect each
  `InputDevice`'s sources (`SOURCE_TOUCHSCREEN`, `SOURCE_KEYBOARD`, `SOURCE_MOUSE`,
  `SOURCE_TOUCHPAD`, `SOURCE_GAMEPAD`, `SOURCE_JOYSTICK`). **[Added]** Register an
  `InputManager.InputDeviceListener` for hot-plug.
- Input can change any time (keyboard removed, controller connected mid-game) — switch prompts and
  on-screen controls live.

| Input | Best suited to |
|---|---|
| Keyboard / controller | Rapid button sequences |
| Touchscreen / touchpad | Complex gestures |
| Mouse | High-precision pointing |

### Keyboard
- WASD **and** arrow keys for movement; a dedicated key per important action/skill; allow
  **rebinding**.
- Full menu navigation by keyboard; **Esc** = pause / open menu.
- Required even for touch- or mouse-first games (accessibility).

### Game controller
Support it (see https://developer.android.com/games/sdk/game-controller): **[Added]** map via
`KeyEvent.KEYCODE_BUTTON_*` and `MotionEvent` axes (`AXIS_X/Y/Z/RZ`, `AXIS_HAT_X/Y`, triggers),
apply a dead zone (`InputDevice.MotionRange.flat`), and show controller glyphs when one is active.

### Mouse / touchpad
- **Pointer capture** (Android 8.0 / API 26+, `View.requestPointerCapture()`) routes all mouse
  movement to the game — e.g. for camera look. **Release it** (`releasePointerCapture()`) when not
  needed (menus, pause) so the player gets the normal cursor back.
- Use `MotionEvent.getX()/getY()` for precise coordinates.

### Touch
Track pointers and multi-touch gestures correctly — see `TOUCHCONTROLSGUIDE.md`.
**[Added]** Hide on-screen touch controls when a controller or keyboard is the active input, and
show them again on the next touch.

---

## 6. Layout rules for game UI **[Added]**

- Compute everything from the **current** surface size; keep a resolution-independent UI unit
  (e.g. fraction of the short edge, or dp × UI-scale setting).
- Anchor HUD and controls to edges/corners with margins; never hard-code pixel positions.
- Respect **display cutouts and system bars**: use `WindowInsetsCompat` (`displayCutout()`,
  `systemBars()`, `systemGestures()`), set
  `layoutInDisplayCutoutMode = LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES` if you draw into the
  cutout area, and keep interactive elements out of cutout and system-gesture regions.
- Go immersive with `WindowInsetsControllerCompat.hide(systemBars())` and
  `BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE`.
- Render resolution can differ from window resolution; upscale (see GPU guides) rather than
  rendering at full panel resolution on huge tablets.

---

## 7. Testing

Add to the test plan:
- [ ] Minimize and maximize the window (skip if always fullscreen)
- [ ] Resize the window / change screen size (ChromeOS freeform, multi-window, fold ↔ unfold)
- [ ] Rotate (skip if orientation is locked)
- [ ] Connect/disconnect keyboard, mouse, controller mid-game
- [ ] Multi-resume (split-screen with another app), if supported
- [ ] **[Added]** Extreme ratios (21:9 folded, 4:3 tablet, square-ish inner foldable screens),
      cutouts, and gesture navigation

Tools: Android Emulator (foldable and ChromeOS images), Firebase Test Lab, system tracing
(Perfetto), ChromeOS Performance Analyzer (ChromeOS M75+). Update QA to cover a wider range of
player setups.

---

## 8. Review checklist

- [ ] `configChanges` covers screen size, smallest size, layout, orientation, keyboard, keyboardHidden
- [ ] `onConfigurationChanged` rebuilds viewport/projection, UI layout and input mode — no activity restart, no asset reload
- [ ] Graphics surface/swapchain resized correctly; no stretched or cropped output
- [ ] Orientation derived from size/`Configuration`, not raw rotation
- [ ] Works at 21:9 and 4:3 (or letterboxes via `android.max_aspect`)
- [ ] `resizeableActivity="false"` only if truly required
- [ ] Multi-resume opt-in considered; game loop paused only when appropriate
- [ ] Input methods detected at start, on config change and on hot-plug; prompts switch live
- [ ] Full keyboard support incl. menus and Esc; rebinding available
- [ ] Controller support with dead zones and glyphs
- [ ] Pointer capture requested only when needed and released after
- [ ] Missing hardware (camera, GPS, network) handled gracefully
- [ ] AAB with arm64 + x86_64; Vulkan path with GLES fallback
- [ ] HUD anchored, insets/cutouts respected
- [ ] Test-plan items above executed on device + emulator

### Source and related docs
- Develop games for all screens: https://developer.android.com/games/develop/all-screens
- Handling configuration changes: https://developer.android.com/guide/topics/resources/runtime-changes
- `<activity>` attributes (`configChanges`, `resizeableActivity`, `screenOrientation`): https://developer.android.com/guide/topics/manifest/activity-element
- Multi-window support: https://developer.android.com/guide/topics/ui/multi-window
- Supporting different screen sizes: https://developer.android.com/training/multiscreen/screensizes
- Game controllers: https://developer.android.com/games/sdk/game-controller
- Touch & multi-touch: https://developer.android.com/training/gestures/movement , https://developer.android.com/training/gestures/multi
