#ifndef EE_GRAPHICS_LINESTYLE_HPP
#define EE_GRAPHICS_LINESTYLE_HPP

#include <eepp/config.hpp>

namespace EE { namespace Graphics {

/** Stroke corner treatment. Miter falls back to Bevel beyond StrokeStyle::miterLimit. */
enum class LineJoin : Uint8 { Miter, Bevel, Round };

/** Treatment of the first and last point of an open stroke. Square and Round extend the stroke
 * by half its width past the end point. */
enum class LineCap : Uint8 { Butt, Square, Round };

/** Geometry of a stroke. The stroke is centered on the path. */
struct StrokeStyle {
	//! Full stroke width, in the same units as the path (physical pixels for antialiasing).
	Float width{ 1.f };
	//! Longest miter allowed, as a multiple of half the width (the SVG definition).
	Float miterLimit{ 4.f };
	LineJoin join{ LineJoin::Miter };
	LineCap cap{ LineCap::Butt };
};

}} // namespace EE::Graphics

#endif
