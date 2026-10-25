/*
*	The Direct3D backends' common parts (see D3dCommon.h).
*/

#include "hanahanu/platform/gpu/D3dCommon.h"

#include <SDL3/SDL.h>

#include <string_view>

#include <windows.h>


namespace hanahanu::platform::gpu
{

	bool wantDebugLayer()
	{
#if !defined(NDEBUG)
		return true;
#else
		return nullptr != SDL_getenv("HANAHANU_D3D_DEBUG");
#endif
	}

	bool createFactory(Microsoft::WRL::ComPtr<IDXGIFactory2>& factory, std::string& version)
	{
		if (FAILED(CreateDXGIFactory2(wantDebugLayer() ? DXGI_CREATE_FACTORY_DEBUG : 0, IID_PPV_ARGS(&factory)))
			&& FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))		// (no DXGI debug layer installed)
			return false;
		Microsoft::WRL::ComPtr<IDXGIFactory6> factory6;
		Microsoft::WRL::ComPtr<IDXGIFactory5> factory5;
		Microsoft::WRL::ComPtr<IDXGIFactory4> factory4;
		Microsoft::WRL::ComPtr<IDXGIFactory3> factory3;
		version = SUCCEEDED(factory.As(&factory6)) ? "DXGI 1.6" : SUCCEEDED(factory.As(&factory5)) ? "DXGI 1.5"
			: SUCCEEDED(factory.As(&factory4)) ? "DXGI 1.4" : SUCCEEDED(factory.As(&factory3)) ? "DXGI 1.3" : "DXGI 1.2";
		return true;
	}

	bool isEnvSet(const char* name)
	{
		const char* const value = SDL_getenv(name);
		return nullptr != value && value[0] != 0 && std::string_view(value) != "0";
	}

	bool wantWarp()
	{
		return isEnvSet("HANAHANU_WARP");
	}

	Microsoft::WRL::ComPtr<IDXGIAdapter1> pickAdapter(IDXGIFactory2* factory)
	{
		Microsoft::WRL::ComPtr<IDXGIFactory6> factory6;
		Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
		// WARP, Windows' software rasterizer (docs/GRAPHICS_BACKENDS.md 8: runs without the GPU's driver, for checks)
		Microsoft::WRL::ComPtr<IDXGIFactory4> factory4;
		if (wantWarp() && SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&factory4)))
			&& SUCCEEDED(factory4->EnumWarpAdapter(IID_PPV_ARGS(&adapter))))
			return adapter;
		if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&factory6))))
			factory6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
		return adapter;		// (null: the default adapter, as EnumAdapters1's first)
	}

	bool supportsTearing(IDXGIFactory2* factory)
	{
		Microsoft::WRL::ComPtr<IDXGIFactory5> factory5;
		BOOL allowed = FALSE;
		return SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&factory5)))
			&& SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowed, sizeof(allowed))) && allowed;
	}

	bool supportsRootSignature11(ID3D12Device* device)
	{
		D3D12_FEATURE_DATA_ROOT_SIGNATURE data = { D3D_ROOT_SIGNATURE_VERSION_1_1 };
		return SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &data, sizeof(data)))
			&& data.HighestVersion >= D3D_ROOT_SIGNATURE_VERSION_1_1;
	}

	HRESULT createRootSignature(ID3D12Device* device, const D3D12_ROOT_SIGNATURE_DESC& desc, bool version11,
		Microsoft::WRL::ComPtr<ID3D12RootSignature>& signature)
	{
		D3D12_VERSIONED_ROOT_SIGNATURE_DESC versioned = {};
		std::vector<D3D12_ROOT_PARAMETER1> parameters;
		std::vector<std::vector<D3D12_DESCRIPTOR_RANGE1>> ranges;
		if (version11)
		{
			// The same layout in 1.1's structures (flags none: 1.1's defaults)
			for (UINT i = 0; i < desc.NumParameters; ++i)
			{
				const D3D12_ROOT_PARAMETER& from = desc.pParameters[i];
				D3D12_ROOT_PARAMETER1 to = {};
				to.ParameterType = from.ParameterType;
				to.ShaderVisibility = from.ShaderVisibility;
				if (from.ParameterType == D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE)
				{
					std::vector<D3D12_DESCRIPTOR_RANGE1>& table = ranges.emplace_back();
					for (UINT r = 0; r < from.DescriptorTable.NumDescriptorRanges; ++r)
					{
						const D3D12_DESCRIPTOR_RANGE& range = from.DescriptorTable.pDescriptorRanges[r];
						table.push_back({ range.RangeType, range.NumDescriptors, range.BaseShaderRegister, range.RegisterSpace,
							D3D12_DESCRIPTOR_RANGE_FLAG_NONE, range.OffsetInDescriptorsFromTableStart });
					}
				}
				else if (from.ParameterType == D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS)
					to.Constants = from.Constants;
				else
					to.Descriptor = { from.Descriptor.ShaderRegister, from.Descriptor.RegisterSpace, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
				parameters.push_back(to);
			}
			size_t table = 0;
			for (size_t i = 0; i < parameters.size(); ++i)
			{
				if (parameters[i].ParameterType == D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE)
				{
					parameters[i].DescriptorTable = { UINT(ranges[table].size()), ranges[table].data() };
					++table;
				}
			}
			versioned.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
			versioned.Desc_1_1 = { UINT(parameters.size()), parameters.data(), desc.NumStaticSamplers, desc.pStaticSamplers, desc.Flags };
		}
		else
		{
			versioned.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
			versioned.Desc_1_0 = desc;
		}
		Microsoft::WRL::ComPtr<ID3DBlob> serialized, errors;
		HRESULT result = D3D12SerializeVersionedRootSignature(&versioned, &serialized, &errors);
		if (SUCCEEDED(result))
			result = device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(), IID_PPV_ARGS(&signature));
		return result;
	}

	void* getWindowHwnd(SDL_Window* window)
	{
		return SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
	}

	std::string getAdapterName(IDXGIAdapter* adapter)
	{
		DXGI_ADAPTER_DESC desc = {};
		if (nullptr == adapter || FAILED(adapter->GetDesc(&desc)))
			return "?";
		const int length = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
		if (length <= 1)
			return "?";
		std::string name(size_t(length - 1), '\0');
		WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name.data(), length, nullptr, nullptr);
		return name;
	}

}
