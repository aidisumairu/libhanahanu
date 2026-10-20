/*
*	Platform start-up and paths (see Platform.h).
*/

#include "hanahanu/platform/Platform.h"
#include "hanahanu/core/Log.h"

#include <SDL3/SDL.h>

#if defined(_WIN32)
	#ifndef WIN32_LEAN_AND_MEAN
		#define WIN32_LEAN_AND_MEAN
	#endif
	#ifndef NOMINMAX
		#define NOMINMAX
	#endif
	#include <windows.h>
	#include <cstdio>
#endif

#include <format>


namespace hanahanu::platform
{

	namespace
	{
		bool gInitialized = false;
	}


	void attachParentConsole()
	{
#if defined(_WIN32)
		// A console, a pipe or a file already: kept (console programs, redirected output of checks)
		const HANDLE error = GetStdHandle(STD_ERROR_HANDLE);
		if (nullptr != error && INVALID_HANDLE_VALUE != error && GetFileType(error) != FILE_TYPE_UNKNOWN)
			return;
		if (AttachConsole(ATTACH_PARENT_PROCESS))
		{
			FILE* stream = nullptr;
			freopen_s(&stream, "CONOUT$", "w", stdout);
			freopen_s(&stream, "CONOUT$", "w", stderr);
		}
#endif
	}

	bool initialize()
	{
		if (gInitialized)
			return true;
		if (!SDL_Init(0))
		{
			HANAHANU_LOG_ERROR("SDL_Init failed: {}", SDL_GetError());
			return false;
		}
		gInitialized = true;
		return true;
	}

	void shutdown()
	{
		if (!gInitialized)
			return;
		SDL_Quit();
		gInitialized = false;
	}

	std::string getSdlVersion()
	{
		const int version = SDL_GetVersion();
		return std::format("{}.{}.{} ({})", SDL_VERSIONNUM_MAJOR(version), SDL_VERSIONNUM_MINOR(version), SDL_VERSIONNUM_MICRO(version), SDL_GetRevision());
	}

	std::string_view getPlatformName()
	{
		return SDL_GetPlatform();
	}

	std::filesystem::path getBasePath()
	{
		const char* path = SDL_GetBasePath();		// owned by SDL
		return (nullptr != path) ? pathFromUtf8(path) : std::filesystem::current_path();
	}

	std::filesystem::path getUserDataPath(std::string_view organization, std::string_view application)
	{
		char* path = SDL_GetPrefPath(std::string(organization).c_str(), std::string(application).c_str());
		if (nullptr == path)
		{
			HANAHANU_LOG_ERROR("SDL_GetPrefPath failed: {}", SDL_GetError());
			return {};
		}
		std::filesystem::path result = pathFromUtf8(path);
		SDL_free(path);
		return result;
	}

	bool supportsPortableMode()
	{
#if defined(__ANDROID__)
		return false;
#else
		return true;
#endif
	}

	void showErrorMessage(std::string_view title, std::string_view message)
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, std::string(title).c_str(), std::string(message).c_str(), nullptr);
	}

	std::filesystem::path pathFromUtf8(std::string_view text)
	{
		return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size()));
	}

	std::string pathToUtf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(reinterpret_cast<const char*>(text.data()), text.size());
	}

}
