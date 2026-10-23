#	HLSL compiled at build time (docs/GRAPHICS_BACKENDS.md 2.2: shaders offline, DXBC for Direct3D 11, DXIL for
#	Direct3D 12), on Windows, with the Windows SDK's tools: FXC (Shader Model 5.0) and DXC (6.0, the Direct3D 12 floor;
#	signed by the SDK's dxil.dll). Into the build folder, nothing committed.
#
#		hanahanu_add_hlsl(TARGET <target> SOURCE <file.hlsl> NAME <name> OUTPUT_DIR <folder> [DEPENDS <files>...]
#			[PS_6_6_DEFINE <macro>])
#
#	compiles the file's VSMain and PSMain into <folder>/<name>_vs_dxbc.h, _ps_dxbc.h (vs_5_0 / ps_5_0) and _vs_dxil.h,
#	_ps_dxil.h (vs_6_0 / ps_6_0): byte arrays named <NAME>_VS_DXBC, <NAME>_PS_DXBC, <NAME>_VS_DXIL, <NAME>_PS_DXIL; adds
#	them (and the source, not built by the Visual Studio generator itself) to the target. Warnings are errors. With
#	PS_6_6_DEFINE also a Shader Model 6.6 pixel shader with that macro defined (a tier's variant, e.g. bindless):
#	<name>_ps_dxil66.h, <NAME>_PS_DXIL66.

if (NOT WIN32)
	return()
endif()

# The tools: the target SDK version's, else the newest installed (the SDK's root from the registry)
cmake_host_system_information(RESULT hanahanu_kits QUERY WINDOWS_REGISTRY "HKLM/SOFTWARE/Microsoft/Windows Kits/Installed Roots" VALUE KitsRoot10)
set(hanahanu_sdk_bins)
if (CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
	list(APPEND hanahanu_sdk_bins "${hanahanu_kits}/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64")
endif()
file(GLOB hanahanu_kit_versions LIST_DIRECTORIES true "${hanahanu_kits}/bin/10.*")
list(SORT hanahanu_kit_versions COMPARE NATURAL ORDER DESCENDING)
foreach (version ${hanahanu_kit_versions})
	list(APPEND hanahanu_sdk_bins "${version}/x64")
endforeach()
find_program(HANAHANU_FXC fxc HINTS ${hanahanu_sdk_bins} REQUIRED)
find_program(HANAHANU_DXC dxc HINTS ${hanahanu_sdk_bins} REQUIRED)

function(hanahanu_add_hlsl)
	cmake_parse_arguments(PARSE_ARGV 0 HLSL "" "TARGET;SOURCE;NAME;OUTPUT_DIR;PS_6_6_DEFINE" "DEPENDS")
	string(TOUPPER "${HLSL_NAME}" upper)
	set(outputs)
	foreach (stage vs ps)
		string(TOUPPER "${stage}" STAGE)
		set(dxbc "${HLSL_OUTPUT_DIR}/${HLSL_NAME}_${stage}_dxbc.h")
		set(dxil "${HLSL_OUTPUT_DIR}/${HLSL_NAME}_${stage}_dxil.h")
		add_custom_command(OUTPUT "${dxbc}"
			COMMAND "${CMAKE_COMMAND}" -E make_directory "${HLSL_OUTPUT_DIR}"
			COMMAND "${HANAHANU_FXC}" /nologo /WX /O3 /T ${stage}_5_0 /E ${STAGE}Main /Vn ${upper}_${STAGE}_DXBC /Fh "${dxbc}" "${HLSL_SOURCE}"
			DEPENDS "${HLSL_SOURCE}" ${HLSL_DEPENDS}
			COMMENT "FXC: ${HLSL_NAME} (${stage}_5_0)"
			VERBATIM)
		add_custom_command(OUTPUT "${dxil}"
			COMMAND "${CMAKE_COMMAND}" -E make_directory "${HLSL_OUTPUT_DIR}"
			COMMAND "${HANAHANU_DXC}" -nologo -WX -O3 -T ${stage}_6_0 -E ${STAGE}Main -Vn ${upper}_${STAGE}_DXIL -Fh "${dxil}" "${HLSL_SOURCE}"
			DEPENDS "${HLSL_SOURCE}" ${HLSL_DEPENDS}
			COMMENT "DXC: ${HLSL_NAME} (${stage}_6_0)"
			VERBATIM)
		list(APPEND outputs "${dxbc}" "${dxil}")
	endforeach()
	if (HLSL_PS_6_6_DEFINE)
		set(dxil66 "${HLSL_OUTPUT_DIR}/${HLSL_NAME}_ps_dxil66.h")
		add_custom_command(OUTPUT "${dxil66}"
			COMMAND "${CMAKE_COMMAND}" -E make_directory "${HLSL_OUTPUT_DIR}"
			COMMAND "${HANAHANU_DXC}" -nologo -WX -O3 -T ps_6_6 -E PSMain -D ${HLSL_PS_6_6_DEFINE}=1 -Vn ${upper}_PS_DXIL66 -Fh "${dxil66}" "${HLSL_SOURCE}"
			DEPENDS "${HLSL_SOURCE}" ${HLSL_DEPENDS}
			COMMENT "DXC: ${HLSL_NAME} (ps_6_6, ${HLSL_PS_6_6_DEFINE})"
			VERBATIM)
		list(APPEND outputs "${dxil66}")
	endif()
	target_sources(${HLSL_TARGET} PRIVATE "${HLSL_SOURCE}" ${HLSL_DEPENDS} ${outputs})
	set_source_files_properties("${HLSL_SOURCE}" ${HLSL_DEPENDS} PROPERTIES VS_TOOL_OVERRIDE "None" HEADER_FILE_ONLY ON)
endfunction()
