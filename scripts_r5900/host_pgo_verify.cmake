# The identity is a line-oriented text record, not a binary payload.
# CMake file(READ) normalises CRLF; JSON strings preserve escaped CRLF.
# Allow only CRLF -> LF, never discard or rewrite any identity field.
function(verify_host_pgo_identity schema saved trained identity expected actual)
    string(REPLACE "\r\n" "\n" saved "${saved}")
    string(REPLACE "\r\n" "\n" trained "${trained}")
    if(NOT schema STREQUAL "ps2-host-pgo-v1")
        message(FATAL_ERROR "Host PGO receipt schema differs")
    endif()
    if(NOT saved STREQUAL identity)
        message(FATAL_ERROR "Host PGO recorded training build or toolchain identity differs")
    endif()
    if(NOT trained STREQUAL identity)
        message(FATAL_ERROR "Host PGO qualified training identity differs")
    endif()
    if(NOT expected STREQUAL actual)
        message(FATAL_ERROR "Host PGO merged profile SHA-256 differs")
    endif()
endfunction()
