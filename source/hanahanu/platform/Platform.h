/*
*	Platform start-up and paths, through SDL3.
*
*	D0: SDL start-up / shutdown and paths. The window, input, audio output and frame pacing join in D1.
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <filesystem>
#include <string>
#include <string_view>


namespace hanahanu::platform
{

	bool initialize();		// SDL with no subsystems yet; false (and logged) on failure

	// Windows GUI executables (hanahanu_add_game WIN32) started from a terminal: the log and -version to that terminal
	// (output already redirected to a pipe or a file is kept); nothing elsewhere
	void attachParentConsole();
	void shutdown();

	std::string getSdlVersion();		// of the linked SDL, e.g. "3.4.18 (release-3.4.18-0-g...)"
	std::string_view getPlatformName();	// "Windows", "Linux", ...

	// Folder of the executable
	std::filesystem::path getBasePath();

	// Per-user writable folder for settings, saves, logs and the translation cache (created if missing; empty on failure)
	std::filesystem::path getUserDataPath(std::string_view organization, std::string_view application);
	// A `user` folder next to the executable may take the user data (not on Android: the app's storage only)
	bool supportsPortableMode();

	// Error dialog for start-up failures (in a GUI executable the log may be the only other trace)
	void showErrorMessage(std::string_view title, std::string_view message);

	// UTF-8 strings from SDL to paths and back
	std::filesystem::path pathFromUtf8(std::string_view text);
	std::string pathToUtf8(const std::filesystem::path& path);

}
