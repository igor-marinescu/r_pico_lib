# i2c_drv - non-blocking, interrupt driven I2C master driver for the Pico SDK
#
# Usage in the application's CMakeLists.txt (after pico_sdk_init()):
#
#   add_subdirectory(lib/r_pico_lib)
#   target_link_libraries(my_app PRIVATE pico_stdlib i2c_drv)
#
#   # optional compile-time options
#   target_compile_definitions(my_app PRIVATE I2C_DRV_BUFF_LEN=64)
#
# INTERFACE library (same style as the Pico SDK libraries): the sources are
# compiled as part of the application target, so its compile definitions
# also apply to the library code.

if (NOT TARGET i2c_drv)
    add_library(i2c_drv INTERFACE)

    target_sources(i2c_drv INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/src/i2c_drv.c
    )

    target_include_directories(i2c_drv INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/include
    )

    target_link_libraries(i2c_drv INTERFACE
        pico_stdlib
        hardware_i2c
        hardware_irq
        hardware_timer
    )
endif ()
