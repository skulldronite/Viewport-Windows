// A fixed PIN for test runs, so that connecting needs no typing.
//
// Set with the CMake cache variable VIEWPORT_TEST_PIN. Only the Debug builds of the two programs
// get it; in every other build it is empty and the host makes random PINs.

#pragma once

#include <string_view>

namespace viewport {

#ifdef VIEWPORT_TEST_PIN
inline constexpr std::string_view k_test_pin = VIEWPORT_TEST_PIN;
#else
inline constexpr std::string_view k_test_pin{};
#endif

} // namespace viewport
