if(NOT DIR OR NOT IS_DIRECTORY "${DIR}")
    message(FATAL_ERROR "set LAZARUS_ICON_DIR to a directory of PNGs (cmake -DLAZARUS_ICON_DIR=... <build-dir>)")
endif()
