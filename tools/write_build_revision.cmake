# Refresh at build time, so a commit or dirty checkout is not mistaken for the
# revision from an old configure. Only changed content recompiles main.cpp.
execute_process(COMMAND git -C "${SOURCE_ROOT}" describe --always --dirty --abbrev=12 "--exclude=*"
    OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET RESULT_VARIABLE result)
if(NOT result EQUAL 0 OR NOT revision MATCHES "^[0-9a-f]+(-dirty)?$")
    set(revision "unavailable")
endif()
set(contents "// Generated at build time. Do not edit.\n#define LO_BUILD_REVISION \"${revision}\"\n")
# PS5 port: the build number shown on the performance overlay (ps5/build-number.txt).
if(EXISTS "${SOURCE_ROOT}/ps5/build-number.txt")
    file(STRINGS "${SOURCE_ROOT}/ps5/build-number.txt" build_number LIMIT_COUNT 1 REGEX "^[0-9]+$")
    if(build_number)
        string(APPEND contents "#define LO_PS5_BUILD \"${build_number}\"\n")
        # The PS5 release version, 1.MMM.BBB: upstream major, upstream minor
        # (3 digits) and the PS5 build number (3 digits); docs/PS5.md. The same
        # number goes into param.json's contentVersion (ps5/link-title.sh).
        if(SOURCE_VERSION MATCHES "^([0-9]+)\\.([0-9]+)")
            set(minor "00${CMAKE_MATCH_2}")
            string(LENGTH "${minor}" length)
            math(EXPR start "${length} - 3")
            string(SUBSTRING "${minor}" ${start} 3 minor)
            set(build "00${build_number}")
            string(LENGTH "${build}" length)
            math(EXPR start "${length} - 3")
            string(SUBSTRING "${build}" ${start} 3 build)
            string(APPEND contents "#define LO_PS5_VERSION \"${CMAKE_MATCH_1}.${minor}.${build}\"\n")
        endif()
    endif()
endif()
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" previous)
    if(previous STREQUAL contents)
        return()
    endif()
endif()
get_filename_component(directory "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${directory}")
file(WRITE "${OUTPUT}" "${contents}")
