#ifndef EE_UI_GRADIENTSTOPPLACEMENT_HPP
#define EE_UI_GRADIENTSTOPPLACEMENT_HPP

#include <cmath>
#include <cstddef>
#include <eepp/system/color.hpp>

namespace EE { namespace UI {

/** Internal: places a gradient's color stops along its length, as CSS does, and the color a
 * repeating gradient averages to. */
struct EE_API GradientStopPlacement {
	/** Places the stops left to be placed when drawn (see ColorStop::positioned), once the stops
	 * are normalized to the gradient's length: each at its fraction of the way between the
	 * positioned stops around it, or the gradient's start and end. */
	template <typename Stops> static void placeUnpositionedStops( Stops& stops ) {
		const std::size_t count = stops.size();
		for ( std::size_t i = 0; i < count; ++i ) {
			if ( stops[i].positioned )
				continue;
			std::size_t end = i;
			while ( end < count && !stops[end].positioned )
				++end;
			const auto from = i > 0 ? stops[i - 1].value : 0.f;
			const auto to = end < count ? stops[end].value : 1.f;
			for ( std::size_t j = i; j < end; ++j ) {
				stops[j].value = from + ( to - from ) * stops[j].value;
				stops[j].positioned = true;
			}
			i = end;
		}
	}

	/** Orders normalized stops as CSS does: a positioned stop before an earlier one is at the
	 * earlier one's position; then the ones left to be placed when drawn are placed between them.
	 */
	template <typename Stops> static void orderStops( Stops& stops ) {
		bool hasMax = false;
		decltype( stops[0].value ) maxPos{};
		for ( auto& stop : stops ) {
			if ( !stop.positioned )
				continue;
			if ( hasMax && stop.value < maxPos )
				stop.value = maxPos;
			maxPos = stop.value;
			hasMax = true;
		}
		placeUnpositionedStops( stops );
		for ( std::size_t i = 1; i < stops.size(); ++i )
			if ( stops[i].value < stops[i - 1].value )
				stops[i].value = stops[i - 1].value;
	}

	/** The color a repeating gradient's pattern averages to: CSS fills with it a pattern of no
	 * length, the same stops spread evenly, the mean of each band's two ends. */
	template <typename Stops> static System::Color averageStopColor( const Stops& stops ) {
		if ( stops.size() < 2 )
			return stops.empty() ? System::Color::Transparent : stops.front().color;
		float sum[4]{};
		for ( std::size_t i = 0; i + 1 < stops.size(); i++ ) {
			const System::Color& a = stops[i].color;
			const System::Color& b = stops[i + 1].color;
			sum[0] += ( (float)a.r + b.r ) * 0.5f;
			sum[1] += ( (float)a.g + b.g ) * 0.5f;
			sum[2] += ( (float)a.b + b.b ) * 0.5f;
			sum[3] += ( (float)a.a + b.a ) * 0.5f;
		}
		const float bands = (float)( stops.size() - 1 );
		return System::Color(
			(Uint8)std::round( sum[0] / bands ), (Uint8)std::round( sum[1] / bands ),
			(Uint8)std::round( sum[2] / bands ), (Uint8)std::round( sum[3] / bands ) );
	}

	/** A repeating gradient draws up to this many repeats; past them, and for a pattern under half
	 * a pixel long, it paints the average the repeats blend into. */
	static constexpr int MaxRepeats = 4096;
};

}} // namespace EE::UI

#endif
