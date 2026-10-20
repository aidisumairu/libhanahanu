/*
*	The open-file and open-folder dialogs (see FileDialog.h).
*/

#include "hanahanu/platform/FileDialog.h"
#include "hanahanu/core/Log.h"
#include "hanahanu/platform/Platform.h"
#include "hanahanu/platform/Window.h"

#include <SDL3/SDL.h>

#include <mutex>


namespace hanahanu::platform
{

	struct FileDialog::Request
	{
		std::mutex mMutex;
		bool mOpen = false;
		std::optional<std::filesystem::path> mResult;
		// SDL reads the filters until the callback
		std::vector<FileFilter> mFilters;
		std::vector<SDL_DialogFileFilter> mSdlFilters;
		std::shared_ptr<Request> mSelf;			// keeps the request alive until the callback
	};

	namespace
	{
		void SDLCALL onDialogDone(void* userdata, const char* const* filelist, int filter)
		{
			(void)filter;
			FileDialog::Request* request = static_cast<FileDialog::Request*>(userdata);
			std::shared_ptr<FileDialog::Request> keep;
			{
				std::lock_guard lock(request->mMutex);
				if (nullptr == filelist)
					HANAHANU_LOG_WARNING("The file dialog failed: {}", SDL_GetError());
				else if (nullptr != filelist[0])
					request->mResult = pathFromUtf8(filelist[0]);
				request->mOpen = false;
				keep = std::move(request->mSelf);
			}
		}
	}

	FileDialog::FileDialog() = default;
	FileDialog::~FileDialog() = default;

	bool FileDialog::open(Window& window, const std::vector<FileFilter>& filters)
	{
		if (isOpen())
			return true;
		std::shared_ptr<Request> request = std::make_shared<Request>();
		request->mFilters = filters;
		for (const FileFilter& filter : request->mFilters)
			request->mSdlFilters.push_back({ filter.mName.c_str(), filter.mPattern.c_str() });
		request->mOpen = true;
		request->mSelf = request;
		mRequest = request;
		SDL_ShowOpenFileDialog(&onDialogDone, request.get(), window.getSdlWindow(), request->mSdlFilters.data(),
			static_cast<int>(request->mSdlFilters.size()), nullptr, false);
		return true;
	}

	bool FileDialog::openFolder(Window& window)
	{
		if (isOpen())
			return true;
		std::shared_ptr<Request> request = std::make_shared<Request>();
		request->mOpen = true;
		request->mSelf = request;
		mRequest = request;
		SDL_ShowOpenFolderDialog(&onDialogDone, request.get(), window.getSdlWindow(), nullptr, false);
		return true;
	}

	bool FileDialog::isOpen() const
	{
		if (nullptr == mRequest)
			return false;
		std::lock_guard lock(mRequest->mMutex);
		return mRequest->mOpen;
	}

	std::optional<std::filesystem::path> FileDialog::takeResult()
	{
		if (nullptr == mRequest)
			return std::nullopt;
		std::lock_guard lock(mRequest->mMutex);
		if (mRequest->mOpen)
			return std::nullopt;
		std::optional<std::filesystem::path> result = std::move(mRequest->mResult);
		mRequest->mResult.reset();
		return result;
	}

}
