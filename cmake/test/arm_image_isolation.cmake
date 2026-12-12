cmake_minimum_required(VERSION 3.20)

# A storage write, synthetic input and throwaway task stacks belong only to arm_boot.
foreach(image PRODUCTION SELFTEST)
    execute_process(COMMAND "${NM}" -C --defined-only "${${image}}"
                    OUTPUT_VARIABLE symbols COMMAND_ERROR_IS_FATAL ANY)
    foreach(probe CheckStorage CheckFileWorld RunTaskSelfCheck RunSignalFrameSelfCheck TwoLevelDemo)
        string(FIND "${symbols}" "cinux::armv7::${probe}()" found)
        if("${image}" STREQUAL "PRODUCTION" AND NOT found EQUAL -1)
            message(FATAL_ERROR "${probe} leaked into ${PRODUCTION}")
        elseif("${image}" STREQUAL "SELFTEST" AND found EQUAL -1)
            message(FATAL_ERROR "${probe} missing from ${SELFTEST}")
        endif()
    endforeach()
endforeach()
