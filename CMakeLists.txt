cmake_minimum_required(VERSION 3.13)

# Haetaan Pico SDK

include(pico_sdk_import.cmake)

project(TempHumidGuard C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

add_executable(TempHumidGuard
    main.c
    sensors/dht11.c
    )

# Asetetaan sensors-kansio näkymään #include-kutsuille
target_include_directories(TempHumidGuard PRIVATE
    .
    sensors
    )

# Linkitetään SDK:n peruskirjastot (gpio, sleep, ym.)
#Linkitetään Wi-Fi
target_link_libraries(TempHumidGuard
    pico_stdlib
    pico_cyw43_arch_lwip_threadsafe_background
)

# Otetaan USB-sarjaportti käyttöön tulostuksia varten
pico_enable_stdio_usb(TempHumidGuard 1)
pico_enable_stdio_uart(TempHumidGuard 0)

# Luodaan .uf2-tiedosto flashausta varten
pico_add_extra_outputs(TempHumidGuard)
