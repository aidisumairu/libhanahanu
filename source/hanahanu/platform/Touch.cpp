/*
*	On-screen touch controls' input (see Touch.h).
*/

#include "hanahanu/platform/Touch.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>


namespace hanahanu::platform
{

	int TouchControls::addStick(float x, float y, float radius)
	{
		TouchControl& control = mControls.emplace_back();
		control.mKind = TouchControlKind::Stick;
		control.mX = x;
		control.mY = y;
		control.mRadius = radius;
		return int(mControls.size()) - 1;
	}

	int TouchControls::addButton(float x, float y, float radius)
	{
		const int index = addStick(x, y, radius);
		mControls.back().mKind = TouchControlKind::Button;
		return index;
	}

	bool TouchControls::handleEvent(const SDL_Event& event, float windowWidth, float windowHeight)
	{
		// (fingers SDL makes from the mouse or a pen aren't the touchscreen's)
		const bool finger = event.type == SDL_EVENT_FINGER_DOWN || event.type == SDL_EVENT_FINGER_MOTION
			|| event.type == SDL_EVENT_FINGER_UP || event.type == SDL_EVENT_FINGER_CANCELED;
		if (finger && (event.tfinger.touchID == SDL_MOUSE_TOUCHID || event.tfinger.touchID == SDL_PEN_TOUCHID))
			return false;
		switch (event.type)
		{
		case SDL_EVENT_FINGER_DOWN:
			return fingerDown(event.tfinger.fingerID, event.tfinger.x * windowWidth, event.tfinger.y * windowHeight);
		case SDL_EVENT_FINGER_MOTION:
			return fingerMove(event.tfinger.fingerID, event.tfinger.x * windowWidth, event.tfinger.y * windowHeight);
		case SDL_EVENT_FINGER_UP:
			return fingerUp(event.tfinger.fingerID, event.tfinger.x * windowWidth, event.tfinger.y * windowHeight);
		case SDL_EVENT_FINGER_CANCELED:
		case SDL_EVENT_WINDOW_FOCUS_LOST:
		case SDL_EVENT_WILL_ENTER_BACKGROUND:
			releaseAll();
			return false;
		default:
			return false;
		}
	}

	bool TouchControls::fingerDown(uint64 finger, float x, float y)
	{
		// The nearest control whose hit area holds the finger (hit areas past the art may overlap)
		TouchControl* best = nullptr;
		float bestDistance = 0.0f;
		for (TouchControl& control : mControls)
		{
			if (!control.mEnabled || control.mHeld)
				continue;
			const float distance = std::hypot(x - control.mX, y - control.mY);
			if (distance <= control.mRadius * control.mHitScale && (nullptr == best || distance < bestDistance))
			{
				best = &control;
				bestDistance = distance;
			}
		}
		if (nullptr == best)
		{
			mFree.push_back({ TouchEventKind::Down, finger, x, y });
			return false;
		}
		best->mHeld = true;
		best->mPressed = true;
		best->mFinger = finger;
		if (best->mKind == TouchControlKind::Stick)
			moveStick(*best, x, y);
		return true;
	}

	bool TouchControls::fingerMove(uint64 finger, float x, float y)
	{
		for (TouchControl& control : mControls)
		{
			if (!control.mHeld || control.mFinger != finger)
				continue;
			if (control.mKind == TouchControlKind::Stick)
				moveStick(control, x, y);
			return true;		// (a button stays held wherever its finger goes)
		}
		mFree.push_back({ TouchEventKind::Move, finger, x, y });
		return false;
	}

	bool TouchControls::fingerUp(uint64 finger, float x, float y)
	{
		for (TouchControl& control : mControls)
		{
			if (control.mHeld && control.mFinger == finger)
			{
				release(control);
				return true;
			}
		}
		mFree.push_back({ TouchEventKind::Up, finger, x, y });
		return false;
	}

	void TouchControls::releaseAll()
	{
		mFree.push_back({ TouchEventKind::Cancel, 0, 0.0f, 0.0f });
		for (TouchControl& control : mControls)
		{
			if (control.mHeld)
				release(control);
		}
	}

	void TouchControls::endFrame()
	{
		mFree.clear();
		for (TouchControl& control : mControls)
		{
			control.mPressed = false;
			control.mReleased = false;
			if (!control.mEnabled && control.mHeld)
				release(control);
		}
	}

	bool TouchControls::isAnyHeld() const
	{
		return std::any_of(mControls.begin(), mControls.end(), [](const TouchControl& control) { return control.mHeld; });
	}

	bool TouchControls::isAnyEnabled() const
	{
		return std::any_of(mControls.begin(), mControls.end(), [](const TouchControl& control) { return control.mEnabled; });
	}

	void TouchControls::moveStick(TouchControl& control, float x, float y)
	{
		const float dx = x - control.mX;
		const float dy = y - control.mY;
		const float distance = std::hypot(dx, dy);
		if (distance <= 0.0f || control.mRadius <= 0.0f)
		{
			control.mStickX = control.mStickY = control.mHandleX = control.mHandleY = 0.0f;
			return;
		}
		const float clamped = std::min(distance, control.mRadius);
		float magnitude = clamped / control.mRadius;
		const float deadZone = std::clamp(control.mDeadZone, 0.0f, 0.95f);
		magnitude = (magnitude < deadZone) ? 0.0f : (magnitude - deadZone) / (1.0f - deadZone);
		control.mStickX = dx / distance * magnitude;
		control.mStickY = dy / distance * magnitude;
		control.mHandleX = dx / distance * clamped;
		control.mHandleY = dy / distance * clamped;
	}

	void TouchControls::release(TouchControl& control)
	{
		control.mHeld = false;
		control.mReleased = true;
		control.mFinger = 0;
		control.mStickX = control.mStickY = control.mHandleX = control.mHandleY = 0.0f;
	}

	float touchUnit(float shortEdge, float contentScale, float fraction)
	{
		return std::max(shortEdge * fraction, 48.0f * std::max(contentScale, 1.0f));
	}

}
