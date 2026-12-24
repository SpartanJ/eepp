#ifndef EE_UI_GRADIENTSTOPPLACEMENT_HPP
#define EE_UI_GRADIENTSTOPPLACEMENT_HPP

#include <cmath>
#include <cstddef>
#include <eepp/core/small_vector.hpp>
#include <eepp/system/color.hpp>
#include <eepp/ui/css/stylesheetlength.hpp>
#include <utility>
#include <vector>

namespace EE { namespace UI {

/** Internal: places a gradient's color stops along its length, as CSS does, and the color a
 * repeating gradient averages to. */
struct EE_API GradientStopPlacement {
	static constexpr int HintSamplesPerSide = 8;

	/** Room for a gradient with a hint, and the stops added at its ends, without allocating. */
	template <typename Stop> using ResolvedStops = SmallVector<Stop, HintSamplesPerSide * 2 + 4>;

	/** Places the stops left to be placed when drawn (see ColorStop::positioned), once the stops
	 * are normalized to the gradient's length: each at its fraction of the way between the
	 * positioned stops around it, or the gradient's start and end. */
	template <typename Stops> static void placeUnpositionedStops( Stops& stops ) {
		const std::size_t count = stops.size();
		decltype( stops[0].value ) from{};
		for ( std::size_t i = 0; i < count; ++i ) {
			// A hint is not where a color is: it neither moves the stops nor divides their run.
			if ( stops[i].hint )
				continue;
			if ( stops[i].positioned ) {
				from = stops[i].value;
				continue;
			}
			std::size_t end = i;
			while ( end < count && ( stops[end].hint || !stops[end].positioned ) )
				++end;
			const auto to = end < count ? stops[end].value : 1.f;
			for ( std::size_t j = i; j < end; ++j ) {
				if ( stops[j].hint )
					continue;
				stops[j].value = from + ( to - from ) * stops[j].value;
				stops[j].positioned = true;
			}
			i = end - 1;
		}
	}

	/** Orders normalized stops as CSS does: a positioned stop before an earlier one is at the
	 * earlier one's position; then the ones left to be placed when drawn are placed between them.
	 */
	template <typename Stops> static void orderStops( Stops& stops ) {
		bool hasMax = false;
		decltype( stops[0].value ) maxPos{};
		for ( auto& stop : stops ) {
			if ( !stop.positioned || stop.hint )
				continue;
			if ( hasMax && stop.value < maxPos )
				stop.value = maxPos;
			maxPos = stop.value;
			hasMax = true;
		}
		placeUnpositionedStops( stops );
		maxPos = {};
		for ( auto& stop : stops ) {
			if ( stop.hint )
				continue;
			if ( stop.value < maxPos )
				stop.value = maxPos;
			maxPos = stop.value;
		}
	}

	/** Replaces each hint, once the stops are ordered, with samples of the curve it gives the
	 * transition between the color stops around it: CSS mixes them in half at the hint, by
	 * progress ^ ( log( 0.5 ) / log( hint ) ). */
	template <typename Stops> static void expandHints( Stops& stops ) {
		Stops expanded;
		const std::size_t count = stops.size();
		for ( std::size_t i = 0; i < count; ++i ) {
			if ( stops[i].hint )
				continue;
			const auto& from = stops[i];
			expanded.push_back( from );
			std::size_t next = i + 1;
			while ( next < count && stops[next].hint )
				++next;
			if ( next == i + 1 || next >= count )
				continue;
			const auto& to = stops[next];
			const float span = to.value - from.value;
			if ( span < 0.00001f )
				continue;
			const float hint = ( stops[i + 1].value - from.value ) / span;
			const auto add = [&]( float progress, float mix ) {
				auto sample = to;
				sample.value = from.value + span * progress;
				const auto channel = [mix]( Uint8 a, Uint8 b ) {
					return (Uint8)( (float)a + mix * ( (float)b - (float)a ) + 0.5f );
				};
				sample.color = System::Color(
					channel( from.color.r, to.color.r ), channel( from.color.g, to.color.g ),
					channel( from.color.b, to.color.b ), channel( from.color.a, to.color.a ) );
				expanded.push_back( sample );
			};
			// At one of the stops, a hard edge there.
			if ( hint <= 0.f || hint >= 1.f ) {
				add( hint <= 0.f ? 0.f : 1.f, hint <= 0.f ? 1.f : 0.f );
				continue;
			}
			// The hint itself is a sample, with as many on each side: the middle is exact.
			const float power = std::log( 0.5f ) / std::log( hint );
			for ( int s = 1; s < HintSamplesPerSide * 2; ++s ) {
				const float side = (float)s / HintSamplesPerSide;
				const float progress =
					side <= 1.f ? hint * side : hint + ( 1.f - hint ) * ( side - 1.f );
				add( progress, std::pow( progress, power ) );
			}
		}
		stops = std::move( expanded );
	}

	/** The stops a gradient of a length in pixels is drawn with: normalized to it, in order, and
	 * with hints as the colors they stand for. */
	template <typename Stop>
	static ResolvedStops<Stop> resolveStops( const std::vector<Stop>& source, float length ) {
		ResolvedStops<Stop> stops;
		stops.reserve( source.size() );
		bool hasHints = false;
		for ( const auto& stop : source ) {
			stops.push_back( stop );
			// One placed when drawn keeps its fraction of the way between its neighbours.
			if ( stop.positioned || stop.hint )
				stops.back().value = stop.getNormalized( length );
			stops.back().unit = CSS::StyleSheetLength::Percentage;
			hasHints = hasHints || stop.hint;
		}
		orderStops( stops );
		if ( hasHints )
			expandHints( stops );
		return stops;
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
