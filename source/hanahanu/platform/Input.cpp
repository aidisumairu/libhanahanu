#include "hanahanu/platform/Input.h"

#include "hanahanu/core/Log.h"

#include <SDL3/SDL.h>

#include <algorithm>

#if defined(SDL_PLATFORM_ANDROID)
#include <jni.h>
#elif defined(SDL_PLATFORM_WINDOWS)
#include <windows.h>
#endif


namespace hanahanu::platform
{

	static_assert(KEY_COUNT == SDL_SCANCODE_COUNT && GAMEPAD_BUTTON_COUNT == SDL_GAMEPAD_BUTTON_COUNT
		&& GAMEPAD_AXIS_COUNT == SDL_GAMEPAD_AXIS_COUNT);

	bool Input::start()
	{
		if (mStarted)
			return true;
		if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
		{
			HANAHANU_LOG_ERROR("SDL gamepad subsystem: {}", SDL_GetError());
			return false;
		}
		mStarted = true;		// gamepads already connected arrive as SDL_EVENT_GAMEPAD_ADDED
		readDevices();
		return true;
	}

	void Input::stop()
	{
		if (!mStarted)
			return;
		for (void* handle : mGamepadHandles)
			SDL_CloseGamepad(static_cast<SDL_Gamepad*>(handle));
		mGamepadHandles.clear();
		mGamepads.clear();
		SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
		mStarted = false;
	}

	void Input::handleEvent(const SDL_Event& event)
	{
		switch (event.type)
		{
		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_KEY_UP:
			if (validKey(int(event.key.scancode)))
			{
				const bool down = (event.type == SDL_EVENT_KEY_DOWN);
				if (down && !event.key.repeat)
					mPressed[size_t(event.key.scancode)] = true;
				mKeys[size_t(event.key.scancode)] = down;
			}
			break;
		case SDL_EVENT_MOUSE_MOTION:
			mMouseX = event.motion.x;
			mMouseY = event.motion.y;
			mMouseDeltaX += event.motion.xrel;
			mMouseDeltaY += event.motion.yrel;
			break;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
			if (event.button.button >= 1 && event.button.button <= MOUSE_BUTTON_COUNT)
				mMouseButtons[size_t(event.button.button - 1)] = event.button.down;
			break;
		case SDL_EVENT_MOUSE_WHEEL:
			mWheel += event.wheel.y;
			break;
		case SDL_EVENT_GAMEPAD_ADDED:
			addGamepad(event.gdevice.which);
			break;
		case SDL_EVENT_GAMEPAD_REMOVED:
			removeGamepad(event.gdevice.which);
			break;
		case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
		case SDL_EVENT_GAMEPAD_BUTTON_UP:
			for (GamepadState& pad : mGamepads)
			{
				if (pad.mId == event.gbutton.which && event.gbutton.button < GAMEPAD_BUTTON_COUNT)
					pad.mButtons[event.gbutton.button] = event.gbutton.down;
			}
			break;
		case SDL_EVENT_GAMEPAD_AXIS_MOTION:
			for (GamepadState& pad : mGamepads)
			{
				if (pad.mId == event.gaxis.which && event.gaxis.axis < GAMEPAD_AXIS_COUNT)
					pad.mAxes[event.gaxis.axis] = std::max(-1.0f, float(event.gaxis.value) / 32767.0f);
			}
			break;
		case SDL_EVENT_FINGER_DOWN:
			if (event.tfinger.touchID != SDL_MOUSE_TOUCHID && event.tfinger.touchID != SDL_PEN_TOUCHID)
				mFingerSeen = true;
			break;
		case SDL_EVENT_WINDOW_FOCUS_LOST:
			releaseAll();
			break;
		default:
			break;
		}
	}

	void Input::endFrame()
	{
		mPressed = {};
		mMouseDeltaX = 0.0f;
		mMouseDeltaY = 0.0f;
		mWheel = 0.0f;
		if (mStarted && SDL_GetTicks() >= mDevicesReadMs + 1000)
			readDevices();
	}

	void Input::releaseAll()
	{
		mKeys = {};
		mPressed = {};
		mMouseButtons = {};
		for (GamepadState& pad : mGamepads)
		{
			pad.mButtons = {};
			pad.mAxes = {};
		}
	}

