if(NOT DEFINED WAVE_CLI
   OR NOT DEFINED PROJECT
   OR NOT DEFINED OPERATIONS
   OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "CLI compatibility dispatch smoke is missing an input")
endif()

execute_process(
    COMMAND "${WAVE_CLI}" capabilities --pretty
    RESULT_VARIABLE capabilities_result
    OUTPUT_VARIABLE capabilities_json
    ERROR_VARIABLE capabilities_error
)
if(NOT capabilities_result EQUAL 0)
    message(FATAL_ERROR
        "wave-cli capabilities failed: ${capabilities_error}")
endif()

string(JSON command_count GET "${capabilities_json}" compatibilityCommandCount)
set(found_generate FALSE)
set(found_bridge FALSE)
math(EXPR command_last "${command_count} - 1")
foreach(command_index RANGE 0 ${command_last})
    string(JSON command_name
        GET "${capabilities_json}" compatibilityCommands ${command_index} name)
    if(command_name STREQUAL "generate"
       OR command_name STREQUAL "bridge")
        string(JSON compatibility_adapter
            GET "${capabilities_json}" compatibilityCommands ${command_index}
            compatibilityAdapter)
        string(JSON structured_output
            GET "${capabilities_json}" compatibilityCommands ${command_index}
            structuredOutput)
        if(NOT compatibility_adapter OR structured_output)
            message(FATAL_ERROR
                "${command_name} is not described as a text compatibility adapter")
        endif()
        set(found_${command_name} TRUE)
    endif()
endforeach()
if(NOT command_count EQUAL 2 OR NOT found_generate OR NOT found_bridge)
    message(FATAL_ERROR
        "capabilities omitted one or more compatibility adapters")
endif()

execute_process(
    COMMAND "${WAVE_CLI}" generate --help
    RESULT_VARIABLE help_result
    OUTPUT_VARIABLE help_output
    ERROR_VARIABLE help_error
)
if(NOT help_result EQUAL 0
   OR NOT help_output MATCHES "wave-generate")
    message(FATAL_ERROR
        "wave-cli generate --help is not discoverable: ${help_error}")
endif()

file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")

execute_process(
    COMMAND "${WAVE_CLI}" new "${OUTPUT}/quick-start.wave.json"
            "--name=CLI quick start" "--duration=80 ns"
            "--operations=${OPERATIONS}" --dry-run --pretty
    RESULT_VARIABLE quick_start_result
    OUTPUT_VARIABLE quick_start_json
    ERROR_VARIABLE quick_start_error
)
if(NOT quick_start_result EQUAL 0)
    message(FATAL_ERROR
        "Packaged quick-start operation example failed: ${quick_start_error}")
endif()
string(JSON quick_start_ok GET "${quick_start_json}" ok)
string(JSON quick_start_operation_count
    GET "${quick_start_json}" operationCount)
if(NOT quick_start_ok OR NOT quick_start_operation_count EQUAL 4)
    message(FATAL_ERROR
        "Packaged quick-start operation example returned an incomplete report")
endif()

execute_process(
    COMMAND "${WAVE_CLI}" generate "${PROJECT}" "${OUTPUT}/generated"
    RESULT_VARIABLE generate_result
    OUTPUT_VARIABLE generate_output
    ERROR_VARIABLE generate_error
)
if(NOT generate_result EQUAL 0)
    message(FATAL_ERROR
        "wave-cli generate forwarding failed: ${generate_error}")
endif()
file(GLOB generated_artifacts "${OUTPUT}/generated/*")
list(LENGTH generated_artifacts generated_count)
if(NOT generated_count EQUAL 2
   OR NOT EXISTS "${OUTPUT}/generated/Request_acknowledge.svg"
   OR NOT EXISTS "${OUTPUT}/generated/Request_acknowledge.png")
    message(FATAL_ERROR
        "wave-cli generate produced ${generated_count} files instead of two waveform images")
endif()

