# TOUCHCONTROLSGUIDE.md — On-Screen Touch Controls for Mobile Games (Agent Guide)

Engine-agnostic rules for designing and implementing **virtual joysticks, buttons, gestures and
multitouch** in an Android game. Principles are distilled from InAirSpace's *Godot Touch Controls
for Mobile: A Complete Practical Guide*:
https://inairspace.com/blogs/learn-with-inair/godot-touch-controls-for-mobile-a-complete-practical-guide-1

**This project is not built with Godot.** Godot-specific APIs from the article are translated to
plain Android (`MotionEvent`, Java/Kotlin or NDK `AInputEvent`) and listed as "Godot equivalent"
only for reference. The article gives few numbers; values marked **[Added]** are common Android /
mobile-game defaults supplied to fill the gaps — tune them by playtesting.

Companion guide: `SCREENGUIDE.md` (resizes, rotation, insets, input-method detection).

---

## 0. TL;DR — rules an agent must apply by default

1. **One action layer.** Touch, keyboard and controller all produce the same game actions
   (`move`, `jump`, `attack` …); gameplay never reads raw touches.
2. **Track each finger by pointer ID** and bind it to exactly one control until it lifts.
3. **Forgiving input:** hit areas larger than the art, buttons stay pressed if the thumb drifts
   slightly off, joysticks keep working when the thumb slides past the rim.
4. **Big enough, far enough apart:** ~80–120 px per button at a 1080p reference (≈ 7–11% of the
   short screen edge), **never below 48 dp** **[Added]**, with clear gaps between buttons.
5. **Left thumb = movement, right thumb = actions;** actions on an arc that follows the thumb;
   nothing that needs a corner stretch; nothing over important HUD info.
6. **Every control shows a pressed state**; joysticks show handle position; abilities show
   cooldown.
7. **Layout is relative and re-computed** on every size/orientation change; respect insets.
8. **Input handlers stay cheap** — record state, process it in the game update.
9. **Offer settings:** control size/UI scale, opacity, joystick sensitivity and dead zone,
   left-handed swap.
10. **Playtest on small, medium and large devices** and watch real hands.

---

## 1. Why touch is different

- No tactile feedback → compensate with **visuals** (and **[Added]** optional haptics:
  `View.performHapticFeedback` / `Vibrator` with short `VibrationEffect`s).
- Fingers are imprecise and cover the screen → **accept imperfect taps and drags**; keep critical
  information out from under thumbs.

---

## 2. Architecture: an action layer

```
MotionEvent ──► TouchRouter (pointer → control) ──► Controls (joystick, buttons, gestures)
KeyEvent / gamepad ──────────────────────────────┐            │
                                                  ▼            ▼
                                         ActionState { moveX, moveY, jumpPressed, attackHeld, … }
                                                  │
                                         game update reads ActionState only
```

- Controls write into an `ActionState`; gameplay reads it (`isPressed`, `justPressed`,
  `justReleased`, axis values). This keeps logic shared across inputs and testable.
- Godot equivalent: InputMap actions + `Input.is_action_pressed("jump")`.

---

## 3. Multitouch & pointer handling (Android)

```kotlin
override fun onTouchEvent(e: MotionEvent): Boolean {
    when (e.actionMasked) {
        MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
            val i = e.actionIndex
            router.onDown(e.getPointerId(i), e.getX(i), e.getY(i))   // claim a control
        }
        MotionEvent.ACTION_MOVE -> {
            for (i in 0 until e.pointerCount)                         // MOVE carries ALL pointers
                router.onMove(e.getPointerId(i), e.getX(i), e.getY(i))
        }
        MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
            val i = e.actionIndex
            router.onUp(e.getPointerId(i))                            // release its control
        }
        MotionEvent.ACTION_CANCEL -> router.cancelAll()               // release everything
    }
    return true
}
```

Rules:
- **Use pointer IDs, not indices** — indices shift when other fingers lift.
- On down, the touch claims the control whose hit area contains it (topmost first); that pointer
  **owns** the control until up/cancel, even if it leaves the area.
- **Release a control when its owning pointer ends**; on `ACTION_CANCEL` (or loss of focus /
  `onPause`) release all controls so nothing stays "stuck".
