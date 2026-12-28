# vcpkg's x64-windows-static, plus one thing: no paths of the build machine in the libraries.
# Their assertion and log messages carry __FILE__, which would otherwise name the user's folders
# inside the released programs.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE static)
set(VCPKG_LIBRARY_LINKAGE static)

# The port's directories are known only while it is being built. Dashes rather than slashes,
# so that the shells some ports build with do not take the options for paths.
if(DEFINED PORT AND DEFINED CURRENT_BUILDTREES_DIR)
    set(VCPKG_C_FLAGS
        "-experimental:deterministic \"-pathmap:${CURRENT_BUILDTREES_DIR}=vcpkg/${PORT}\""
    )
    set(VCPKG_CXX_FLAGS "${VCPKG_C_FLAGS}")
else()
    set(VCPKG_C_FLAGS "")
    set(VCPKG_CXX_FLAGS "")
endif()
