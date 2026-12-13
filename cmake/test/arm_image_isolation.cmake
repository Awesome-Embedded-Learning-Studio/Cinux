cmake_minimum_required(VERSION 3.20)

# A storage write, synthetic input and throwaway task stacks belong only to arm_boot.
foreach(image PRODUCTION SELFTEST)
    execute_process(COMMAND "${NM}" -C --defined-only "${${image}}"
                    OUTPUT_VARIABLE symbols COMMAND_ERROR_IS_FATAL ANY)
    foreach(probe armv7::CheckStorage armv7::CheckFileWorld armv7::RunTaskSelfCheck
                  armv7::RunSignalFrameSelfCheck armv7::RunStaticInitSelfCheck
                  armv7::RunStdlibSelfCheck armv7::TwoLevelDemo
                  test::stdlib::ThreadCases test::stdlib::FileCases)
        string(FIND "${symbols}" "cinux::${probe}()" found)
        if("${image}" STREQUAL "PRODUCTION" AND NOT found EQUAL -1)
            message(FATAL_ERROR "${probe} leaked into ${PRODUCTION}")
        elseif("${image}" STREQUAL "SELFTEST" AND found EQUAL -1)
            message(FATAL_ERROR "${probe} missing from ${SELFTEST}")
        endif()
    endforeach()
endforeach()