- Touches that hit no control: ignore, or route to gestures/camera (e.g. right-half drag = look).
- **[Added]** For lower latency and smoother joysticks, read historical samples
  (`getHistoricalX/Y`) and consider `View.requestUnbufferedDispatch(e)` for fast-paced games.
- In native code: `AMotionEvent_getAction`, `AMotionEvent_getPointerId`, `AMotionEvent_getX/Y`
  (GameActivity / `android_native_app_glue`).
- Godot equivalent: `InputEventScreenTouch` / `InputEventScreenDrag`, `event.index`; Control
  `mouse_filter` Stop / Pass / Ignore ≈ "consume", "pass through", "ignore" in your router.

---

## 4. Virtual joystick

**Math (per frame from the owning pointer):**

```kotlin
val dx = touchX - centerX; val dy = touchY - centerY
val dist = hypot(dx, dy)
val clamped = min(dist, maxRadius)
var magnitude = clamped / maxRadius                      // 0..1 intensity
if (magnitude < deadZone) magnitude = 0f                 // dead zone [Added]
else magnitude = (magnitude - deadZone) / (1f - deadZone) // rescale so output still reaches 1
val dirX = if (dist > 0) dx / dist else 0f; val dirY = if (dist > 0) dy / dist else 0f
action.moveX = dirX * magnitude; action.moveY = dirY * magnitude
handlePos = center + dir * clamped                       // visual handle stays inside the rim
```

- Clamp to a **maximum radius**, normalize for direction, use length for intensity.
- **Reset** handle and output to zero when the touch ends.
- Allow **sliding to change direction** without lifting; keep tracking past the rim.
- **Fixed vs dynamic:**
  - *Fixed* — always at one spot; predictable, good for precise games.
  - *Dynamic / floating* — base appears where the thumb first lands inside a zone (e.g. the left
    half of the screen); hide when released. Usually more comfortable on varied hand/device sizes.
  - **[Added]** Optional "follow" mode: if the thumb drags beyond the radius, move the base along
    so the player never runs out of stick.
- **[Added] Defaults to start tuning from:** radius ≈ 10–14% of the short screen edge; dead zone
  0.1–0.2 of radius; expose both in settings (the article recommends adjustable sensitivity /
  dead zones).
- **Screen Y points down** — flip Y if your world uses Y-up.

---

## 5. Buttons

- **Size:** ~80–120 px on a 1080p reference (≈ 7–11% of the short screen edge); when unsure, go
  bigger. **[Added]** Never smaller than Android's 48 dp minimum touch target.
- **Hit area ≥ visual area** **[Added]** (e.g. +15–25% padding), and **keep the button held** if the
  owning thumb slides slightly outside.
- **Spacing:** enough that one thumb can't hit two buttons at once (**[Added]** ≥ ~8 dp gap, more
  for primary actions).
- **Placement:** movement left, actions right (for right-handed default); primary action largest
  and closest to the resting thumb; secondary actions on an **arc/diagonal** around it; avoid far
  corners. **[Added]** Offer a mirrored layout for left-handed players.
- **Semantics:** decide per button whether it fires on press (responsive actions like jump/shoot)
  or on release (menus, cancellable choices); support hold (`isHeld`) for charge/sprint.
- Godot equivalent: `Button`, `TextureButton`, `TouchScreenButton` bound to InputMap actions or
  `pressed` signals (prefer actions — easier to test across platforms).

---

## 6. Gestures

| Gesture | Detection (engine-agnostic) | **[Added]** starting thresholds |
|---|---|---|
| Tap vs long press | Time between down and up (and little movement) | Long press ≥ `ViewConfiguration.getLongPressTimeout()` (~400–500 ms) |
| Double tap | Second tap within a short window **and** near the first | ≤ `ViewConfiguration.getDoubleTapTimeout()` (~300 ms), within ~`getScaledDoubleTapSlop()` |
| Swipe | Record start pos/time; on up check distance and duration; direction from the dominant axis | Distance > `getScaledTouchSlop()` × several (≈ 50–100 dp), duration < ~300 ms, or velocity via `VelocityTracker` > `getScaledMinimumFlingVelocity()` |
| Pinch zoom | Ratio of current to initial distance between two pointers; midpoint as focus | Ignore changes under touch slop; or use `ScaleGestureDetector` |

