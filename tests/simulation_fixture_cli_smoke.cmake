if(NOT DEFINED WAVE_SIM_RUNNER OR NOT DEFINED VERILATOR_FIXTURE
   OR NOT DEFINED CXX_FIXTURE OR NOT DEFINED SIMULATOR_FIXTURE
   OR NOT DEFINED FIXTURE_ROOT OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "fixed fixture simulation smoke is missing arguments")
endif()

file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")
set(session_root "${OUTPUT}/session-input")
file(COPY "${FIXTURE_ROOT}/" DESTINATION "${session_root}")
function(run_fixture name include_dir)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env
                "CPATH=${include_dir}"
                "WAVE_SIMULATOR_FIXTURE=${SIMULATOR_FIXTURE}"
                "WAVE_VERILATOR_FIXTURE_COUNT_FILE=${OUTPUT}/build-count.txt"
                "${WAVE_SIM_RUNNER}" run-module
                "--manifest=${session_root}/manifest.json"
                "--stimulus=${session_root}/stimulus.json"
                "--workspace=${session_root}"
                "--artifacts=${OUTPUT}"
                "--build-cache=${OUTPUT}/build-cache"
                "--scenario-directory=${OUTPUT}/scenarios/fixed-counter"
                "--result-project=${OUTPUT}/result.wave.json"
                "--verilator=${VERILATOR_FIXTURE}"
                "--cxx=${CXX_FIXTURE}"
                --probe-timeout-ms=1000
                --build-timeout-ms=2000
                --run-timeout-ms=2000
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output_json
        ERROR_VARIABLE error
    )
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "fixed fixture runner failed (${result}): ${error}\n${output_json}")
    endif()
    set(${name} "${output_json}" PARENT_SCOPE)
endfunction()
file(MAKE_DIRECTORY "${OUTPUT}/include-a" "${OUTPUT}/include-b")
run_fixture(report "${OUTPUT}/include-a")
string(JSON schema GET "${report}" schema)
string(JSON status GET "${report}" status)
string(JSON signal_count GET "${report}" trace signalCount)
string(JSON transition_count GET "${report}" trace transitionCount)
string(JSON harness GET "${report}" artifacts harness)
string(JSON simulator GET "${report}" artifacts executable)
string(JSON vcd GET "${report}" artifacts vcd)
string(JSON result_project GET "${report}" artifacts resultProject)
string(JSON cache_hit GET "${report}" buildCache hit)
string(JSON cache_published GET "${report}" buildCache published)
if(NOT schema STREQUAL "wave-workbench.simulation-run/v1"
   OR NOT status STREQUAL "succeeded"
   OR signal_count LESS 4 OR transition_count LESS 12
   OR NOT EXISTS "${harness}" OR NOT EXISTS "${simulator}" OR NOT EXISTS "${vcd}"
   OR NOT EXISTS "${result_project}"
   OR cache_hit OR NOT cache_published)
    message(FATAL_ERROR "fixed fixture report or artifacts are incomplete: ${report}")
endif()

run_fixture(rerun_report "${OUTPUT}/include-a")
string(JSON rerun_status GET "${rerun_report}" status)
string(JSON rerun_cache_hit GET "${rerun_report}" buildCache hit)
string(JSON rerun_fingerprint GET "${rerun_report}" buildCache fingerprint)
string(JSON first_fingerprint GET "${report}" buildCache fingerprint)
string(JSON rerun_build_type ERROR_VARIABLE rerun_build_error
       TYPE "${rerun_report}" build)
file(STRINGS "${OUTPUT}/build-count.txt" build_count_lines)
list(LENGTH build_count_lines build_count)
if(NOT rerun_status STREQUAL "succeeded"
   OR NOT rerun_cache_hit
   OR NOT rerun_fingerprint STREQUAL first_fingerprint
   OR NOT rerun_build_error
   OR NOT build_count EQUAL 1)
    message(FATAL_ERROR
        "stimulus-only CLI rerun did not reuse exactly one verified model: ${rerun_report}")
endif()
file(READ "${result_project}" result_document)
string(JSON imported_trace_count LENGTH "${result_document}" importedTraces)
string(JSON imported_trace_path GET "${result_document}" importedTraces 0 path)
if(NOT imported_trace_count EQUAL 1 OR imported_trace_path STREQUAL "")
    message(FATAL_ERROR "result project did not retain its imported trace: ${result_document}")
endif()

run_fixture(changed_report "${OUTPUT}/include-b")
string(JSON changed_hit GET "${changed_report}" buildCache hit)
string(JSON changed_key GET "${changed_report}" buildCache fingerprint)
run_fixture(repeated_report "${OUTPUT}/include-b")
string(JSON repeated_hit GET "${repeated_report}" buildCache hit)
string(JSON repeated_key GET "${repeated_report}" buildCache fingerprint)
file(STRINGS "${OUTPUT}/build-count.txt" builds)
list(LENGTH builds count)
if(changed_hit OR changed_key STREQUAL first_fingerprint OR NOT repeated_hit
   OR NOT changed_key STREQUAL repeated_key OR NOT count EQUAL 2)
    message(FATAL_ERROR "Changing just CPATH must build once, then reuse the new model")
endif()
message(STATUS "CPATH A/A/B/B: miss, hit, miss, hit; ${count} builds; ${first_fingerprint} -> ${changed_key}")
