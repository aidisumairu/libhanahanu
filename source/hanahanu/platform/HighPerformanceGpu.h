/*
*	Laptops with two GPUs (an integrated one and a discrete one): the drivers' switchable graphics give OpenGL and
*	Direct3D (SDL_Renderer) the discrete GPU when the executable exports these symbols (NVIDIA Optimus, AMD
*	PowerXpress / switchable graphics); otherwise they usually get the integrated one. Vulkan picks a device itself
*	(VulkanBackend: a discrete GPU first). The player's per-application choice in the system's graphics settings still
*	wins.
*
*	Only the executable's exports count (not a library's): included once per executable by the engine's main() header (e.g. Hanatoka's app/Main.h).
*/

#pragma once

#if defined(_WIN32)

extern "C"
{
	__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
	__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

#endif