	void Input::addGamepad(uint32 id)
	{
		SDL_Gamepad* handle = SDL_OpenGamepad(id);
		if (nullptr == handle)
		{
			HANAHANU_LOG_WARNING("Can't open gamepad {}: {}", id, SDL_GetError());
			return;
		}
		GamepadState& pad = mGamepads.emplace_back();
		pad.mId = id;
		const char* name = SDL_GetGamepadName(handle);
		pad.mName = (nullptr != name) ? name : "Gamepad";
		mGamepadHandles.push_back(handle);
		HANAHANU_LOG_INFO("Gamepad connected: {}", pad.mName);
	}

	void Input::removeGamepad(uint32 id)
	{
		for (size_t i = 0; i < mGamepads.size(); ++i)
		{
			if (mGamepads[i].mId != id)
				continue;
			HANAHANU_LOG_INFO("Gamepad disconnected: {}", mGamepads[i].mName);
			SDL_CloseGamepad(static_cast<SDL_Gamepad*>(mGamepadHandles[i]));
			mGamepads.erase(mGamepads.begin() + std::ptrdiff_t(i));
			mGamepadHandles.erase(mGamepadHandles.begin() + std::ptrdiff_t(i));
			return;
		}
	}

	void Input::readDevices()
	{
		mDevicesReadMs = SDL_GetTicks();
#if defined(SDL_PLATFORM_ANDROID)
		// android.view.InputDevice: each device's sources; virtual ones (the on-screen keyboard) left out
		constexpr jint SOURCE_KEYBOARD = 0x101, SOURCE_MOUSE = 0x2002, SOURCE_TOUCHSCREEN = 0x1002, KEYBOARD_TYPE_ALPHABETIC = 2;
		JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
		if (nullptr == env || env->PushLocalFrame(16) < 0)
			return;
		bool mouse = false, keyboard = false, touchscreen = false;
		jclass deviceClass = env->FindClass("android/view/InputDevice");
		jmethodID getIds = deviceClass ? env->GetStaticMethodID(deviceClass, "getDeviceIds", "()[I") : nullptr;
		jmethodID getDevice = deviceClass ? env->GetStaticMethodID(deviceClass, "getDevice", "(I)Landroid/view/InputDevice;") : nullptr;
		jmethodID getSources = deviceClass ? env->GetMethodID(deviceClass, "getSources", "()I") : nullptr;
		jmethodID isVirtual = deviceClass ? env->GetMethodID(deviceClass, "isVirtual", "()Z") : nullptr;
		jmethodID getKeyboardType = deviceClass ? env->GetMethodID(deviceClass, "getKeyboardType", "()I") : nullptr;
		if (getIds && getDevice && getSources && isVirtual && getKeyboardType)
		{
			if (jintArray ids = static_cast<jintArray>(env->CallStaticObjectMethod(deviceClass, getIds)))
			{
				const jsize count = env->GetArrayLength(ids);
				std::vector<jint> list(static_cast<size_t>(count));
				env->GetIntArrayRegion(ids, 0, count, list.data());
				for (jint id : list)
				{
					jobject device = env->CallStaticObjectMethod(deviceClass, getDevice, id);
					if (nullptr == device)
						continue;
					const jint sources = env->CallIntMethod(device, getSources);
					if (!env->CallBooleanMethod(device, isVirtual))
					{
						mouse |= (sources & SOURCE_MOUSE) == SOURCE_MOUSE;
						touchscreen |= (sources & SOURCE_TOUCHSCREEN) == SOURCE_TOUCHSCREEN;
						keyboard |= (sources & SOURCE_KEYBOARD) == SOURCE_KEYBOARD
							&& env->CallIntMethod(device, getKeyboardType) == KEYBOARD_TYPE_ALPHABETIC;
					}
					env->DeleteLocalRef(device);
				}
			}
		}
		if (env->ExceptionCheck())
			env->ExceptionClear();
		else
		{
			mHasMouse = mouse;
			mHasKeyboard = keyboard;
			mHasTouchscreen = touchscreen;
		}
		env->PopLocalFrame(nullptr);
#else
		bool touchscreen = false;
		int count = 0;
		if (SDL_TouchID* touches = SDL_GetTouchDevices(&count))
		{
			for (int i = 0; i < count; ++i)
				touchscreen |= SDL_GetTouchDeviceType(touches[i]) == SDL_TOUCH_DEVICE_DIRECT;
			SDL_free(touches);
		}
#if defined(SDL_PLATFORM_WINDOWS)
		const int digitizer = GetSystemMetrics(SM_DIGITIZER);
		touchscreen |= (digitizer & NID_READY) != 0 && (digitizer & (NID_INTEGRATED_TOUCH | NID_EXTERNAL_TOUCH)) != 0;
#endif
		mHasTouchscreen = touchscreen;
#endif
	}

}
