# Copyright Contributors to the MaterialX Project
# SPDX-License-Identifier: Apache-2.0
#
# Bundle the runtime shared-library dependencies of a built executable into a
# destination directory (normally beside the executable).
#
# Some precompiled libraries use DT_RUNPATH="$ORIGIN" and depend on siblings
# that live in other directories, so the consuming executable's rpath cannot
# resolve them. Copying the whole dependency closure into one directory makes
# every "$ORIGIN" resolve to that directory.
#
# This script is intended to be invoked with `cmake -P` after the target has
# been linked (for example from a POST_BUILD command).
#
# Required -D arguments:
#   EXECUTABLE   Absolute path to the executable to inspect.
#   DESTINATION  Directory to copy the resolved libraries into.
#
# Optional -D arguments:
#   EXTRA_LIBRARIES      Additional libraries whose dependencies are resolved.
#   DIRECTORIES          Extra directories to search while resolving.
#   COPY_FILES           Files to copy unconditionally (e.g. a SONAME symlink).
#   PRE_EXCLUDE_REGEXES  Regexes applied before dependency resolution.
#   POST_EXCLUDE_REGEXES Regexes applied after dependency resolution.
#   INCLUDE_SYSTEM_LIBS  Also bundle libraries found under /usr/lib and /lib
#                        (for example the LLVM and Imath/OpenEXR runtimes).

cmake_minimum_required(VERSION 3.26)

if(NOT DEFINED EXECUTABLE OR NOT EXISTS "${EXECUTABLE}")
    message(FATAL_ERROR "BundleRuntimeDependencies: executable not found: '${EXECUTABLE}'")
endif()
if(NOT DEFINED DESTINATION OR "${DESTINATION}" STREQUAL "")
    message(FATAL_ERROR "BundleRuntimeDependencies: DESTINATION is required.")
endif()

# Libraries that are always provided by the base system and must not be bundled.
if(NOT DEFINED PRE_EXCLUDE_REGEXES OR "${PRE_EXCLUDE_REGEXES}" STREQUAL "")
    set(PRE_EXCLUDE_REGEXES
        "ld-linux.*\\.so"
        "libc\\.so.*"
        "libdl\\.so.*"
        "libm\\.so.*"
        "libpthread\\.so.*"
        "librt\\.so.*"
        "libgcc_s\\.so.*"
        "libstdc\\+\\+\\.so.*")
endif()
if(NOT DEFINED POST_EXCLUDE_REGEXES OR "${POST_EXCLUDE_REGEXES}" STREQUAL "")
    if(INCLUDE_SYSTEM_LIBS)
        # Bundle the non-platform runtime (LLVM, Imath/OpenEXR, zlib, ...) but
        # leave the window-system and GL client libraries to the host.  Those
        # are tightly coupled to the installed graphics driver, so shipping
        # copies of them is more likely to break than to help.
        set(POST_EXCLUDE_REGEXES
            ".*libX11\\.so.*"
            ".*libXext\\.so.*"
            ".*libXt\\.so.*"
            ".*libXau\\.so.*"
            ".*libxcb\\.so.*"
            ".*libSM\\.so.*"
            ".*libICE\\.so.*"
            ".*libuuid\\.so.*"
            ".*libGL\\.so.*"
            ".*libGLX\\.so.*"
            ".*libGLdispatch\\.so.*"
            ".*libOpenGL\\.so.*"
            ".*libEGL\\.so.*"
            ".*libdrm\\.so.*"
            ".*libgbm\\.so.*"
            ".*libwayland-.*"
            ".*libvulkan\\.so.*"
            ".*libcuda\\.so.*"
            ".*libnvidia-.*"
            ".*libamdgpu.*"
            ".*libhip.*"
            "^$")
        if(APPLE)
            list(APPEND POST_EXCLUDE_REGEXES
                "^/System/Library/"
                "^/usr/lib/"
                "^/lib/")
        elseif(WIN32)
            list(APPEND POST_EXCLUDE_REGEXES
                "^[a-zA-Z]:/Windows/")
        endif()
    else()
        set(POST_EXCLUDE_REGEXES
            "^/lib/"
            "^/lib64/"
            "^/usr/lib"
            "^/usr/local/lib"
            "^/System/Library/"
            "^[a-zA-Z]:/Windows/")
    endif()
endif()

# The executable searches its own directory first, so resolving its dependencies
# in place would find the libraries bundled by a previous build and never update
# them.  Resolve the dependencies of a copy in an empty directory instead, so that
# the original libraries are found.
get_filename_component(_materialx_executable_name "${EXECUTABLE}" NAME)
set(_materialx_resolve_dir "${CMAKE_CURRENT_BINARY_DIR}/bundle-resolve")
file(REMOVE_RECURSE "${_materialx_resolve_dir}")
file(COPY "${EXECUTABLE}" DESTINATION "${_materialx_resolve_dir}")

# Windows has no rpath, so libraries that the build itself places beside the
# executable can only be found by searching that directory last.
if(WIN32)
    list(APPEND DIRECTORIES "${DESTINATION}")
endif()

file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${_materialx_resolve_dir}/${_materialx_executable_name}"
    LIBRARIES ${EXTRA_LIBRARIES}
    DIRECTORIES ${DIRECTORIES}
    PRE_EXCLUDE_REGEXES ${PRE_EXCLUDE_REGEXES}
    POST_EXCLUDE_REGEXES ${POST_EXCLUDE_REGEXES}
    CONFLICTING_DEPENDENCIES_PREFIX _materialx_runtime_conflicts
    RESOLVED_DEPENDENCIES_VAR _materialx_runtime_deps
    UNRESOLVED_DEPENDENCIES_VAR _materialx_runtime_unresolved)
file(REMOVE_RECURSE "${_materialx_resolve_dir}")

foreach(_dep IN LISTS _materialx_runtime_unresolved)
    message(STATUS "BundleRuntimeDependencies: unresolved dependency '${_dep}'")
endforeach()

file(MAKE_DIRECTORY "${DESTINATION}")

# Copy explicitly requested files first so SONAME symlink chains are present
# even if dependency resolution returned the versioned real file.
foreach(_file IN LISTS COPY_FILES)
    if(EXISTS "${_file}")
        file(COPY "${_file}" DESTINATION "${DESTINATION}" FOLLOW_SYMLINK_CHAIN)
    endif()
endforeach()

set(_copied 0)
foreach(_dep IN LISTS _materialx_runtime_deps)
    file(COPY "${_dep}" DESTINATION "${DESTINATION}" FOLLOW_SYMLINK_CHAIN)
    math(EXPR _copied "${_copied} + 1")
endforeach()

message(STATUS "BundleRuntimeDependencies: copied ${_copied} runtime libraries into ${DESTINATION}")
