# Simple test runner using plain C asserts (no framework dependency)
add_executable(cdbc_tests
    test_main.c
)
target_link_libraries(cdbc_tests PRIVATE cdbc)
target_include_directories(cdbc_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME cdbc_tests COMMAND cdbc_tests data/cdbc data)
set_tests_properties(cdbc_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

if(TARGET check-frame)
    function(check_reading name schema id bytes signal expected unit tolerance pass)
        add_test(NAME ${name} COMMAND check-frame
                 data/cdbc/${schema}.cdbc ${id} ${bytes} ${signal} ${expected} ${unit} ${tolerance})
        set_tests_properties(${name} PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
        if(NOT pass)
            set_tests_properties(${name} PROPERTIES WILL_FAIL TRUE)
        endif()
    endfunction()
    check_reading(bench_rpm bench 0x321 E02E581B7B000100 RPM 3000 rpm 0 TRUE)
    check_reading(obd_rpm obd2 0x7e8 04410c2ee0000000 RPM 3000 rpm 0 TRUE)
    check_reading(angle bench 0x321 E02E581B7B000100 SteeringAngle -12.3 deg 0.01 TRUE)
    check_reading(tolerance bench 0x321 E02E581B7B000100 VehicleSpeed 71 km/h 1 TRUE)
    check_reading(wrong_scale bench 0x321 E02E581B7B000100 RPM 12000 rpm 1 FALSE)
    check_reading(wrong_unit bench 0x321 E02E581B7B000100 VehicleSpeed 70 mph 1 FALSE)
    check_reading(wrong_mode obd2 0x7e8 04420c2ee0000000 RPM 3000 rpm 0 FALSE)
    check_reading(short_reply obd2 0x7e8 04410c2ee0 RPM 3000 rpm 0 FALSE)
    check_reading(unknown_pid obd2 0x7e8 0341220000000000 RPM 3000 rpm 0 FALSE)
endif()
