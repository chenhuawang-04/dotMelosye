cmake_minimum_required(VERSION 3.28)

project(MelosyneFormat
    VERSION 0.1.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MELOSYNE_FORMAT_BUILD_TESTS "Build MelosyneFormat test suite" ON)

add_library(melosyne_format STATIC
    src/core/binary.cpp
    src/mair/validation.cpp
    src/mair/reader.cpp
    src/mair/writer.cpp
    src/msir/validation.cpp
    src/msir/reader.cpp
    src/msir/writer.cpp
    src/miir/validation.cpp
    src/miir/reader.cpp
    src/miir/writer.cpp
    src/mmir/validation.cpp
    src/mmir/reader.cpp
    src/mmir/writer.cpp
)

add_library(Melosyne::Format ALIAS melosyne_format)

target_include_directories(melosyne_format
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(melosyne_format PUBLIC cxx_std_23)

if(MSVC)
    target_compile_options(melosyne_format PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(melosyne_format PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

if(MELOSYNE_FORMAT_BUILD_TESTS)
    include(CTest)
    if(BUILD_TESTING)
        add_executable(melosyne_format_mair_test
            tests/mair_format_test.cpp
        )
        target_link_libraries(melosyne_format_mair_test PRIVATE Melosyne::Format)
        if(MSVC)
            target_compile_options(melosyne_format_mair_test PRIVATE /W4 /WX /permissive-)
        else()
            target_compile_options(melosyne_format_mair_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()

        add_test(
            NAME melosyne_format.mair_format
            COMMAND melosyne_format_mair_test
        )

        add_executable(melosyne_format_msir_test
            tests/msir_format_test.cpp
        )
        target_link_libraries(melosyne_format_msir_test PRIVATE Melosyne::Format)
        if(MSVC)
            target_compile_options(melosyne_format_msir_test PRIVATE /W4 /WX /permissive-)
        else()
            target_compile_options(melosyne_format_msir_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()

        add_test(
            NAME melosyne_format.msir_format
            COMMAND melosyne_format_msir_test
        )

        add_executable(melosyne_format_audio_synthesis_roundtrip_test
            tests/audio_synthesis_roundtrip_test.cpp
        )
        target_link_libraries(melosyne_format_audio_synthesis_roundtrip_test PRIVATE Melosyne::Format)
        if(MSVC)
            target_compile_options(melosyne_format_audio_synthesis_roundtrip_test PRIVATE /W4 /WX /permissive-)
        else()
            target_compile_options(melosyne_format_audio_synthesis_roundtrip_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()

        add_test(
            NAME melosyne_format.audio_synthesis_roundtrip
            COMMAND melosyne_format_audio_synthesis_roundtrip_test
        )

        add_executable(melosyne_format_miir_test
            tests/miir_format_test.cpp
        )
        target_link_libraries(melosyne_format_miir_test PRIVATE Melosyne::Format)
        if(MSVC)
            target_compile_options(melosyne_format_miir_test PRIVATE /W4 /WX /permissive-)
        else()
            target_compile_options(melosyne_format_miir_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()

        add_test(
            NAME melosyne_format.miir_format
            COMMAND melosyne_format_miir_test
        )

        add_executable(melosyne_format_image_synthesis_roundtrip_test
            tests/image_synthesis_roundtrip_test.cpp
        )
        target_link_libraries(melosyne_format_image_synthesis_roundtrip_test PRIVATE Melosyne::Format)
        if(MSVC)
            target_compile_options(melosyne_format_image_synthesis_roundtrip_test PRIVATE /W4 /WX /permissive-)
        else()
            target_compile_options(melosyne_format_image_synthesis_roundtrip_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()

        add_test(
            NAME melosyne_format.image_synthesis_roundtrip
            COMMAND melosyne_format_image_synthesis_roundtrip_test
        )

        add_executable(melosyne_format_mmir_test
            tests/mmir_format_test.cpp
        )
        target_link_libraries(melosyne_format_mmir_test PRIVATE Melosyne::Format)
        if(MSVC)
            target_compile_options(melosyne_format_mmir_test PRIVATE /W4 /WX /permissive-)
        else()
            target_compile_options(melosyne_format_mmir_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()

        add_test(
            NAME melosyne_format.mmir_format
            COMMAND melosyne_format_mmir_test
        )

        add_executable(melosyne_format_sprite_anim_synthesis_roundtrip_test
            tests/sprite_anim_synthesis_roundtrip_test.cpp
        )
        target_link_libraries(melosyne_format_sprite_anim_synthesis_roundtrip_test PRIVATE Melosyne::Format)
        if(MSVC)
            target_compile_options(melosyne_format_sprite_anim_synthesis_roundtrip_test PRIVATE /W4 /WX /permissive-)
        else()
            target_compile_options(melosyne_format_sprite_anim_synthesis_roundtrip_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()

        add_test(
            NAME melosyne_format.sprite_anim_synthesis_roundtrip
            COMMAND melosyne_format_sprite_anim_synthesis_roundtrip_test
        )
    endif()
endif()
