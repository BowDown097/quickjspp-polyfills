cmake_minimum_required(VERSION 3.23)
project(quickjs++-polyfills LANGUAGES CXX)

if(NOT TARGET quickjs++)
    message(FATAL_ERROR "quickjs++ is not available for use by quickjs++-polyfills.")
endif()

option(QJSPP_ENABLE_ICU_POLYFILLS "Enable polyfills which have a dependency on ICU (Intl, TextEncoder)" OFF)
option(QJSPP_ENABLE_URL_POLYFILLS "Enable URL and URLSearchParams polyfills" OFF)

add_library(quickjs++-polyfills STATIC)
add_library(quickjs++::polyfills ALIAS quickjs++-polyfills)

target_sources(quickjs++-polyfills
    PRIVATE
        src/quickjs++-polyfills/navigator.cpp
    PUBLIC
        FILE_SET HEADERS FILES
            src/quickjs++-polyfills.h
            src/quickjs++-polyfills/navigator.h)

target_include_directories(quickjs++-polyfills PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<INSTALL_INTERFACE:include>)

target_link_libraries(quickjs++-polyfills PUBLIC quickjs++)

if(APPLE)
    # CoreFoundation is needed for Navigator
    target_link_libraries(quickjs++-polyfills PRIVATE "-framework CoreFoundation")

    # fix Clang incompatibility with NS_ENUM
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(quickjs++-polyfills PRIVATE -Wno-elaborated-enum-base)
    endif()
endif()

if(QJSPP_ENABLE_ICU_POLYFILLS)
    find_package(ICU REQUIRED COMPONENTS uc i18n)
    target_link_libraries(quickjs++-polyfills PUBLIC ICU::uc ICU::i18n)
    target_compile_definitions(quickjs++-polyfills PUBLIC QJSPP_ENABLE_ICU_POLYFILLS)

    target_sources(quickjs++-polyfills
        PRIVATE
            src/quickjs++-polyfills/intl.cpp
            src/quickjs++-polyfills/textencoder.cpp
        PUBLIC
            FILE_SET HEADERS FILES
                src/quickjs++-polyfills/intl.h
                src/quickjs++-polyfills/textencoder.h)
endif()

if(QJSPP_ENABLE_URL_POLYFILLS)
    find_package(ada QUIET)
    if(ada_FOUND)
        message(STATUS "Using system ada")
    else()
        include(FetchContent)
        FetchContent_Declare(ada GIT_REPOSITORY https://github.com/ada-url/ada.git GIT_TAG v4.1.1)
        FetchContent_MakeAvailable(ada)
    endif()

    target_link_libraries(quickjs++-polyfills PUBLIC ada::ada)
    target_compile_definitions(quickjs++-polyfills PUBLIC QJSPP_ENABLE_URL_POLYFILLS)

    target_sources(quickjs++-polyfills
        PRIVATE
            src/quickjs++-polyfills/url.cpp
            src/quickjs++-polyfills/urlsearchparams.cpp
        PUBLIC
            FILE_SET HEADERS FILES
                src/quickjs++-polyfills/url.h
                src/quickjs++-polyfills/urlsearchparams.h)
endif()