# Give each invocation a private run directory and let the contract create its data.
string(TIMESTAMP stamp "%Y%m%dT%H%M%SZ" UTC)
string(RANDOM LENGTH 12 ALPHABET "0123456789abcdef" suffix)
set(run_directory "${FIXTURE_ROOT}/${stamp}-${suffix}")
if(EXISTS "${run_directory}")
    message(FATAL_ERROR "Fixture run directory already exists: ${run_directory}")
endif()
file(MAKE_DIRECTORY "${run_directory}")
set(fixture "${run_directory}/data")
message(STATUS "Retained file-service fixture: ${fixture}")

execute_process(
    COMMAND "${CONTRACT_PROGRAM}" "${fixture}"
    RESULT_VARIABLE result)
message(STATUS "File-service contract exit: ${result}")
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "File-service contract failed: ${CONTRACT_PROGRAM}")
endif()
