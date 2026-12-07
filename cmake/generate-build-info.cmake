set(git_commit "")
set(git_dirty false)
if(GIT_EXECUTABLE AND EXISTS "${SOURCE_DIR}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
        WORKING_DIRECTORY "${SOURCE_DIR}"
        RESULT_VARIABLE git_result
        OUTPUT_VARIABLE revision
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if(git_result EQUAL 0 AND revision MATCHES "^[0-9a-f]+$")
        set(git_commit "${revision}")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" --no-optional-locks status --porcelain
            WORKING_DIRECTORY "${SOURCE_DIR}"
            RESULT_VARIABLE status_result
            OUTPUT_VARIABLE git_changes
            ERROR_QUIET
        )
        if(status_result EQUAL 0 AND NOT git_changes STREQUAL "")
            set(git_dirty true)
        endif()
    endif()
endif()

string(TIMESTAMP build_time "%Y-%m-%d %H:%M:%S UTC" UTC)
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT [=[
#include "buildinfo.h"

const BuildInfo buildInfo{
    "@VERSION@",
    "@git_commit@",
    "@build_time@",
    @git_dirty@,
};
]=] @ONLY NEWLINE_STYLE UNIX)
