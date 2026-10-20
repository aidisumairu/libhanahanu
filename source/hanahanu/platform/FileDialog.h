/*
*	The system's open-file and open-folder dialogs (SDL_ShowOpenFileDialog, SDL_ShowOpenFolderDialog): the first start's
*	choice of the game folder.
*
*	The dialog doesn't block: its answer comes later, possibly on another thread (Windows), so FileDialog keeps it until
*	the main loop takes it (takeResult).
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>


namespace hanahanu::platform
{

	class Window;

	struct FileFilter
	{
		std::string mName;			// "AirStrike 3D II"
		std::string mPattern;		// extensions without dots, ';' between them: "exe;apk"; "*" for all
	};

	class FileDialog
	{
	public:
		FileDialog();
		~FileDialog();

		// Opens the dialog unless one is open; false if it couldn't
		bool open(Window& window, const std::vector<FileFilter>& filters);
		bool openFolder(Window& window);
		bool isOpen() const;

		// The chosen file or folder once the dialog closed (nothing while it's open or after a cancel)
		std::optional<std::filesystem::path> takeResult();

		struct Request;		// FileDialog.cpp (SDL's callback)

	private:
		std::shared_ptr<Request> mRequest;		// shared with SDL's callback, which may outlive us
	};

}