# The first lane in the example is a square clock. The SVG engine cannot
# enforce Qt's clip rectangle, so its path itself must fit the plot.
file(READ "${OUTPUT}/generated/Request_acknowledge.svg" full_svg)
string(REGEX MATCH [=[ d="M[^"]+"]=] clock_path "${full_svg}")
string(REGEX MATCHALL [=[[ML]-?[0-9.]+,]=] clock_points "${clock_path}")
list(LENGTH clock_points clock_count)
if(clock_count LESS 40)
    message(FATAL_ERROR "Missing clock transitions in the example SVG")
endif()
foreach(point IN LISTS clock_points)
    string(REGEX REPLACE "[ML,]" "" x "${point}")
    if(x LESS 184 OR x GREATER 1586)
        message(FATAL_ERROR "Clock escaped the SVG plot at x=${x}")
    endif()
endforeach()

function(export_example name project_json)
    file(WRITE "${OUTPUT}/${name}.wave.json" "${project_json}")
    execute_process(
        COMMAND "${WAVE_CLI}" generate "${OUTPUT}/${name}.wave.json" "${OUTPUT}/${name}"
        RESULT_VARIABLE result OUTPUT_QUIET ERROR_VARIABLE error
    )
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${name} export failed: ${error}")
    endif()
    file(READ "${OUTPUT}/${name}/Request_acknowledge.svg" svg)
    set(${name}_svg "${svg}" PARENT_SCOPE)
endfunction()

file(READ "${PROJECT}" example)
string(JSON narrow SET "${example}" scenarios 0 lanes 7 segments 0 endTick [["86000"]])
export_example(narrow "${narrow}")
if(narrow_svg MATCHES "WRITE 0x35" OR NOT full_svg MATCHES "WRITE 0x35")
    message(FATAL_ERROR "SVG did not fit transaction labels to their own segments")
endif()

string(JSON late SET "${example}" scenarios 0 markers 0 startTick [["219900"]])
string(JSON late SET "${late}" scenarios 0 markers 0 endTick [["219990"]])
export_example(late "${late}")
string(REGEX MATCH [=[<text [^>]* x="([0-9.]+)"[^>]*>Transfer</text>]=] marker_label "${late_svg}")
if(NOT marker_label OR CMAKE_MATCH_1 GREATER_EQUAL 1585)
    message(FATAL_ERROR "The last marker label must fit on the left of the marker")
endif()

string(JSON short_clock GET "${example}" scenarios 0 lanes 0)
string(JSON short_clock SET "${short_clock}" segments "[]")
string(JSON short_scene SET "${example}" scenarios 0 lanes "[${short_clock}]")
foreach(field IN ITEMS events relations markers)
    string(JSON short_scene SET "${short_scene}" scenarios 0 ${field} "[]")
endforeach()
string(JSON short_scene SET "${short_scene}" linkedResources "[]")
string(JSON short_scene SET "${short_scene}" scenarios 0 durationTick [["8000"]])
string(JSON short_scene SET "${short_scene}" clockDomains 0 phaseTick [["9000"]])
export_example(short "${short_scene}")
if(NOT short_svg MATCHES "0 ps[^<]*8 ns" OR short_svg MATCHES ">9 ns<")
    message(FATAL_ERROR "A view between major ticks must report its actual time range")
endif()

set(mixed "${OUTPUT}/mixed")
file(MAKE_DIRECTORY "${mixed}")
set(unrelated "${mixed}/Request_acknowledge.txt")
file(WRITE "${unrelated}" "design notes")
execute_process(
    COMMAND "${WAVE_CLI}" generate "${PROJECT}" "${mixed}"
    RESULT_VARIABLE mixed_result ERROR_VARIABLE mixed_error
)
if(NOT mixed_result EQUAL 0
   OR NOT EXISTS "${mixed}/Request_acknowledge.svg" OR NOT EXISTS "${mixed}/Request_acknowledge.png")
    message(FATAL_ERROR "Export to a nonempty directory failed: ${mixed_error}")
endif()
execute_process(
    COMMAND "${WAVE_CLI}" generate "${PROJECT}" "${mixed}" --images-only
    RESULT_VARIABLE images_result ERROR_VARIABLE images_error
)
file(READ "${unrelated}" retained)
if(NOT images_result EQUAL 0 OR NOT retained STREQUAL "design notes"
   OR NOT EXISTS "${mixed}/Request_acknowledge.svg" OR NOT EXISTS "${mixed}/Request_acknowledge.png")
    message(FATAL_ERROR "Image-only export failed to preserve the earlier output: ${images_error}")
endif()

foreach(command IN ITEMS unknown-command "bridge;unknown-operation")
    execute_process(COMMAND "${WAVE_CLI}" ${command} "${PROJECT}" "${OUTPUT}/invalid.json"
        RESULT_VARIABLE invalid_result)
    if(NOT invalid_result EQUAL 2 OR EXISTS "${OUTPUT}/invalid.json")
        message(FATAL_ERROR "Unexpected output for unknown command ${command}")
    endif()
endforeach()

execute_process(
    COMMAND "${WAVE_CLI}" bridge describe "${PROJECT}"
            "${OUTPUT}/workspace-manifest.json"
    RESULT_VARIABLE bridge_result
    OUTPUT_VARIABLE bridge_output
    ERROR_VARIABLE bridge_error
)
if(NOT bridge_result EQUAL 0
   OR NOT EXISTS "${OUTPUT}/workspace-manifest.json")
    message(FATAL_ERROR
        "wave-cli bridge forwarding failed: ${bridge_error}")
endif()
