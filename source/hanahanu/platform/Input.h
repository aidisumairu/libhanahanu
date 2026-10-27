/*
*	Input as PC games read it: the keyboard (by scancode), the mouse (motion, buttons, wheel) and gamepads (SDL's
*	standard layout). Raw state only: each game maps it to its own controls, as the originals read the keyboard,
*	mouse and joystick themselves (their bindings stay in their own options screens).
*
*	  input.start();                         // the gamepad subsystem
*	  input.handleEvent(event);              // every SDL event
*	  if (input.isKeyDown(SDL_SCANCODE_SPACE)) …
*	  input.endFrame();                      // after the game read it: the motion and presses start over
*
*	The devices present (hasMouse, hasKeyboard, hasTouchscreen; the gamepads as connected), re-read each second for
*	hot-plug: on Android Android's input devices (SDL lists no mouse or keyboard there; the on-screen keyboard isn't
*	one); on Windows and Linux a mouse and keyboard are taken as present, the touchscreen from SDL's touch devices
*	(Windows: also the system's digitizer flag, as SDL lists a touchscreen only after its first touch) or a finger seen.
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <array>
#include <string>
#include <vector>

union SDL_Event;


namespace hanahanu::platform
{

	inline constexpr int KEY_COUNT = 512;					// SDL_SCANCODE_COUNT
	inline constexpr int MOUSE_BUTTON_COUNT = 5;			// left, middle, right, x1, x2 (SDL_BUTTON_LEFT - 1 …)
	inline constexpr int GAMEPAD_BUTTON_COUNT = 26;			// SDL_GAMEPAD_BUTTON_COUNT
	inline constexpr int GAMEPAD_AXIS_COUNT = 6;			// SDL_GAMEPAD_AXIS_COUNT

	struct GamepadState
	{
		uint32 mId = 0;										// SDL_JoystickID
		std::string mName;
		std::array<bool, GAMEPAD_BUTTON_COUNT> mButtons = {};
		std::array<float, GAMEPAD_AXIS_COUNT> mAxes = {};	// -1 … 1 (triggers 0 … 1)
	};

	class Input
	{
	public:
		~Input()											{ stop(); }

		bool start();										// the gamepad subsystem; false (logged) without it
		void stop();
		void handleEvent(const SDL_Event& event);
		void endFrame();									// motion, wheel and presses since the last call start over
		void releaseAll();									// e.g. when the window loses the focus

		bool isKeyDown(int scancode) const					{ return validKey(scancode) && mKeys[size_t(scancode)]; }
		bool wasKeyPressed(int scancode) const				{ return validKey(scancode) && mPressed[size_t(scancode)]; }

		bool isMouseDown(int button) const					{ return button >= 0 && button < MOUSE_BUTTON_COUNT && mMouseButtons[size_t(button)]; }
		float getMouseX() const								{ return mMouseX; }		// in the window, pixels
		float getMouseY() const								{ return mMouseY; }
		float getMouseDeltaX() const						{ return mMouseDeltaX; }	// since endFrame
		float getMouseDeltaY() const						{ return mMouseDeltaY; }
		float getWheel() const								{ return mWheel; }

		const std::vector<GamepadState>& getGamepads() const	{ return mGamepads; }

		bool hasMouse() const								{ return mHasMouse; }
		bool hasKeyboard() const							{ return mHasKeyboard; }	// a physical one
		bool hasTouchscreen() const							{ return mHasTouchscreen || mFingerSeen; }

	private:
		static bool validKey(int scancode)					{ return scancode >= 0 && scancode < KEY_COUNT; }
		void addGamepad(uint32 id);
		void removeGamepad(uint32 id);
		void readDevices();

	private:
		std::array<bool, KEY_COUNT> mKeys = {};
		std::array<bool, KEY_COUNT> mPressed = {};
		std::array<bool, MOUSE_BUTTON_COUNT> mMouseButtons = {};
		float mMouseX = 0.0f;
		float mMouseY = 0.0f;
		float mMouseDeltaX = 0.0f;
		float mMouseDeltaY = 0.0f;
		float mWheel = 0.0f;
		std::vector<GamepadState> mGamepads;
		std::vector<void*> mGamepadHandles;					// SDL_Gamepad*, parallel to mGamepads
		bool mHasMouse = true;
		bool mHasKeyboard = true;
		bool mHasTouchscreen = false;
		bool mFingerSeen = false;
		uint64 mDevicesReadMs = 0;
		bool mStarted = false;
	};

}
