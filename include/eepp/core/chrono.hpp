#ifndef EE_CORE_CHRONO_HPP
#define EE_CORE_CHRONO_HPP

/** @file
 *
 * Durations, time points, clocks and their literals, without the rest of <chrono>.
 *
 * Since C++20 the whole <chrono> header also brings calendars, time zones and <format>, which makes
 * it one of the most expensive standard headers to compile. The framework headers only need the
 * basic types, so each standard library's own header for them is used when it exists, and <chrono>
 * otherwise. Include <chrono> directly to use calendars, time zones or formatting. */

#include <ratio>

// <ratio> already identified the standard library.
#if defined( __GLIBCXX__ ) && __has_include( <bits/chrono.h> )
#include <bits/chrono.h>
#elif defined( _MSVC_STL_VERSION ) && __has_include( <__msvc_chrono.hpp> )
#include <__msvc_chrono.hpp>
#elif defined( _LIBCPP_VERSION ) && __has_include( <__chrono/duration.h> ) && \
	__has_include( <__chrono/high_resolution_clock.h> ) && __has_include( <__chrono/literals.h> ) && \
	__has_include( <__chrono/steady_clock.h> ) && __has_include( <__chrono/system_clock.h> ) && \
	__has_include( <__chrono/time_point.h> )
#include <__chrono/duration.h>
#include <__chrono/high_resolution_clock.h>
#include <__chrono/literals.h>
#include <__chrono/steady_clock.h>
#include <__chrono/system_clock.h>
#include <__chrono/time_point.h>
#else
#include <chrono>
#endif

#endif
