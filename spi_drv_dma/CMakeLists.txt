# spi_drv_dma - non-blocking SPI transmit driver (DMA) for the Pico SDK
#
# Usage in the application's CMakeLists.txt (after pico_sdk_init()):
#
#   add_subdirectory(lib/spi_drv_dma)
#   target_link_libraries(my_app PRIVATE pico_stdlib spi_drv_dma)
#
#   # optional compile-time options
#   target_compile_definitions(my_app PRIVATE SPI_DRV_DMA_MAX_INSTANCES=1)
#
# INTERFACE library (same style as the Pico SDK libraries): the sources are
# compiled as part of the application target, so its compile definitions
# also apply to the library code.
#
# `if (NOT TARGET spi_drv_dma)` stops CMake from failing with 
# "add_library cannot create target "spi_drv_dma" because another target 
# with the same name already exists" when the library gets added twice in one 
# build. Right now nothing adds it twice, so the line is just defensive. 
# It matters once your libraries depend on each other.

if (NOT TARGET spi_drv_dma)
    add_library(spi_drv_dma INTERFACE)

    target_sources(spi_drv_dma INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/src/spi_drv_dma.c
    )

    target_include_directories(spi_drv_dma INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/include
    )

    target_link_libraries(spi_drv_dma INTERFACE
        pico_stdlib
        hardware_spi
        hardware_dma
        hardware_irq
    )
endif ()
