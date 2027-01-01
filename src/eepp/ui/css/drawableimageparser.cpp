#include <eepp/graphics/circledrawable.hpp>
#include <eepp/graphics/convexshapedrawable.hpp>
#include <eepp/graphics/drawable.hpp>
#include <eepp/graphics/rectangledrawable.hpp>
#include <eepp/graphics/resourcescope.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/graphics/triangledrawable.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/luapattern.hpp>
#include <eepp/ui/css/drawableimageparser.hpp>
#include <eepp/ui/lineargradientdrawable.hpp>
#include <eepp/ui/radialgradientdrawable.hpp>
#include <eepp/ui/uiiconthememanager.hpp>
#include <eepp/ui/uinode.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>

using namespace EE::Graphics;

namespace EE { namespace UI { namespace CSS {

struct ColorStopResult {
	bool valid{ false };
	bool isHint{ false };
	//! false: placed when drawn, value being its fraction of the way between the positioned stops
	//! around it.
	bool positioned{ true };
	Color color;
	Float value{ -1.f };
	StyleSheetLength::Unit unit{ StyleSheetLength::Percentage };
	Float secondValue{ -1.f };
	StyleSheetLength::Unit secondUnit{ StyleSheetLength::Percentage };
};

static StyleSheetLength parseStyleSheetLength( const std::string& token ) {
	if ( token.empty() )
		return StyleSheetLength( -1.f, StyleSheetLength::Percentage );
	if ( token.back() == '%' ) {
		std::string num = token.substr( 0, token.size() - 1 );
		Float val;
		if ( String::fromString( val, num ) )
			return StyleSheetLength( eemax( 0.f, eemin( 100.f, val ) ),
									 StyleSheetLength::Percentage );
		return StyleSheetLength( -1.f, StyleSheetLength::Percentage );
	}
	// Handle bare numbers as percentages (CSS default for gradient stops)
	{
		Float val;
		if ( String::fromString( val, token ) )
			return StyleSheetLength( eemax( 0.f, eemin( 100.f, val ) ),
									 StyleSheetLength::Percentage );
	}
	StyleSheetLength len = StyleSheetLength::fromString( token );
	if ( len.getValue() >= 0.f )
		return len;
	return StyleSheetLength( -1.f, StyleSheetLength::Percentage );
}

/** A stop's position, its unit resolved: a percentage, or pixels. Without a node to resolve them
 * against, lengths keep their unit. */
static StyleSheetLength parseStopPosition( const std::string& token, UINode* node ) {
	StyleSheetLength length( parseStyleSheetLength( token ) );
	if ( node && length.getUnit() != StyleSheetLength::Percentage )
		length.setValue( node->convertLength( length, 0.f ), StyleSheetLength::Px );
	return length;
}

static ColorStopResult parseColorStop( const std::string& stopStr, UINode* node ) {
	ColorStopResult result;

	std::string str = String::trim( stopStr );
	if ( str.empty() )
		return result;

	// A position alone, a percentage or a length, is a transition hint
	if ( str.find( ' ' ) == std::string::npos && StyleSheetLength::isLength( str ) &&
		 ( str.back() == '%' || String::isLetter( str.back() ) ) && !Color::isColorString( str ) ) {
		const StyleSheetLength position( parseStopPosition( str, node ) );
		if ( position.getValue() >= 0.f ) {
			result.value = position.getValue();
			result.unit = position.getUnit();
			result.isHint = true;
			result.valid = true;
		}
		return result;
	}

	// Find the last whitespace that separates color from position(s)
	size_t lastSpace = std::string::npos;
	for ( size_t i = str.size(); i > 0; i-- ) {
		if ( str[i - 1] == ' ' ) {
			lastSpace = i - 1;
			break;
		}
	}

	std::string colorPart;
	std::string posPart;

	if ( lastSpace != std::string::npos ) {
		colorPart = str.substr( 0, lastSpace );
		posPart = str.substr( lastSpace + 1 );
	} else {
		if ( Color::isColorString( str ) ) {
			result.color = Color::fromString( str );
			result.valid = true;
			return result;
		}
		return result;
	}

	String::trimInPlace( posPart );
	String::trimInPlace( colorPart );

	// Try to split colorPart further for two-length stops (e.g. "red 0 10px")
	if ( !Color::isColorString( colorPart ) ) {
		size_t innerSpace = std::string::npos;
		for ( size_t i = colorPart.size(); i > 0; i-- ) {
			if ( colorPart[i - 1] == ' ' ) {
				innerSpace = i - 1;
				break;
			}
		}
		if ( innerSpace != std::string::npos ) {
			std::string altColor = colorPart.substr( 0, innerSpace );
			String::trimInPlace( altColor );
			if ( Color::isColorString( altColor ) ) {
				std::string firstPos = colorPart.substr( innerSpace + 1 );
				String::trimInPlace( firstPos );
				StyleSheetLength p1 = parseStopPosition( firstPos, node );
				StyleSheetLength p2 = parseStopPosition( posPart, node );
				result.color = Color::fromString( altColor );
				result.value = p1.getValue();
				result.unit = p1.getUnit();
				result.secondValue = p2.getValue();
				result.secondUnit = p2.getUnit();
				result.valid = true;
				return result;
			}
		}
	}

	// Try to parse the position part (single position)
	StyleSheetLength posLen = parseStopPosition( posPart, node );

	if ( Color::isColorString( colorPart ) ) {
		result.color = Color::fromString( colorPart );
		result.value = posLen.getValue();
		result.unit = posLen.getUnit();
		result.valid = true;
	} else if ( posLen.getValue() < 0.f && Color::isColorString( str ) ) {
		result.color = Color::fromString( str );
		result.valid = true;
	}

	return result;
}

/** Parses the color stops and transition hints of any gradient, from the parameter firstStop on.
 * Empty when there are fewer than two color stops. */
static std::vector<LinearGradientDrawable::ColorStop>
parseColorStops( const FunctionString::Parameters& params, size_t firstStop, UINode* node ) {
	// Parse color stops and hints
	std::vector<ColorStopResult> gradientStops;
	for ( size_t i = firstStop; i < params.size(); i++ ) {
		std::string stopParam = params[i];
		String::trimInPlace( stopParam );

		ColorStopResult stop = parseColorStop( stopParam, node );
		if ( !stop.valid )
			continue;

		gradientStops.push_back( stop );
		if ( stop.secondValue >= 0.f ) {
			ColorStopResult stop2;
			stop2.valid = true;
			stop2.color = stop.color;
			stop2.value = stop.secondValue;
			stop2.unit = stop.secondUnit;
			stop2.secondValue = -1.f;
			gradientStops.push_back( stop2 );
		}
	}

	// CSS §4.3: If a color-stop has a position that is less than
	// the specified position of any color-stop before it in the
	// list, set its position to be equal to the largest specified
	// position of any color-stop before it.  This ensures hard
	// transitions instead of accidental gradients.
	// Only positions in one unit (or 0, in any) compare here: the drawable clamps the rest
	// once the line's length is known.
	{
		Float maxPos = -1.f;
		StyleSheetLength::Unit maxUnit = StyleSheetLength::Percentage;
		bool hasMax = false;
		for ( auto& s : gradientStops ) {
			if ( s.isHint )
				continue;
			const auto comparable = [&]( Float value, StyleSheetLength::Unit unit ) {
				return unit == maxUnit || value == 0.f || maxPos == 0.f;
			};
			if ( s.value >= 0.f ) {
				if ( hasMax && s.value < maxPos && comparable( s.value, s.unit ) ) {
					s.value = maxPos;
					s.unit = maxUnit;
				} else {
					maxPos = s.value;
					maxUnit = s.unit;
					hasMax = true;
				}
			}
		}
	}

	// Need at least two color stops (hints don't count)
	{
		int colorStopCount = 0;
		for ( const auto& s : gradientStops ) {
			if ( !s.isHint )
				colorStopCount++;
		}
		if ( colorStopCount < 2 )
			return {};
	}

	// Stops stay in the order they are written: the positions given were clamped into
	// order above, and one without a position takes it from its place in the list.

	// The first color stop is at 0 and the last at 100% when they have no position, so
	// interior auto-distribution has proper boundaries.
	for ( size_t i = 0; i < gradientStops.size(); i++ ) {
		if ( gradientStops[i].isHint )
			continue;
		if ( gradientStops[i].value < 0.f ) {
			gradientStops[i].value = 0.f;
			gradientStops[i].unit = StyleSheetLength::Percentage;
		}
		break;
	}
	for ( size_t i = gradientStops.size(); i > 0; i-- ) {
		if ( gradientStops[i - 1].isHint )
			continue;
		if ( gradientStops[i - 1].value < 0.f ) {
			gradientStops[i - 1].value = 100.f;
			gradientStops[i - 1].unit = StyleSheetLength::Percentage;
		}
		break;
	}

	// Fill missing positions on color stops. Hints always have explicit
	// positions so they are left untouched.
	// A positioned stop before an earlier one is at the earlier one's position, and CSS
	// places the stops without a position after that: with every positioned stop in one
	// unit, a run starts from the largest position before it. In two units, which stop
	// that is depends on the line's length: the runs are placed when drawn.
	bool oneUnit = true;
	{
		bool hasUnit = false;
		auto unit = StyleSheetLength::Percentage;
		for ( const auto& stop : gradientStops ) {
			// A position of 0 is 0 in any unit.
			if ( stop.isHint || stop.value <= 0.f )
				continue;
			if ( !hasUnit ) {
				unit = stop.unit;
				hasUnit = true;
			} else if ( stop.unit != unit ) {
				oneUnit = false;
			}
		}
	}
	for ( size_t i = 0; i < gradientStops.size(); i++ ) {
		if ( gradientStops[i].isHint || gradientStops[i].value >= 0.f )
			continue;
		// The positioned color stops around the run of unpositioned ones: hints have a
		// position, but are not where colors are, and do not move them.
		size_t prevKnown = i;
		while ( prevKnown > 0 && ( gradientStops[prevKnown - 1].isHint ||
								   gradientStops[prevKnown - 1].value < 0.f ) )
			prevKnown--;
		size_t nextKnown = i;
		while ( nextKnown < gradientStops.size() &&
				( gradientStops[nextKnown].isHint || gradientStops[nextKnown].value < 0.f ) )
			nextKnown++;

		const bool hasEnd = nextKnown < gradientStops.size();
		Float startPos = 0.f;
		for ( size_t j = 0; j < prevKnown; j++ )
			if ( !gradientStops[j].isHint )
				startPos = eemax( startPos, gradientStops[j].value );
		Float endPos = hasEnd ? gradientStops[nextKnown].value : 100.f;
		if ( oneUnit )
			endPos = eemax( endPos, startPos );
		const auto endUnit = hasEnd ? gradientStops[nextKnown].unit : StyleSheetLength::Percentage;
		// Spread in the unit of the stops; placed when drawn where there are two.
		const bool sameUnit = oneUnit;
		// The color stops alone divide the space between them.
		size_t colorStops = 0;
		for ( size_t j = prevKnown; j < nextKnown; j++ )
			if ( !gradientStops[j].isHint )
				colorStops++;
		const Float range = static_cast<Float>( colorStops + 1 );

		size_t step = 0;
		for ( size_t j = prevKnown; j < nextKnown; j++ ) {
			if ( gradientStops[j].isHint )
				continue;
			++step;
			const Float fraction = step / range;
			const Float position = startPos + ( endPos - startPos ) * fraction;
			if ( sameUnit ) {
				gradientStops[j].value = position;
				gradientStops[j].unit = endUnit;
			} else {
				gradientStops[j].value = fraction;
				gradientStops[j].unit = StyleSheetLength::Percentage;
				gradientStops[j].positioned = false;
			}
		}

		i = nextKnown;
	}

	std::vector<LinearGradientDrawable::ColorStop> stops;
	stops.reserve( gradientStops.size() );
	for ( const auto& stop : gradientStops ) {
		// A hint goes between two color stops, one at most.
		if ( stop.isHint && ( stops.empty() || stops.back().hint ) )
			continue;
		stops.push_back( LinearGradientDrawable::ColorStop( stop.value, stop.color, stop.unit ) );
		stops.back().positioned = stop.positioned;
		stops.back().hint = stop.isHint;
	}
	if ( stops.back().hint )
		stops.pop_back();
	return stops;
}

/** A length on one axis of the box: a fraction of the box plus pixels. */
struct BoxLength {
	Float fraction{ 0.f };
	Float pixels{ 0.f };
};

/** @return false when it is not a length, or has no form as a fraction plus pixels. */
static bool parseBoxLength( std::string_view token, UINode* node, BoxLength& out ) {
	if ( !StyleSheetLength::isLength( token ) )
		return false;
	const StyleSheetLength length( token );
	if ( length.getUnit() == StyleSheetLength::Percentage ) {
		out = { length.getValue() / 100.f, 0.f };
		return true;
	}
	if ( !node ) {
		out = { 0.f, length.getValue() };
		return true;
	}
	out = { 0.f, node->convertLength( length, 0.f ) };
	if ( token.find( '%' ) != std::string_view::npos ) {
		// min(), max() and clamp() of a percentage are not linear on the box's size.
		if ( length.getUnit() != StyleSheetLength::Calc )
			return false;
		constexpr Float Probe = 1024.f;
		out.fraction = ( node->convertLength( length, Probe ) - out.pixels ) / Probe;
	}
	return true;
}

using ShapeTokens = SmallVector<std::string_view, 8>;

/** Parses a CSS <position>: one, two or four values. */
static bool parseGradientPosition( const std::string_view* tokens, size_t count, UINode* node,
								   BoxLength& x, BoxLength& y ) {
	const auto horizontal = []( std::string_view t ) { return t == "left" || t == "right"; };
	const auto vertical = []( std::string_view t ) { return t == "top" || t == "bottom"; };
	const auto parseValue = [node]( std::string_view token, BoxLength& out ) {
		if ( token == "center" )
			out = { 0.5f, 0.f };
		else if ( token == "left" || token == "top" )
			out = { 0.f, 0.f };
		else if ( token == "right" || token == "bottom" )
			out = { 1.f, 0.f };
		else
			return parseBoxLength( token, node, out );
		return true;
	};
	// A distance from the edge named before it.
	const auto parseEdge = [node]( const std::string_view* edge, BoxLength& out ) {
		if ( !parseBoxLength( edge[1], node, out ) )
			return false;
		if ( edge[0] == "right" || edge[0] == "bottom" )
			out = { 1.f - out.fraction, -out.pixels };
		return true;
	};

	x = y = { 0.5f, 0.f };
	switch ( count ) {
		case 1:
			return parseValue( tokens[0], vertical( tokens[0] ) ? y : x );
		case 2: {
			// Keywords go in any order; a length is horizontal first.
			const bool swapped = vertical( tokens[0] ) || horizontal( tokens[1] );
			const std::string_view tx = tokens[swapped ? 1 : 0];
			const std::string_view ty = tokens[swapped ? 0 : 1];
			if ( vertical( tx ) || horizontal( ty ) ||
				 ( swapped &&
				   ( StyleSheetLength::isLength( tx ) || StyleSheetLength::isLength( ty ) ) ) )
				return false;
			return parseValue( tx, x ) && parseValue( ty, y );
		}
		case 4:
			if ( horizontal( tokens[0] ) && vertical( tokens[2] ) )
				return parseEdge( tokens, x ) && parseEdge( tokens + 2, y );
			if ( vertical( tokens[0] ) && horizontal( tokens[2] ) )
				return parseEdge( tokens, y ) && parseEdge( tokens + 2, x );
			return false;
		default:
			return false;
	}
}

enum class RadialShapeResult { NotAShape, Parsed, Invalid };

/** Parses the optional first parameter of a radial gradient into the drawable:
 * [ circle | ellipse ] || [ <extent> | <length> | <length-percentage>{2} ] [ at <position> ] */
static RadialShapeResult parseRadialShape( const std::string& param, UINode* node,
										   RadialGradientDrawable& drawable ) {
	const std::string lower( String::toLower( param ) );
	ShapeTokens tokens;
	int depth = 0;
	size_t start = std::string::npos;
	for ( size_t i = 0; i <= lower.size(); ++i ) {
		const char c = i < lower.size() ? lower[i] : ' ';
		if ( depth == 0 && ( c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ) ) {
			if ( start != std::string::npos )
				tokens.push_back( std::string_view( lower ).substr( start, i - start ) );
			start = std::string::npos;
			continue;
		}
		if ( start == std::string::npos )
			start = i;
		if ( c == '(' )
			++depth;
		else if ( c == ')' )
			--depth;
	}

	const auto parseExtent = []( std::string_view token, RadialGradientDrawable::Extent& out ) {
		if ( token == "closest-side" )
			out = RadialGradientDrawable::CLOSEST_SIDE;
		else if ( token == "farthest-side" )
			out = RadialGradientDrawable::FARTHEST_SIDE;
		else if ( token == "closest-corner" )
			out = RadialGradientDrawable::CLOSEST_CORNER;
		else if ( token == "farthest-corner" )
			out = RadialGradientDrawable::FARTHEST_CORNER;
		else
			return false;
		return true;
	};

	bool circle = false;
	bool ellipse = false;
	bool hasExtent = false;
	auto extent = RadialGradientDrawable::FARTHEST_CORNER;
	size_t firstRadius = 0;
	size_t radiusCount = 0;
	size_t i = 0;
	for ( ; i < tokens.size() && tokens[i] != "at"; ++i ) {
		const std::string_view token = tokens[i];
		if ( token == "circle" || token == "ellipse" ) {
			if ( circle || ellipse )
				return RadialShapeResult::Invalid;
			( token == "circle" ? circle : ellipse ) = true;
		} else if ( parseExtent( token, extent ) ) {
			if ( hasExtent || radiusCount )
				return RadialShapeResult::Invalid;
			hasExtent = true;
		} else if ( StyleSheetLength::isLength( token ) ) {
			// Two radii go together.
			if ( hasExtent || radiusCount == 2 || ( radiusCount && firstRadius + 1 != i ) )
				return RadialShapeResult::Invalid;
			if ( radiusCount++ == 0 )
				firstRadius = i;
		} else {
			// Anything else is left to the color stops.
			return circle || ellipse || hasExtent ? RadialShapeResult::Invalid
												  : RadialShapeResult::NotAShape;
		}
	}

	if ( i < tokens.size() ) {
		BoxLength x, y;
		if ( !parseGradientPosition( tokens.data() + i + 1, tokens.size() - i - 1, node, x, y ) )
			return RadialShapeResult::Invalid;
		drawable.setCenter( { x.fraction, y.fraction }, { x.pixels, y.pixels } );
	}

	if ( radiusCount ) {
		BoxLength radii[2];
		for ( size_t r = 0; r < radiusCount; ++r ) {
			if ( !parseBoxLength( tokens[firstRadius + r], node, radii[r] ) ||
				 ( radii[r].fraction <= 0.f && radii[r].pixels < 0.f ) || radii[r].fraction < 0.f )
				return RadialShapeResult::Invalid;
		}
		// One radius is a circle's, in a length only; an ellipse has two.
		if ( radiusCount == 1 ) {
			if ( ellipse || tokens[firstRadius].find( '%' ) != std::string_view::npos )
				return RadialShapeResult::Invalid;
			circle = true;
			radii[1] = radii[0];
		} else if ( circle ) {
			return RadialShapeResult::Invalid;
		}
		drawable.setRadii( { radii[0].fraction, radii[1].fraction },
						   { radii[0].pixels, radii[1].pixels } );
	} else {
		drawable.setExtent( extent );
	}

	if ( circle )
		drawable.setShape( RadialGradientDrawable::CIRCLE );
	return RadialShapeResult::Parsed;
}

// The resolver applies the policy of the scene: the widget can be in a document of its own.
static DrawablePtr resolveDrawable( const std::string& source, UINode* node ) {
	if ( node->isWidget() ) {
		const auto* widget = node->asType<UIWidget>();
		if ( String::startsWith( source, "file:" )
				 ? !widget->canLoadFiles()
				 : ( DrawableResolver::isRemoteURL( source ) &&
					 !widget->canRequestResource( URI( source ) ) ) )
			return {};
	}
	return node->getUISceneNode()->getDrawableResolver().resolve( source );
}

DrawableImageParser::DrawableImageParser() {
	registerBaseParsers();
}

bool DrawableImageParser::exists( const std::string& name ) const {
	return mFuncs.find( name ) != mFuncs.end();
}

DrawablePtr DrawableImageParser::createDrawable( const std::string& value, const Sizef& size,
												 UINode* node ) {
	FunctionString functionType = FunctionString::parse( value );

	if ( "none" == value )
		return {};

	if ( !functionType.isEmpty() ) {
		if ( exists( functionType.getName() ) )
			return mFuncs[functionType.getName()]( functionType, size, node );
	} else if ( DrawablePtr drawable = resolveDrawable( value, node ) ) {
		return drawable;
	}

	return {};
}

std::string DrawableImageParser::urlSource( const FunctionString& function, UINode* node ) {
	const auto& params = function.getParameters();
	if ( function.getName() != "url" || params.empty() || params.front().empty() ||
		 params.front().front() == '@' )
		return {};
	if ( String::startsWith( params.front(), "data:image/" ) ) {
		// The function parser splits a data URI at its commas.
		std::string source( params.front() );
		for ( size_t i = 1; i < params.size(); i++ ) {
			source += ',';
			source += params[i];
		}
		return source;
	}
	return node->getUISceneNode()->solveRelativePath( params.front() ).toString();
}

void DrawableImageParser::addParser( const std::string& name,
									 const DrawableImageParserFunc& func ) {
	if ( exists( name ) ) {
		Log::warning(
			"DrawableImageParser::addParser: image parser function \"%s\" already exists.",
			name.c_str() );
		return;
	}

	mFuncs[name] = func;
}

void DrawableImageParser::registerBaseParsers() {
	// Shared parsing logic for linear-gradient and repeating-linear-gradient
	auto parseGradient = []( const FunctionString& functionType, UINode* node,
							 bool repeating ) -> DrawablePtr {
		const auto& params( functionType.getParameters() );
		if ( params.size() < 2 )
			return {};

		size_t paramIdx = 0;
		Float angle = 180.f; /* default: to bottom */

		// Parse direction / angle from first parameter
		std::string firstParam = params[0];
		String::toLowerInPlace( firstParam );
		String::trimInPlace( firstParam );

		if ( String::startsWith( firstParam, "to " ) ) {
			paramIdx = 1;
			if ( firstParam == "to top" ) {
				angle = 0.f;
			} else if ( firstParam == "to right" ) {
				angle = 90.f;
			} else if ( firstParam == "to bottom" ) {
				angle = 180.f;
			} else if ( firstParam == "to left" ) {
				angle = 270.f;
			} else if ( firstParam == "to top right" || firstParam == "to right top" ) {
				angle = 45.f;
			} else if ( firstParam == "to bottom right" || firstParam == "to right bottom" ) {
				angle = 135.f;
			} else if ( firstParam == "to bottom left" || firstParam == "to left bottom" ) {
				angle = 225.f;
			} else if ( firstParam == "to top left" || firstParam == "to left top" ) {
				angle = 315.f;
			}
		} else if ( !Color::isColorString( firstParam ) && !functionType.parameterWasString( 0 ) ) {
			std::string angleStr = firstParam;
			String::toLowerInPlace( angleStr );

			auto parseAngle = []( const std::string& s, Float& out ) -> bool {
				Float val;
				if ( String::endsWith( s, "deg" ) ) {
					std::string num = s.substr( 0, s.size() - 3 );
					if ( String::fromString( val, num ) ) {
						out = val;
						return true;
					}
				} else if ( String::endsWith( s, "rad" ) ) {
					std::string num = s.substr( 0, s.size() - 3 );
					if ( String::fromString( val, num ) ) {
						out = val * 180.f / EE_PI;
						return true;
					}
				} else if ( String::endsWith( s, "grad" ) ) {
					std::string num = s.substr( 0, s.size() - 4 );
					if ( String::fromString( val, num ) ) {
						out = val * 0.9f;
						return true;
					}
				} else if ( String::endsWith( s, "turn" ) ) {
					std::string num = s.substr( 0, s.size() - 4 );
					if ( String::fromString( val, num ) ) {
						out = val * 360.f;
						return true;
					}
				} else if ( String::fromString( val, s ) ) {
					out = val;
					return true;
				}
				return false;
			};

			if ( parseAngle( angleStr, angle ) ) {
				paramIdx = 1;
			}
		}

		auto stops = parseColorStops( params, paramIdx, node );
		if ( stops.size() < 2 )
			return {};

		auto drawable = makeResource<LinearGradientDrawable>(
			repeating ? Drawable::REPEATINGLINEARGRADIENT : Drawable::LINEARGRADIENT );
		drawable->setColorStops( std::move( stops ) );
		drawable->setAngle( angle );
		return drawable;
	};

	mFuncs["linear-gradient"] = [parseGradient]( const FunctionString& functionType,
												 const Sizef& /*size*/,
												 UINode* node ) -> DrawablePtr {
		return parseGradient( functionType, node, false );
	};

	mFuncs["repeating-linear-gradient"] = [parseGradient]( const FunctionString& functionType,
														   const Sizef& /*size*/,
														   UINode* node ) -> DrawablePtr {
		return parseGradient( functionType, node, true );
	};

	// Shared parsing logic for radial-gradient and repeating-radial-gradient
	auto parseRadialGradient = []( const FunctionString& functionType, UINode* node,
								   bool repeating ) -> DrawablePtr {
		const auto& params( functionType.getParameters() );
		if ( params.size() < 2 )
			return {};

		auto drawable = makeResource<RadialGradientDrawable>(
			repeating ? Drawable::REPEATINGRADIALGRADIENT : Drawable::RADIALGRADIENT );
		// An ellipse unless told otherwise, as in CSS.
		drawable->setShape( RadialGradientDrawable::ELLIPSE );
		const RadialShapeResult shape = parseRadialShape( params[0], node, *drawable );
		if ( shape == RadialShapeResult::Invalid )
			return {};

		auto stops = parseColorStops( params, shape == RadialShapeResult::Parsed ? 1 : 0, node );
		if ( stops.size() < 2 )
			return {};

		drawable->setColorStops( std::move( stops ) );
		return drawable;
	};

	mFuncs["radial-gradient"] = [parseRadialGradient]( const FunctionString& functionType,
													   const Sizef& /*size*/,
													   UINode* node ) -> DrawablePtr {
		return parseRadialGradient( functionType, node, false );
	};

	mFuncs["repeating-radial-gradient"] = [parseRadialGradient]( const FunctionString& functionType,
																 const Sizef& /*size*/,
																 UINode* node ) -> DrawablePtr {
		return parseRadialGradient( functionType, node, true );
	};

	mFuncs["circle"] = []( const FunctionString& functionType, const Sizef& size,
						   UINode* node ) -> DrawablePtr {
		if ( functionType.getParameters().size() < 1 ) {
			return {};
		}

		auto drawable = makeResource<CircleDrawable>();

		const auto& params( functionType.getParameters() );

		StyleSheetLength length( params[0] );
		drawable->setRadius( node->convertLength( length, size.getWidth() / 2.f ) );

		if ( params.size() >= 2 ) {
			drawable->setColor( Color::fromString( params[1] ) );
		}

		if ( params.size() >= 3 ) {
			std::string fillMode( String::toLower( params[2] ) );
			if ( fillMode == "line" || fillMode == "solid" || fillMode == "fill" )
				drawable->setFillMode( fillMode == "line" ? DRAW_LINE : DRAW_FILL );

			if ( params.size() >= 4 && params[3] == "smooth" )
				drawable->setSmooth( true );
		}

		drawable->setOffset( drawable->getSize() / 2.f );
		return drawable;
	};

	mFuncs["rectangle"] = []( const FunctionString& functionType, const Sizef& size,
							  UINode* node ) -> DrawablePtr {
		if ( functionType.getParameters().size() < 1 ) {
			return {};
		}

		auto drawable = makeResource<RectangleDrawable>();
		RectColors rectColors;
		std::vector<Color> colors;

		const auto& params( functionType.getParameters() );

		for ( size_t i = 0; i < params.size(); i++ ) {
			std::string param( String::toLower( params[i] ) );

			if ( param == "solid" || param == "fill" ) {
				drawable->setFillMode( DRAW_FILL );
			} else if ( String::startsWith( param, "line" ) ) {
				drawable->setFillMode( DRAW_LINE );

				std::vector<std::string> parts( String::split( param, ' ' ) );

				if ( parts.size() >= 2 ) {
					StyleSheetLength length( parts[1] );
					drawable->setLineWidth( node->convertLength( length, size.getWidth() ) );
				}
			} else if ( param.find( "º" ) != std::string::npos ) {
				String::replaceAll( param, "º", "" );
				Float floatVal;
				if ( String::fromString( floatVal, param ) ) {
					drawable->setRotation( floatVal );
				}
			} else if ( Color::isColorString( param ) ) {
				colors.push_back( Color::fromString( param ) );
			} else {
				const Int32 radius = PixelDensity::toPxFromStringI( param );

				if ( radius > 0 )
					drawable->setCorners( radius );
			}
		}

		if ( colors.size() > 0 ) {
			while ( colors.size() < 4 ) {
				colors.push_back( colors[colors.size() - 1] );
			};

			rectColors.TopLeft = colors[0];
			rectColors.BottomLeft = colors[1];
			rectColors.BottomRight = colors[2];
			rectColors.TopRight = colors[3];
			drawable->setRectColors( rectColors );
			return drawable;
		}

		return {};
	};

	mFuncs["triangle"] = []( const FunctionString& functionType, const Sizef& size,
							 UINode* node ) -> DrawablePtr {
		if ( functionType.getParameters().size() < 2 ) {
			return {};
		}

		auto drawable = makeResource<TriangleDrawable>();
		std::vector<Color> colors;
		std::vector<Vector2f> vertices;

		const auto& params( functionType.getParameters() );
		Float lineWidth = PixelDensity::dpToPx( 1.f );

		for ( size_t i = 0; i < params.size(); i++ ) {
			std::string param( String::toLower( params[i] ) );

			if ( param == "solid" || param == "fill" ) {
				drawable->setFillMode( DRAW_FILL );
			} else if ( String::startsWith( param, "line" ) ) {
				drawable->setFillMode( DRAW_LINE );
			} else if ( Color::isColorString( param ) ) {
				colors.push_back( Color::fromString( param ) );
			} else if ( !functionType.parameterWasString( i ) &&
						StyleSheetLength::isLength( param ) ) {
				lineWidth = node->convertLength( StyleSheetLength( param ), size.getWidth() );
			} else {
				std::vector<std::string> vertex( String::split( param, ',' ) );

				if ( vertex.size() == 3 ) {
					for ( size_t v = 0; v < vertex.size(); v++ ) {
						String::trimInPlace( vertex[v] );
						std::vector<std::string> coords( String::split( vertex[v], ' ' ) );

						if ( coords.size() == 2 ) {
							StyleSheetLength posX( coords[0] );
							StyleSheetLength posY( coords[1] );
							vertices.push_back(
								Vector2f( node->convertLength( posX, size.getWidth() ),
										  node->convertLength( posY, size.getHeight() ) ) );
						}
					}
				}
			}
		}

		if ( vertices.size() == 3 && !colors.empty() ) {
			drawable->setLineWidth( lineWidth );

			Triangle2f triangle;

			for ( size_t i = 0; i < 3; i++ ) {
				triangle.V[i] = vertices[i];
			}

			if ( colors.size() == 3 ) {
				drawable->setTriangleColors( colors[0], colors[1], colors[2] );
			} else {
				drawable->setColor( colors[0] );
			}

			drawable->setTriangle( triangle );
			return drawable;
		}

		return {};
	};

	mFuncs["poly"] = []( const FunctionString& functionType, const Sizef& size,
						 UINode* node ) -> DrawablePtr {
		if ( functionType.getParameters().size() < 2 ) {
			return {};
		}

		auto drawable = makeResource<ConvexShapeDrawable>();
		std::vector<Color> colors;
		std::vector<Vector2f> vertices;

		const auto& params( functionType.getParameters() );
		Float lineWidth = PixelDensity::dpToPx( 1.f );

		for ( size_t i = 0; i < params.size(); i++ ) {
			std::string param( String::toLower( params[i] ) );

			if ( param == "solid" || param == "fill" ) {
				drawable->setFillMode( DRAW_FILL );
			} else if ( String::startsWith( param, "line" ) ) {
				drawable->setFillMode( DRAW_LINE );
			} else if ( Color::isColorString( param ) ) {
				colors.push_back( Color::fromString( param ) );
			} else if ( !functionType.parameterWasString( i ) &&
						StyleSheetLength::isLength( param ) ) {
				lineWidth = node->convertLength( StyleSheetLength( param ), size.getWidth() );
			} else {
				std::vector<std::string> vertex( String::split( param, ',' ) );

				for ( size_t v = 0; v < vertex.size(); v++ ) {
					vertex[v] = String::trim( vertex[v] );
					std::vector<std::string> coords( String::split( vertex[v], ' ' ) );

					if ( coords.size() == 2 ) {
						StyleSheetLength posX( coords[0] );
						StyleSheetLength posY( coords[1] );
						vertices.push_back(
							Vector2f( node->convertLength( posX, size.getWidth() ),
									  node->convertLength( posY, size.getHeight() ) ) );
					}
				}
			}
		}

		if ( vertices.size() >= 2 && !colors.empty() ) {
			drawable->setLineWidth( lineWidth );

			for ( size_t i = 0; i < vertices.size(); i++ ) {
				drawable->addPoint( vertices[i], colors[i % colors.size()] );
			}

			return drawable;
		}

		return {};
	};

	// Each comma-delimited row contributes one texel per color. Nearest sampling keeps the
	// cells sharp when this small texture is stretched to snapped layer dimensions.
	mFuncs["pixel-grid"] = []( const FunctionString& fn, const Sizef&, UINode* node ) -> DrawablePtr {
		const auto& rows = fn.getParameters();
		constexpr size_t maxGridSize = 32;
		if ( rows.empty() || rows.size() > maxGridSize )
			return {};

		std::string key( "pixel-grid:" );
		for ( const auto& row : rows )
			key += row + ',';
		auto& scope = *node->getUISceneNode()->getResourceScope();
		if ( auto texture = scope.findTexture( key ) )
			return texture->clone();

		std::vector<Uint8> rgba;
		size_t width = 0;
		for ( const auto& row : rows ) {
			const auto cells = String::split( row, " \t\r\n" );
			if ( cells.empty() || cells.size() > maxGridSize ||
				 ( width && width != cells.size() ) )
				return {};
			width = cells.size();
			for ( const auto& cell : cells ) {
				if ( !Color::isColorString( cell ) )
					return {};
				const Color color = Color::fromString( cell );
				rgba.insert( rgba.end(), { color.r, color.g, color.b, color.a } );
			}
		}
		auto texture = TextureFactory::instance()->loadFromPixels(
			rgba.data(), static_cast<unsigned>( width ), static_cast<unsigned>( rows.size() ), 4 );
		if ( !texture )
			return {};
		texture->setFilter( Texture::Filter::Nearest );
		scope.publishLocal( key, texture );
		return texture->clone();
	};

	mFuncs["url"] = []( const FunctionString& functionType, const Sizef& /*size*/,
						UINode* node ) -> DrawablePtr {
		if ( functionType.getParameters().empty() )
			return {};
		const std::string source = urlSource( functionType, node );
		return resolveDrawable( source.empty() ? functionType.getParameters().front() : source,
								node );
	};

	mFuncs["icon"] = []( const FunctionString& functionType, const Sizef& size,
						 UINode* node ) -> DrawablePtr {
		auto* uiScene = node->getUISceneNode();
		const auto& params = functionType.getParameters();
		if ( params.size() < 2 )
			return nullptr;
		StyleSheetLength length( params[1] );
		return uiScene->findIconDrawable( params[0],
										  node->convertLength( length, size.getWidth() ) );
	};

	mFuncs["glyph"] = []( const FunctionString& functionType, const Sizef& size,
						  UINode* node ) -> DrawablePtr {
		const auto& params = functionType.getParameters();
		if ( params.size() < 3 )
			return nullptr;
		Font* font = node->getUISceneNode()->getResourceScope()->findFont( params[0] ).get();
		if ( font == nullptr )
			return nullptr;
		Uint32 codePoint = 0;
		std::string buffer( params[1] );
		Uint32 value;
		if ( functionType.parameterWasString( 2 ) ) {
			String unicodeChar = String::fromUtf8( params[2] );
			if ( !unicodeChar.empty() )
				codePoint = unicodeChar[0];
		} else if ( String::startsWith( buffer, "0x" ) ) {
			if ( String::fromString( value, buffer, 16 ) )
				codePoint = value;
		} else if ( String::fromString( value, buffer ) ) {
			codePoint = value;
		}
		Drawable* drawable =
			font->getGlyphDrawable( codePoint, node->convertLength( params[1], size.getWidth() ) );
		return drawable ? drawable->clone() : DrawablePtr{};
	};
}

}}} // namespace EE::UI::CSS
