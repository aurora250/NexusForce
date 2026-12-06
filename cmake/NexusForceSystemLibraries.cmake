if(WIN32)
    nexusforce_link_both(PUBLIC
            bcrypt cfgmgr32 Crypt32 DbgHelp iphlpapi Psapi pdh powrprof
            SetupAPI Shell32 synchronization Wbemuuid ws2_32 wsock32
    )
elseif(APPLE)
    foreach(_lib IN LISTS NEXUSFORCE_LIB_TARGETS)
        target_compile_options(${_lib} PRIVATE -Wno-deprecated-declarations)
    endforeach()
    set_target_properties(NexusForce PROPERTIES INSTALL_NAME_DIR "@rpath")
    nexusforce_link_both(PUBLIC "-framework Security")
elseif(UNIX)
    if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
        nexusforce_link_both(PUBLIC pthread execinfo devstat)
    else()
        nexusforce_link_both(PUBLIC
                atomic pthread
        )
    endif()
else()
    message(FATAL_ERROR "This system is NOT SUPPORTED!")
endif()
