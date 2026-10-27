/*
*	On-screen touch controls' input (docs/android/TOUCHCONTROLSGUIDE.md): fingers by id routed to an engine's controls,
*	a fixed virtual stick and buttons; the result is each control's state, which the engine maps to its own actions.
*	Drawing stays in the engine. Everything in window coordinates (the window's size, SDL_GetWindowSize). SDL's finger
*	events on every platform: Android, Windows touchscreens, Linux (X11's XInput2, Wayland; the Steam Deck's screen in
*	its native touchscreen mode); the fingers SDL makes from the mouse or a pen are ignored.
*
*	  int stick = touch.addStick(x, y, radius);   // the layout from touchUnit() inside Window::getSafeArea()
*	  int fire = touch.addButton(x, y, radius);
*	  touch.handleEvent(event, windowWidth, windowHeight);   // every SDL event
*	  touch.getControl(stick).mStickX …; touch.getControl(fire).mHeld …
*	  for (const TouchEvent& e : touch.getFreeEvents()) …   // fingers on no control: the engine's menus
*	  touch.endFrame();                           // after the game read it: the presses (and free events) start over
*
*	A finger owns the control it landed on until it lifts (a button stays held as the thumb drifts off, the stick keeps
*	tracking past its rim); every control is released when the fingers are cancelled, the window loses the focus or the
*	app goes to the background. A finger that lands on no control (or with none enabled) is the frame's free events, in
*	order, for an engine's menus; its input then leaves out the mouse SDL makes from fingers (SDL_HINT_TOUCH_MOUSE_EVENTS
*	can stay on for a dev UI that reads touch as the mouse).
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <vector>

union SDL_Event;


namespace hanahanu::platform
{

	enum class TouchControlKind : uint8	{ Stick, Button };

	// A finger owning no control: down, moved, lifted, or every finger cancelled (focus loss, background; no finger)
	enum class TouchEventKind : uint8	{ Down, Move, Up, Cancel };
	struct TouchEvent
	{
		TouchEventKind mKind = TouchEventKind::Down;
		uint64 mFinger = 0;
		float mX = 0.0f;						// window coordinates
		float mY = 0.0f;
	};

	struct TouchControl
	{
		TouchControlKind mKind = TouchControlKind::Button;
		float mX = 0.0f;						// the centre
		float mY = 0.0f;
		float mRadius = 0.0f;					// a button's art, the stick's travel
		float mHitScale = 1.25f;				// the hit area past the art (a radius × this)
		float mDeadZone = 0.15f;				// the stick's, of its travel; the output rescaled past it
		bool mEnabled = true;					// a disabled control takes no finger (and is released)

		// State
		bool mHeld = false;
		bool mPressed = false;					// since endFrame
		bool mReleased = false;
		float mStickX = 0.0f;					// -1 … 1, y down
		float mStickY = 0.0f;
		float mHandleX = 0.0f;					// the handle's offset from the centre, inside the travel
		float mHandleY = 0.0f;
		uint64 mFinger = 0;						// the owning finger while held
	};

	class TouchControls
	{
	public:
		int addStick(float x, float y, float radius);
		int addButton(float x, float y, float radius);
		void clear()										{ mControls.clear(); }
		TouchControl& getControl(int index)					{ return mControls[size_t(index)]; }
		const TouchControl& getControl(int index) const		{ return mControls[size_t(index)]; }
		int getCount() const								{ return int(mControls.size()); }

		// The SDL finger events (normalized to the window, scaled by its size here), cancel, focus loss, background;
		// true for a finger event that landed on (or belongs to) a control
		bool handleEvent(const SDL_Event& event, float windowWidth, float windowHeight);
		bool fingerDown(uint64 finger, float x, float y);
		bool fingerMove(uint64 finger, float x, float y);
		bool fingerUp(uint64 finger, float x = 0.0f, float y = 0.0f);
		void releaseAll();
		void endFrame();									// the presses, releases and free events start over
		const std::vector<TouchEvent>& getFreeEvents() const	{ return mFree; }
		bool isAnyHeld() const;
		bool isAnyEnabled() const;							// (an engine shows controls: e.g. the mouse from fingers left out)

	private:
		void moveStick(TouchControl& control, float x, float y);
		void release(TouchControl& control);

	private:
		std::vector<TouchControl> mControls;
		std::vector<TouchEvent> mFree;
	};

	// The touch layout's unit for a control's size: a fraction of the short edge, never under 48 dp (the display's
	// content scale: pixels per dp on Android)
	float touchUnit(float shortEdge, float contentScale, float fraction = 0.09f);

}
