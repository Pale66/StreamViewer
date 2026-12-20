# Qt Test targets. Not part of the shipped portable package.

find_package(Qt6 6.12 REQUIRED COMPONENTS Test)

get_target_property(_qt_core_imported Qt6::Core IMPORTED_LOCATION)
if(NOT _qt_core_imported)
    get_target_property(_qt_core_imported Qt6::Core IMPORTED_LOCATION_DEBUG)
endif()
get_filename_component(QT_RUNTIME_BIN "${_qt_core_imported}" DIRECTORY)

set(STREAMTILE_TESTS
    test_platform
    test_layout
    test_quality
    test_channel
    test_channel_drag
    test_pane_drag
    test_chat_drag
    test_chat_tabs
    test_chat_runtime
    test_config
    test_components
    test_database
    test_image
    test_avatar
    test_player_manager
    test_dvr
    test_live_time
    test_log_reader
    test_preview
    test_status
)

foreach(test_name IN LISTS STREAMTILE_TESTS)
    qt_add_executable(${test_name} "${test_name}.cpp")
    # Deliberately not linking streamtile_mpv or streamtile_ui: the tests
    # cover the core and never load libmpv, which needs Vulkan and OpenGL at
    # process start.
    target_link_libraries(${test_name} PRIVATE streamtile_core Qt6::Test)

    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES
        ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${QT_RUNTIME_BIN}"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
endforeach()
