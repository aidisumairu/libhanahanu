#	The third-party notices: each library built into an engine's executables adds its license here, the engine's package
#	step writes them into one file (THIRD_PARTY_NOTICES.txt).
#
#	hanahanu_add_notice(<name> <license file>)    a library and its license text (the file as it ships with the library)
#	hanahanu_write_notices(<output file>)         every notice added so far, in order, into one text file

function(hanahanu_add_notice name file)
	if (NOT EXISTS "${file}")
		message(FATAL_ERROR "hanahanu_add_notice(${name}): ${file} not found")
	endif()
	set_property(GLOBAL APPEND PROPERTY HANAHANU_NOTICES "${name}" "${file}")
endfunction()

function(hanahanu_write_notices output)
	get_property(notices GLOBAL PROPERTY HANAHANU_NOTICES)
	set(text "Third-party notices\n\nThis program includes the following third-party software, under their own licenses.\n")
	while (notices)
		list(POP_FRONT notices name file)
		file(READ "${file}" license)
		string(APPEND text "\n\n================================================================================\n${name}\n"
			"================================================================================\n\n${license}")
	endwhile()
	file(WRITE "${output}" "${text}")
endfunction()
