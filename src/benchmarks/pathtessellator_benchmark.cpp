#include "../tests/unit_tests/utest.hpp"
#include <cmath>
#include <eepp/core/string.hpp>
#include <eepp/graphics/pathtessellator.hpp>
#include <eepp/system/clock.hpp>
#include <vector>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::System;

namespace {

/** Runs @p work until about 200 ms have passed and returns nanoseconds per call. */
template <typename Work> double nanosecondsPerCall( Work&& work ) {
	work(); // Warm the mesh capacity: later calls must not allocate.
	Clock clock;
	size_t calls = 0;
	do {
		work();
		++calls;
	} while ( clock.getElapsedTime().asMilliseconds() < 200 );
	return clock.getElapsedTime().asMicroseconds() * 1000.0 / calls;
}

std::vector<Vector2f> chartLikePolyline( size_t count ) {
	// Pixel-reduced chart data: x advances about one pixel, y is noisy with spikes.
	std::vector<Vector2f> points;
	points.reserve( count );
	for ( size_t i = 0; i < count; ++i ) {
		const float x = static_cast<float>( i ) * 1.2f;
		const float y = 300.f + 120.f * std::sin( i * 0.05f ) + 30.f * std::sin( i * 1.7f ) +
						( i % 97 == 0 ? 90.f : 0.f );
		points.emplace_back( x, y );
	}
	return points;
}

} // namespace

UTEST( Benchmark, PathTessellatorStroke ) {
	PathMesh mesh;
	for ( size_t count : { 16u, 64u, 256u, 4096u, 100000u } ) {
		const auto points = chartLikePolyline( count );
		for ( float width : { 1.f, 2.f, 8.f } ) {
			for ( bool antialias : { false, true } ) {
				for ( LineJoin join : { LineJoin::Miter, LineJoin::Round } ) {
					StrokeStyle style;
					style.width = width;
					style.join = join;
					TessellationOptions options;
					options.antialias = antialias;
					const double ns = nanosecondsPerCall( [&] {
						mesh.clear();
						PathTessellator::strokePolyline( mesh, points.data(), points.size(), false,
														 style, Color::White, options );
					} );
					const size_t bytes =
						mesh.positions.size() * ( sizeof( Vector2f ) + sizeof( Color ) ) +
						mesh.indices.size() * sizeof( Uint32 );
					UTEST_PRINT_INFO(
						String::format( "stroke %6zu pts w%-3g %-5s %-5s %8.2f ns/pt  %6.2f "
										"verts/pt %6.2f idx/pt  %8zu bytes",
										count, width, antialias ? "aa" : "hard",
										join == LineJoin::Miter ? "miter" : "round", ns / count,
										mesh.positions.size() / double( count ),
										mesh.indices.size() / double( count ), bytes )
							.c_str() );
				}
			}
		}
	}
}

UTEST( Benchmark, PathTessellatorShapes ) {
	PathMesh mesh;
	for ( float radius : { 4.f, 6.f, 24.f, 200.f } ) {
		const double fill = nanosecondsPerCall( [&] {
			mesh.clear();
			PathTessellator::fillCircle( mesh, { 300, 300 }, radius, Color::White );
		} );
		const size_t fillVertices = mesh.positions.size();
		const double ring = nanosecondsPerCall( [&] {
			mesh.clear();
			PathTessellator::strokeCircle( mesh, { 300, 300 }, radius, 1.f, Color::White );
		} );
		UTEST_PRINT_INFO( String::format( "circle r%-4g fill %7.1f ns (%zu verts)  ring 1px "
										  "%7.1f ns (%zu verts)",
										  radius, fill, fillVertices, ring, mesh.positions.size() )
							  .c_str() );
	}
	const double rounded = nanosecondsPerCall( [&] {
		mesh.clear();
		PathTessellator::fillRoundedRect( mesh, Rectf( 10, 10, 210, 42 ), 6.f, Color::White );
	} );
	UTEST_PRINT_INFO( String::format( "rounded rect 200x32 r6 fill %7.1f ns (%zu verts)", rounded,
									  mesh.positions.size() )
						  .c_str() );
	// Thousands of radio-sized controls appended into one mesh, as one batch would hold them.
	const double radios = nanosecondsPerCall( [&] {
		mesh.clear();
		for ( int i = 0; i < 1000; ++i ) {
			const Vector2f center( 10.f + ( i % 40 ) * 20.f, 10.f + ( i / 40 ) * 20.f );
			PathTessellator::strokeCircle( mesh, center, 6.f, 1.f, Color::White );
			PathTessellator::fillCircle( mesh, center, 4.f, Color::White );
		}
	} );
	UTEST_PRINT_INFO( String::format( "1000 radio buttons (ring + dot) %8.1f us, %zu verts, %zu "
									  "indices",
									  radios / 1000.0, mesh.positions.size(), mesh.indices.size() )
						  .c_str() );
}