- Movement under **touch slop** still counts as a tap (`ViewConfiguration.getScaledTouchSlop()`).
- Gestures must not steal fingers already owned by a joystick/button.
- Android helpers: `GestureDetector`, `ScaleGestureDetector`, `VelocityTracker`.

---

## 7. Layout & scaling

- Choose a **reference resolution** (e.g. 1280×720 or 1920×1080) and scale UI from the **short
  edge** of the actual surface; never hard-code pixel positions.
- **Anchor** controls to edges/corners with margins; give them **minimum sizes** so they never
  shrink too far on small screens.
- **Re-layout on rotation/resize** (from `onConfigurationChanged` / surface size change — see
  `SCREENGUIDE.md`).
- **[Added]** Keep controls inside the safe area: offset by `WindowInsetsCompat`
  `displayCutout()` and `systemGestures()` insets so bottom-edge swipes and back gestures don't
  conflict; set `systemGestureExclusionRects` only for small essential regions (Android limits
  them to 200 dp of each vertical edge).
- Offer a **UI scale** setting.
- Godot equivalent: stretch mode, anchors, margins, size flags, minimum size.

---

## 8. Feedback & readability

- **Pressed state** on every control (color, scale, opacity change).
- Joystick shows **handle position and direction**.
- **Cooldown overlays** on abilities to prevent spamming.
- **High contrast**, outlines or shadows, optional labels/icons; semi-transparent controls with an
  adjustable opacity setting **[Added]**.
- **[Added]** Short haptic tick on press for key actions (respect a "vibration off" setting).

---

## 9. Performance

- Keep touch callbacks light: update `ActionState` / router state only; do gameplay in the
  fixed/variable update step.
- **[Added]** Touch events arrive on the UI thread; the game usually runs on a render/game thread.
  Pass events through a lock-free queue or double-buffered state; never block either thread.
- Limit per-frame custom drawing; use simple shapes or pre-made textures/atlases for controls
  (one draw call batch for the whole HUD where possible).
- Batch UI state updates in one place instead of scattering them.

---

## 10. Testing

- Devices: **small phone, mid-size phone, large phone/tablet** (plus foldable if supported); use
  remote device labs if hardware is missing.
- Watch how players **grip** the device and where thumbs rest; note mis-taps and reach strain.
- Ask: Did you miss any buttons? Was the joystick responsive? Did any action feel tiring?
- Iterate on placement, size, spacing and sensitivity.
- **[Added]** Automated checks: multiple simultaneous pointers, fingers lifting in different
  orders, `ACTION_CANCEL` mid-press, rotate/resize while a finger is down, switching to a
  controller and back.

---

## 11. Review checklist

- [ ] Gameplay reads an action layer, not raw touches; keyboard/controller drive the same actions
- [ ] Pointers tracked by ID; each control owned by one pointer; released on up/cancel/pause
- [ ] `ACTION_MOVE` iterates all pointers; `POINTER_DOWN/UP` use `actionIndex`
- [ ] Joystick: clamp, normalize, dead zone, reset on release, slide-through, Y flipped if needed
- [ ] Fixed vs dynamic joystick chosen deliberately; dynamic zone defined
- [ ] Buttons ≥ 48 dp (≈ 7–11% of short edge), hit area ≥ art, drift-tolerant, well spaced
- [ ] Movement left / actions right on an arc; left-handed mirror option
- [ ] Gestures use time + distance thresholds (system `ViewConfiguration` values) and don't steal owned pointers
- [ ] Layout relative to surface size, anchored, minimum sizes, re-laid out on config change, inside safe insets
- [ ] Pressed states, joystick handle, cooldown overlays, high contrast
- [ ] Settings: UI scale, opacity, sensitivity, dead zone, haptics
- [ ] Handlers lightweight; thread-safe hand-off to game loop
- [ ] On-screen controls hide when a controller/keyboard is active and return on touch
- [ ] Playtested on three device sizes with real users

### Sources
- InAirSpace, *Godot Touch Controls for Mobile: A Complete Practical Guide*:
  https://inairspace.com/blogs/learn-with-inair/godot-touch-controls-for-mobile-a-complete-practical-guide-1
- Android multi-touch & movement: https://developer.android.com/training/gestures/multi ,
  https://developer.android.com/training/gestures/movement
