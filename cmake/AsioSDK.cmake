# Finds Steinberg's ASIO SDK, downloading it the first time if needed (Windows only).
#
# Steinberg has offered the ASIO SDK under GPLv3 since October 2025, so the build can fetch it
# straight from steinberg.net. Only one header (common/iasiodrv.h) is used; JUCE has the rest.
#
#   mydaw_get_asio_sdk(<out-var>)
#     sets <out-var> to the folder that holds iasiodrv.h, or to "" when the SDK can't be had
#     (no internet, server down...). The caller then builds with WASAPI only - nothing fails.
#
# Settings (all optional):
#   ASIO_SDK_DIR         a copy you unzipped yourself (any folder level inside it is fine)
#   MYDAW_DOWNLOAD_ASIO  ON by default; OFF stops the download
#   ASIO_SDK_URLS        where to download from, tried in order

set(ASIO_SDK_URLS
    "https://download.steinberg.net/sdk_downloads/ASIO-SDK_2.3.4_2025-10-15.zip"
    "https://www.steinberg.net/asiosdk"
    CACHE STRING "Where to download the ASIO SDK from (tried in order)")
option(MYDAW_DOWNLOAD_ASIO "Download the ASIO SDK if it isn't in third_party/asiosdk" ON)

# Look for iasiodrv.h anywhere under <root> (zips often add an extra folder level).
function(_mydaw_find_iasiodrv root out)
    set(${out} "" PARENT_SCOPE)
    if (NOT IS_DIRECTORY "${root}")
        return()
    endif()
    file(GLOB_RECURSE hits LIST_DIRECTORIES false "${root}/iasiodrv.h")
    foreach(h IN LISTS hits)
        get_filename_component(dir "${h}" DIRECTORY)
        if (EXISTS "${dir}/asio.h")                    # the real SDK's common/ folder has both
            set(${out} "${dir}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
endfunction()

function(mydaw_get_asio_sdk out)
    # 1. a copy that's already there
    _mydaw_find_iasiodrv("${ASIO_SDK_DIR}" found)
    if (found)
        set(${out} "${found}" PARENT_SCOPE)
        return()
    endif()

    # 2. one downloaded earlier into the build folder
    set(dest "${CMAKE_BINARY_DIR}/_deps/asiosdk")
    _mydaw_find_iasiodrv("${dest}" found)
    if (found)
        set(${out} "${found}" PARENT_SCOPE)
        return()
    endif()

    set(${out} "" PARENT_SCOPE)
    if (NOT MYDAW_DOWNLOAD_ASIO)
        return()
    endif()

    # 3. download it
    set(zip "${CMAKE_BINARY_DIR}/_deps/asiosdk-download.zip")
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/_deps")
    set(ok FALSE)
    foreach(url IN LISTS ASIO_SDK_URLS)
        message(STATUS "ASIO: downloading the SDK from ${url}")
        file(REMOVE "${zip}")
        file(DOWNLOAD "${url}" "${zip}" STATUS st TLS_VERIFY ON INACTIVITY_TIMEOUT 30 TIMEOUT 300)
        list(GET st 0 code)
        if (code EQUAL 0 AND EXISTS "${zip}")
            file(SIZE "${zip}" size)
            file(READ "${zip}" magic LIMIT 4 HEX)
            if (size GREATER 10000 AND magic STREQUAL "504b0304")     # a real zip, not an error page
                set(ok TRUE)
                break()
            endif()
            message(STATUS "ASIO: that wasn't a zip file - trying the next address")
        else()
            list(GET st 1 why)
            message(STATUS "ASIO: download failed (${why})")
        endif()
    endforeach()

    if (NOT ok)
        file(REMOVE "${zip}")
        return()
    endif()

    file(REMOVE_RECURSE "${dest}")
    file(ARCHIVE_EXTRACT INPUT "${zip}" DESTINATION "${dest}")
    file(REMOVE "${zip}")
    _mydaw_find_iasiodrv("${dest}" found)
    set(${out} "${found}" PARENT_SCOPE)
endfunction()
