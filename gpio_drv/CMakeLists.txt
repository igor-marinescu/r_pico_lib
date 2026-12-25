# gpio_drv - debounce filter and quadrature encoder decoder for the Pico SDK
#
# Usage in the application's CMakeLists.txt (after pico_sdk_init()):
#
#   add_subdirectory(lib/r_pico_lib)
#   target_link_libraries(my_app PRIVATE pico_stdlib gpio_drv)
#
# INTERFACE library (same style as the Pico SDK libraries): the sources are
# compiled as part of the application target.

if (NOT TARGET gpio_drv)
    add_library(gpio_drv INTERFACE)

    target_sources(gpio_drv INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/src/gpio_drv.c
    )

    target_include_directories(gpio_drv INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/include
    )

    target_link_libraries(gpio_drv INTERFACE
        pico_stdlib
        hardware_gpio
        hardware_timer
    )
endif ()
