/*
*	The OpenGL functions (see GlFunctions.h).
*/

#include "hanahanu/platform/gpu/GlFunctions.h"

#include <SDL3/SDL.h>


namespace hanahanu::platform::gpu
{

	bool GlFunctions::load(std::string* outError)
	{
		bool ok = true;
		#define HANAHANU_GL_LOAD(name, result, parameters) \
			name = reinterpret_cast<result (HANAHANU_GL_API*) parameters>(SDL_GL_GetProcAddress("gl" #name)); \
			if (nullptr == name && ok) \
			{ \
				ok = false; \
				if (nullptr != outError) \
					*outError = "missing gl" #name; \
			}
		HANAHANU_GL_FUNCTIONS(HANAHANU_GL_LOAD)
		#undef HANAHANU_GL_LOAD
		#define HANAHANU_GL_LOAD_OPTIONAL(name, result, parameters) \
			name = reinterpret_cast<result (HANAHANU_GL_API*) parameters>(SDL_GL_GetProcAddress("gl" #name));
		HANAHANU_GL_OPTIONAL_FUNCTIONS(HANAHANU_GL_LOAD_OPTIONAL)
		#undef HANAHANU_GL_LOAD_OPTIONAL
		if (nullptr == SpecializeShader)
			SpecializeShader = reinterpret_cast<decltype(SpecializeShader)>(SDL_GL_GetProcAddress("glSpecializeShaderARB"));
		return ok;
	}

}
