# Compiler and linker settings shared by every Viewport target.
# Link against viewport::options to inherit them.
include_guard(GLOBAL)

add_library(viewport_options INTERFACE)
add_library(viewport::options ALIAS viewport_options)

target_compile_features(viewport_options INTERFACE cxx_std_23)

target_compile_definitions(
    viewport_options
    INTERFACE
        UNICODE
        _UNICODE
        STRICT
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        # Minimum supported OS: Windows 10 (the 20H1-22H2 SDK family covers LTSC 2021).
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        NTDDI_VERSION=0x0A000008
)

target_compile_options(
    viewport_options
    INTERFACE
        # Conformance
        /permissive-
        /utf-8
        /volatile:iso
        # No paths of the build machine in the programs: __FILE__ (ours and that of the
        # libraries' headers) is rewritten to start at the project or at "vcpkg".
        /experimental:deterministic
        "/pathmap:${PROJECT_SOURCE_DIR}=viewport"
        "/pathmap:${VCPKG_INSTALLED_DIR}=vcpkg"
        /EHsc
        /Zc:__cplusplus
        /Zc:preprocessor
        /Zc:inline
        /Zc:throwingNew
        # Warnings: /W4 as errors, plus selected off-by-default warnings promoted to level 1.
        /W4
        /WX
        /w14242 # narrowing conversion
        /w14254 # larger bit field assigned to smaller bit field
        /w14263 # member function hides a virtual base function
        /w14265 # class with virtual functions has non-virtual destructor
        /w14287 # unsigned/negative constant mismatch
        /we4289 # loop variable used outside the loop
        /w14296 # expression is always true/false
        /w14311 # pointer truncation
        /w14545 # expression before comma evaluates to a function missing an argument list
        /w14546 # function call before comma missing argument list
        /w14547 # operator before comma has no effect
        /w14549 # operator before comma has no effect
        /w14555 # expression has no effect
        /w14619 # unknown warning number in #pragma warning
        /w14640 # thread-unsafe static member initialisation
        /w14826 # sign-extending conversion
        /w14905 # wide string literal cast to LPSTR
        /w14906 # string literal cast to LPWSTR
        /w14928 # illegal copy-initialisation
        # Third-party headers (angle brackets) are not held to our warning level.
        /external:anglebrackets
        /external:W0
        /diagnostics:caret
        # Hardening
        /sdl
        /guard:cf
        $<$<CONFIG:Release>:/Gy>
        $<$<CONFIG:Release>:/Gw>
        $<$<CONFIG:Release>:/GL>
)

target_link_options(
    viewport_options
    INTERFACE
        /guard:cf
        /DYNAMICBASE
        /HIGHENTROPYVA
        /NXCOMPAT
        /CETCOMPAT
        # Resolve the exe's own DLL imports from System32 only (blocks DLL planting next to the
        # exe, which matters because the host also runs as SYSTEM).
        /DEPENDENTLOADFLAG:0x800
        /INCREMENTAL:NO
        # The program names its debug database by file name only, not by where it was built.
        /PDBALTPATH:%_PDB%
        $<$<CONFIG:Release>:/DEBUG>
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
        $<$<CONFIG:Release>:/LTCG>
)
