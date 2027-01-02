#include "cssfunctionbounds.hpp"
#include <atomic>
#include <bit>
#include <eepp/core/string.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/css/shorthanddefinition.hpp>
#include <eepp/ui/css/stylesheetlength.hpp>
#include <eepp/ui/css/stylesheetproperty.hpp>
#include <eepp/ui/css/stylesheetselectorrule.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/uihelper.hpp>
#include <eepp/ui/uinode.hpp>

namespace EE { namespace UI { namespace CSS {

static bool isDataPropertyName( std::string_view name ) {
	return String::istartsWith( String::trim( name ), "data-" );
}

StyleSheetProperty::StyleSheetProperty() :
	mSpecificity( 0 ), mVolatile( false ), mImportant( false ) {}

StyleSheetProperty::StyleSheetProperty( const PropertyDefinition* definition,
										const std::string& value, const Uint32& index,
										bool trimValue, bool cachedProperty ) :
	mNameHash( definition->getId() ),
	mIndex( index ),
	mValue( trimValue ? String::trim( value ) : value ),
	mValueHash( String::hash( mValue ) ),
	mSpecificity( 0 ),
	mVolatile( false ),
	mImportant( false ),
	mIsVarValue( false ),
	mCachedProperty( cachedProperty ),
	mPropertyDefinition( definition ),
	mShorthandDefinition( NULL ) {
	if ( trimValue )
		cleanValue();
	checkImportant();
	createIndexed();
	checkVars();
}

StyleSheetProperty::StyleSheetProperty( bool isVolatile, const PropertyDefinition* definition,
										const std::string& value, const Int64& /*specificity*/,
										const Uint32& index ) :
	mNameHash( definition->getId() ),
	mIndex( index ),
	mValue( String::trim( value ) ),
	mValueHash( String::hash( mValue ) ),
	mSpecificity( 0 ),
	mVolatile( isVolatile ),
	mImportant( false ),
	mIsVarValue( false ),
	mPropertyDefinition( definition ),
	mShorthandDefinition( NULL ) {
	cleanValue();
	checkImportant();
	checkVars();
}

StyleSheetProperty::StyleSheetProperty( const std::string& name, const std::string& value,
										bool trimValue, const Int64& specificity,
										const Uint32& index ) :
	mName( String::toLower( String::trim( name ) ) ),
	mNameHash( String::hash( mName ) ),
	mIndex( index ),
	mValue( trimValue ? String::trim( value ) : value ),
	mValueHash( String::hash( mValue ) ),
	mSpecificity( specificity ),
	mVolatile( false ),
	mImportant( false ),
	mIsVarValue( false ),
	mPropertyDefinition( StyleSheetSpecification::instance()->getProperty( mName ) ),
	mShorthandDefinition( NULL == mPropertyDefinition
							  ? StyleSheetSpecification::instance()->getShorthand( mName )
							  : NULL ) {
	cleanValue();
	checkImportant();
	createIndexed();
	checkVars();

	if ( NULL == mShorthandDefinition && NULL == mPropertyDefinition &&
		 !String::startsWith( mName, "-" ) && !isDataPropertyName( mName ) ) {
		Log::warning( "Property \"%s\" is not defined!", mName );
	}
}

StyleSheetProperty::StyleSheetProperty( const std::string& name, const std::string& value,
										const Int64& specificity, bool isVolatile,
										const Uint32& index ) :
	mName( String::toLower( String::trim( name ) ) ),
	mNameHash( String::hash( mName ) ),
	mIndex( index ),
	mValue( String::trim( value ) ),
	mValueHash( String::hash( mValue ) ),
	mSpecificity( specificity ),
	mVolatile( isVolatile ),
	mImportant( false ),
	mIsVarValue( false ),
	mPropertyDefinition( StyleSheetSpecification::instance()->getProperty( mName ) ),
	mShorthandDefinition( NULL == mPropertyDefinition
							  ? StyleSheetSpecification::instance()->getShorthand( mName )
							  : NULL ) {
	cleanValue();
	checkImportant();
	createIndexed();
	checkVars();

	if ( NULL == mShorthandDefinition && NULL == mPropertyDefinition &&
		 !isDataPropertyName( mName ) ) {
		Log::warning( "Property \"%s\" is not defined!", mName );
	}
}

Uint32 StyleSheetProperty::getId() const {
	return NULL != mPropertyDefinition
			   ? mPropertyDefinition->getId()
			   : ( NULL != mShorthandDefinition ? mShorthandDefinition->getId() : mNameHash );
}

PropertyId StyleSheetProperty::getPropertyId() const {
	return mPropertyDefinition ? mPropertyDefinition->getPropertyId() : PropertyId::Invalid;
}

ShorthandId StyleSheetProperty::getShorthandId() const {
	return mShorthandDefinition ? mShorthandDefinition->getShorthandId() : ShorthandId::Invalid;
}

const std::string& StyleSheetProperty::getName() const {
	if ( !mName.empty() )
		return mName;
	if ( nullptr != mPropertyDefinition )
		return mPropertyDefinition->getName();
	if ( nullptr != mShorthandDefinition )
		return mShorthandDefinition->getName();
	return mName;
}

const std::string& StyleSheetProperty::getValue() const {
	return mValue;
}

const std::string& StyleSheetProperty::value() const {
	return mValue;
}

const Int64& StyleSheetProperty::getSpecificity() const {
	return mSpecificity;
}

void StyleSheetProperty::setSpecificity( const Int64& specificity ) {
	mSpecificity = specificity;
	if ( mImportant )
		mSpecificity += StyleSheetSelectorRule::SpecificityImportant;
}

bool StyleSheetProperty::isEmpty() const {
	return mName.empty() && nullptr == mPropertyDefinition && nullptr == mShorthandDefinition;
}

void StyleSheetProperty::setName( const std::string& name ) {
	mName = name;
	mNameHash = String::hash( mName );
}

void StyleSheetProperty::setValue( const std::string& value, bool updateHash ) {
	mValue = value;
	forgetParsed();
	if ( updateHash )
		mValueHash = String::hash( value );
	mIsVarValue = false;
	mIsLightDarkValue = false;
	// A string given whole in quotes means the string, as when the property is declared, also
	// once a var() has substituted it.
	cleanValue();
	createIndexed();
	checkVars();
}

bool StyleSheetProperty::isVolatile() const {
	return mVolatile;
}

void StyleSheetProperty::setVolatile( bool isVolatile ) {
	mVolatile = isVolatile;
}

bool StyleSheetProperty::operator==( const StyleSheetProperty& property ) const {
	return mNameHash == property.mNameHash && mValueHash == property.mValueHash;
}

bool StyleSheetProperty::operator!=( const StyleSheetProperty& property ) const {
	return mNameHash != property.mNameHash || mValueHash != property.mValueHash;
}

bool StyleSheetProperty::hasSameResolutionSource( const StyleSheetProperty& property ) const {
	if ( mName != property.mName || mNameHash != property.mNameHash || mValue != property.mValue ||
		 mValueHash != property.mValueHash || mSpecificity != property.mSpecificity ||
		 mIndex != property.mIndex || mVolatile != property.mVolatile ||
		 mDeclarationOrder != property.mDeclarationOrder || mImportant != property.mImportant ||
		 mIsVarValue != property.mIsVarValue || mIsLightDarkValue != property.mIsLightDarkValue ||
		 mCachedProperty != property.mCachedProperty ||
		 mPropertyDefinition != property.mPropertyDefinition ||
		 mShorthandDefinition != property.mShorthandDefinition ||
		 mIndexedProperty.size() != property.mIndexedProperty.size() )
		return false;

	for ( size_t i = 0; i < mIndexedProperty.size(); ++i ) {
		if ( !mIndexedProperty[i].hasSameResolutionSource( property.mIndexedProperty[i] ) )
			return false;
	}

	return true;
}

const String::HashType& StyleSheetProperty::getNameHash() const {
	return mNameHash;
}

void StyleSheetProperty::checkImportant() {
	// A value that was one quoted string is its text, decoded: nothing follows it to mark it
	// important, even text ending in "!important".
	if ( mIsLiteralString )
		return;
	if ( String::endsWith( mValue, "!important" ) ) {
		mImportant = true;
		mSpecificity += StyleSheetSelectorRule::SpecificityImportant;
		mValue = String::trim( mValue.substr( 0, mValue.size() - 10 /*!important*/ ) );
		mValueHash = String::hash( mValue );
		forgetParsed();
	}
}

void StyleSheetProperty::createIndexed() {
	if ( NULL != mPropertyDefinition && mPropertyDefinition->isIndexed() ) {
		mIndexedProperty.clear();
		auto splitValues = String::split( getValue(), ",", "", "(\"" );
		if ( !splitValues.empty() ) {
			for ( size_t i = 0; i < splitValues.size(); i++ ) {
				StyleSheetProperty index( mVolatile, mPropertyDefinition, splitValues[i],
										  mSpecificity, i );
				mIndexedProperty.emplace_back( std::move( index ) );
			}
		}
	}
}

void StyleSheetProperty::checkVars() {
	mVarCacheSize = 0;
	mIsVarValue = false;
	// var(--name, fallback): the fallback is everything after the first comma, commas included,
	// as a list of layers has. One that is only another var() offers that one's candidates.
	auto varToVal = []( auto&& self, VariableFunctionCache& varCache,
						std::string_view varDef ) -> void {
		const auto open = varDef.find( '(' );
		if ( open == std::string_view::npos || varDef.back() != ')' )
			return;
		const std::string_view parameters = varDef.substr( open + 1, varDef.size() - open - 2 );
		std::size_t comma = std::string_view::npos;
		int depth = 0;
		char quote = 0;
		for ( std::size_t i = 0; i < parameters.size() && comma == std::string_view::npos; ++i ) {
			const char c = parameters[i];
			if ( quote ) {
				if ( c == '\\' )
					++i;
				else if ( c == quote )
					quote = 0;
			} else if ( c == '"' || c == '\'' ) {
				quote = c;
			} else if ( c == '(' ) {
				++depth;
			} else if ( c == ')' ) {
				--depth;
			} else if ( c == ',' && depth == 0 ) {
				comma = i;
			}
		}
		const std::string_view name = String::trim( parameters.substr( 0, comma ), " \t\n\r\f\v" );
		if ( String::startsWith( name, "--" ) )
			varCache.addVariable( name );
		else if ( String::startsWith( name, "var(" ) )
			self( self, varCache, name );
		else
			return;
		if ( comma == std::string_view::npos )
			return;
		const std::string_view fallback =
			String::trim( parameters.substr( comma + 1 ), " \t\n\r\f\v" );
		if ( fallback.empty() )
			return;
		// A single quoted fallback keeps its quotes, its escapes kept as they are: the style
		// gives it without them, as a parameter is, but where it is the whole string value.
		if ( CSSFunctionBounds::isWholeQuoted( fallback ) ) {
			varCache.addVariable( fallback );
			return;
		}
		if ( String::startsWith( fallback, "var(" ) &&
			 CSSFunctionBounds::findFunctionEnd( std::string( fallback ), 0 ) ==
				 fallback.size() - 1 )
			self( self, varCache, fallback );
		else
			varCache.addVariable( fallback );
	};

	std::string::size_type tokenStart = 0;

	while ( true ) {
		tokenStart = mIsLiteralString
						 ? std::string::npos
						 : CSSFunctionBounds::findFunction( mValue, "var(", tokenStart );
		if ( tokenStart != std::string::npos ) {
			const std::string::size_type tokenEnd =
				CSSFunctionBounds::findFunctionEnd( mValue, tokenStart );
			if ( tokenEnd != std::string::npos ) {
				mIsVarValue = true;
				if ( mVarCacheSize >= mVarCache.size() )
					mVarCache.emplace_back();
				VariableFunctionCache& variableFuncCache = mVarCache[mVarCacheSize++];
				variableFuncCache.clear();
				variableFuncCache.definition.assign( mValue, tokenStart,
													 tokenEnd + 1 - tokenStart );
				varToVal( varToVal, variableFuncCache, variableFuncCache.definition );
				tokenStart = tokenEnd;
			} else {
				break;
			}
		} else {
			break;
		}
	};

	mIsLightDarkValue = !mIsLiteralString && CSSFunctionBounds::findFunction(
												 mValue, "light-dark(" ) != std::string::npos;
}

std::string StyleSheetProperty::asString( const std::string& defaultValue ) const {
	return mValue.empty() ? defaultValue : mValue;
}

int StyleSheetProperty::asInt( int defaultValue ) const {
	return asType<int>( defaultValue );
}

unsigned int StyleSheetProperty::asUint( unsigned int defaultValue ) const {
	return asType<unsigned int>( defaultValue );
}

double StyleSheetProperty::asDouble( double defaultValue ) const {
	return asType<double>( defaultValue );
}

float StyleSheetProperty::asFloat( float defaultValue ) const {
	return asType<float>( defaultValue );
}

long long StyleSheetProperty::asLlong( long long defaultValue ) const {
	return asType<long long>( defaultValue );
}

unsigned long long StyleSheetProperty::asUllong( unsigned long long defaultValue ) const {
	return asType<unsigned long long>( defaultValue );
}

bool StyleSheetProperty::asBool( bool defaultValue ) const {
	if ( mValue.empty() )
		return defaultValue;

	// only look at first char
	char first = mValue[0];

	// 1*, t* (true), T* (True), y* (yes), Y* (YES)
	return ( first == '1' || first == 't' || first == 'T' || first == 'y' || first == 'Y' );
}

Color StyleSheetProperty::asColor() const {
	// Only these are the same whenever they are read: a name may be registered again as another
	// color (see Color::registerColor()), and a function may be given one.
	if ( mValue.empty() || mValue[0] != '#' )
		return Color::fromString( mValue );
	if ( mParsed != Parsed::Color ) {
		mParsedBits = Color::fromString( mValue ).getValue();
		mParsed = Parsed::Color;
	}
	return Color( static_cast<Uint32>( mParsedBits ) );
}

Float StyleSheetProperty::asDpDimension( const std::string& defaultValue ) const {
	return PixelDensity::toDpFromString( asString( defaultValue ) );
}

int StyleSheetProperty::asDpDimensionI( const std::string& defaultValue ) const {
	return PixelDensity::toDpFromStringI( asString( defaultValue ) );
}

Uint32 StyleSheetProperty::asDpDimensionUint( const std::string& defaultValue ) const {
	int attrInt = asDpDimensionI( defaultValue );

	return attrInt >= 0 ? attrInt : 0;
}

static OriginPoint toOriginPoint( std::string val ) {
	String::toLowerInPlace( val );

	if ( "center" == val ) {
		return OriginPoint::OriginCenter;
	} else if ( "topleft" == val ) {
		return OriginPoint::OriginTopLeft;
	} else {
		std::vector<std::string> parts = String::split( val, ' ' );

		if ( parts.size() == 2 ) {
			Float x = 0;
			Float y = 0;

			bool Res1 = String::fromString( x, String::trim( parts[0] ) );
			bool Res2 = String::fromString( y, String::trim( parts[1] ) );

			if ( Res1 && Res2 ) {
				return OriginPoint( x, y );
			}
		}
	}

	return OriginPoint::OriginCenter;
}

static BlendMode toBlendMode( std::string val ) {
	String::toLowerInPlace( val );

	BlendMode blendMode;

	if ( val == "add" )
		blendMode = BlendMode::Add();
	else if ( val == "alpha" )
		blendMode = BlendMode::Alpha();
	else if ( val == "multiply" )
		blendMode = BlendMode::Multiply();
	else if ( val == "none" )
		blendMode = BlendMode::None();

	return blendMode;
}

OriginPoint StyleSheetProperty::asOriginPoint() const {
	return toOriginPoint( mValue );
}

BlendMode StyleSheetProperty::asBlendMode() const {
	return toBlendMode( mValue );
}

Vector2f StyleSheetProperty::asDpDimensionVector2f( const Vector2f& defaultValue ) const {
	if ( !mValue.empty() ) {
		Vector2f vector;
		auto xySplit = String::split( mValue, ' ', true );

		if ( xySplit.size() == 2 ) {
			vector.x = PixelDensity::toDpFromString( xySplit[0] );
			vector.y = PixelDensity::toDpFromString( xySplit[1] );
			return vector;
		} else if ( xySplit.size() == 1 ) {
			vector.x = vector.y = PixelDensity::toDpFromString( xySplit[0] );
			return vector;
		}
	}

	return defaultValue;
}

Vector2i StyleSheetProperty::asDpDimensionVector2i( const Vector2i& defaultValue ) const {
	Vector2f v( asDpDimensionVector2f( Vector2f( defaultValue.x, defaultValue.y ) ) );
	return Vector2i( v.x, v.y );
}

Vector2f StyleSheetProperty::asDpDimensionSizef( const Sizef& defaultValue ) const {
	Vector2f v( asDpDimensionVector2f( defaultValue ) );
	return Sizef( v.x, v.y );
}

Vector2i StyleSheetProperty::asDpDimensionSizei( const Sizei& defaultValue ) const {
	Vector2i v( asDpDimensionVector2i( defaultValue ) );
	return Sizei( v.x, v.y );
}

Vector2f StyleSheetProperty::asVector2f( const Vector2f& defaultValue ) const {
	if ( !mValue.empty() ) {
		Vector2f vector;
		auto xySplit = String::split( mValue, ' ', true );

		if ( xySplit.size() == 2 ) {
			Float val;

			vector.x = String::fromString( val, String::trim( xySplit[0] ) ) ? val : defaultValue.x;
			vector.y = String::fromString( val, String::trim( xySplit[1] ) ) ? val : defaultValue.y;

			return vector;
		} else if ( xySplit.size() == 1 ) {
			Float val;

			vector.x = vector.y = String::fromString( val, xySplit[0] ) ? val : defaultValue.x;

			return vector;
		}
	}

	return defaultValue;
}

Vector2i StyleSheetProperty::asVector2i( const Vector2i& defaultValue ) const {
	if ( !mValue.empty() ) {
		Vector2i vector;
		auto xySplit = String::split( mValue, ' ', true );

		if ( xySplit.size() == 2 ) {
			int val;

			vector.x = String::fromString( val, String::trim( xySplit[0] ) ) ? val : defaultValue.x;
			vector.y = String::fromString( val, String::trim( xySplit[1] ) ) ? val : defaultValue.y;

			return vector;
		} else if ( xySplit.size() == 1 ) {
			int val;

			vector.x = vector.y = String::fromString( val, xySplit[0] ) ? val : defaultValue.x;

			return vector;
		}
	}

	return defaultValue;
}

Sizef StyleSheetProperty::asSizef( const Sizef& defaultValue ) const {
	return Sizef( asVector2f( defaultValue ) );
}

Sizei StyleSheetProperty::asSizei( const Sizei& defaultValue ) const {
	return Sizei( asVector2i( defaultValue ) );
}

Rect StyleSheetProperty::asRect( const Rect& defaultValue ) const {
	if ( !mValue.empty() ) {
		Rect rect( defaultValue );

		auto ltrbSplit = String::split( mValue, ' ', true );

		if ( ltrbSplit.size() == 4 ) {
			rect.Left = PixelDensity::toDpFromStringI( ltrbSplit[0] );
			rect.Top = PixelDensity::toDpFromStringI( ltrbSplit[1] );
			rect.Right = PixelDensity::toDpFromStringI( ltrbSplit[2] );
			rect.Bottom = PixelDensity::toDpFromStringI( ltrbSplit[3] );
		} else if ( ltrbSplit.size() == 3 ) {
			rect.Left = PixelDensity::toDpFromStringI( ltrbSplit[0] );
			rect.Top = PixelDensity::toDpFromStringI( ltrbSplit[1] );
			rect.Right = PixelDensity::toDpFromStringI( ltrbSplit[2] );
		} else if ( ltrbSplit.size() == 2 ) {
			rect.Left = PixelDensity::toDpFromStringI( ltrbSplit[0] );
			rect.Top = PixelDensity::toDpFromStringI( ltrbSplit[1] );
		} else if ( ltrbSplit.size() == 1 ) {
			rect.Left = rect.Top = rect.Right = rect.Bottom =
				PixelDensity::toDpFromStringI( ltrbSplit[0] );
		}

		return rect;
	}

	return defaultValue;
}

Rectf StyleSheetProperty::asRectf( const Rectf& defaultValue ) const {
	Rectf rect( defaultValue );

	if ( !mValue.empty() ) {
		auto ltrbSplit = String::split( mValue, ' ', true );

		if ( ltrbSplit.size() == 4 ) {
			rect.Left = PixelDensity::toDpFromString( ltrbSplit[0] );
			rect.Top = PixelDensity::toDpFromString( ltrbSplit[1] );
			rect.Right = PixelDensity::toDpFromString( ltrbSplit[2] );
			rect.Bottom = PixelDensity::toDpFromString( ltrbSplit[3] );
		} else if ( ltrbSplit.size() == 3 ) {
			rect.Left = PixelDensity::toDpFromString( ltrbSplit[0] );
			rect.Top = PixelDensity::toDpFromString( ltrbSplit[1] );
			rect.Right = PixelDensity::toDpFromString( ltrbSplit[2] );
		} else if ( ltrbSplit.size() == 2 ) {
			rect.Left = PixelDensity::toDpFromString( ltrbSplit[0] );
			rect.Top = PixelDensity::toDpFromString( ltrbSplit[1] );
		} else if ( ltrbSplit.size() == 1 ) {
			rect.Left = rect.Top = rect.Right = rect.Bottom =
				PixelDensity::toDpFromString( mValue );
		}
	}

	return rect;
}

Uint32 StyleSheetProperty::asTextDecoration() const {
	Uint32 flag = Text::stringToStyleFlag( getValue() );
	flag &= ~( Text::Style::Bold | Text::Style::Italic | Text::Style::Shadow );
	return flag;
}

Uint32 StyleSheetProperty::asFontStyle() const {
	return Text::stringToStyleFlag( getValue() );
}

Time StyleSheetProperty::asTime( const Time& defaultTime ) {
	if ( !mValue.empty() ) {
		return Time::fromString( mValue );
	}

	return defaultTime;
}

Ease::Interpolation
StyleSheetProperty::asInterpolation( const Ease::Interpolation& defaultInterpolation ) {
	return Ease::fromName( mValue, defaultInterpolation );
}

const PropertyDefinition* StyleSheetProperty::getPropertyDefinition() const {
	return mPropertyDefinition;
}

const ShorthandDefinition* StyleSheetProperty::getShorthandDefinition() const {
	return mShorthandDefinition;
}

bool StyleSheetProperty::isVarValue() const {
	return mIsVarValue;
}

bool StyleSheetProperty::isLightDarkValue() const {
	return mIsLightDarkValue;
}

bool StyleSheetProperty::needsValueSubstitution() const {
	if ( mIsVarValue || mIsLightDarkValue )
		return true;

	for ( const auto& property : mIndexedProperty ) {
		if ( property.needsValueSubstitution() )
			return true;
	}

	return false;
}

size_t StyleSheetProperty::getPropertyIndexCount() const {
	return mIndexedProperty.size();
}

const StyleSheetProperty& StyleSheetProperty::getPropertyIndex( const Uint32& index ) const {
	eeASSERT( index < mIndexedProperty.size() );
	return mIndexedProperty[index];
}

StyleSheetProperty* StyleSheetProperty::getPropertyIndexRef( const Uint32& index ) {
	eeASSERT( index < mIndexedProperty.size() );
	return &mIndexedProperty[index];
}

const Uint32& StyleSheetProperty::getIndex() const {
	return mIndex;
}

Uint64 StyleSheetProperty::nextDeclarationOrder() {
	// Declarations can be parsed from worker threads (async stylesheet loading). Only the
	// relative order matters, so relaxed ordering is enough. The counter starts at 1 because
	// zero marks declarations with an unknown order. Every parsed declaration and XML attribute
	// consumes a value for the whole process lifetime, so the field is 58 bits wide: even
	// long-running sessions that keep re-rendering documents cannot exhaust it. It still
	// saturates instead of wrapping, which would degrade ties to "first applied" rather than
	// invert them.
	static std::atomic<Uint64> sNextOrder{ 1 };
	Uint64 order = sNextOrder.fetch_add( 1, std::memory_order_relaxed );
	return order > MaxDeclarationOrder ? MaxDeclarationOrder : order;
}

void StyleSheetProperty::cleanValue() {
	mIsLiteralString = false;
	if ( NULL == mPropertyDefinition )
		return;

	if ( mPropertyDefinition->getType() != PropertyType::String )
		return;

	if ( !CSSFunctionBounds::isWholeQuoted( mValue ) )
		return;

	mValue = CSSFunctionBounds::unquoteString( mValue );
	forgetParsed();
	mIsLiteralString = true;
}

Float StyleSheetProperty::asDpDimension( UINode* node, const std::string& defaultValue ) const {
	return node->lengthFromValueAsDp( asString( defaultValue ), CSS::PropertyRelativeTarget::None );
}

int StyleSheetProperty::asDpDimensionI( UINode* node, const std::string& defaultValue ) const {
	return static_cast<int>( asDpDimension( node, defaultValue ) );
}

Uint32 StyleSheetProperty::asDpDimensionUint( UINode* node,
											  const std::string& defaultValue ) const {
	int attrInt = asDpDimensionI( node, defaultValue );
	return attrInt >= 0 ? attrInt : 0;
}

Vector2f StyleSheetProperty::asDpDimensionVector2f( UINode* node,
													const Vector2f& defaultValue ) const {
	if ( !mValue.empty() ) {
		Vector2f vector;
		auto xySplit = String::split( mValue, ' ', true );

		if ( xySplit.size() == 2 ) {
			vector.x = node->lengthFromValueAsDp( xySplit[0], CSS::PropertyRelativeTarget::None,
												  defaultValue.x );
			vector.y = node->lengthFromValueAsDp( xySplit[1], CSS::PropertyRelativeTarget::None,
												  defaultValue.y );
			return vector;
		} else if ( xySplit.size() == 1 ) {
			vector.x = vector.y = node->lengthFromValueAsDp(
				xySplit[0], CSS::PropertyRelativeTarget::None, defaultValue.x );
			return vector;
		}
	}

	return defaultValue;
}

Vector2i StyleSheetProperty::asDpDimensionVector2i( UINode* node,
													const Vector2i& defaultValue ) const {
	Vector2f v( asDpDimensionVector2f( node, Vector2f( defaultValue.x, defaultValue.y ) ) );
	return Vector2i( v.x, v.y );
}

Vector2f StyleSheetProperty::asDpDimensionSizef( UINode* node, const Sizef& defaultValue ) const {
	Vector2f v( asDpDimensionVector2f( node, defaultValue ) );
	return Sizef( v.x, v.y );
}

Vector2i StyleSheetProperty::asDpDimensionSizei( UINode* node, const Sizei& defaultValue ) const {
	Vector2i v( asDpDimensionVector2i( node, defaultValue ) );
	return Sizei( v.x, v.y );
}

Vector2f StyleSheetProperty::asVector2f( UINode* node, const Vector2f& defaultValue ) const {
	if ( !mValue.empty() ) {
		Vector2f vector;
		auto xySplit = String::split( mValue, ' ', true );

		if ( xySplit.size() == 2 ) {
			vector.x = node->lengthFromValue( xySplit[0], CSS::PropertyRelativeTarget::None,
											  defaultValue.x );
			vector.y = node->lengthFromValue( xySplit[1], CSS::PropertyRelativeTarget::None,
											  defaultValue.y );
			return vector;
		} else if ( xySplit.size() == 1 ) {
			vector.x = vector.y = node->lengthFromValue(
				xySplit[0], CSS::PropertyRelativeTarget::None, defaultValue.x );
			return vector;
		}
	}

	return defaultValue;
}

Vector2i StyleSheetProperty::asVector2i( UINode* node, const Vector2i& defaultValue ) const {
	if ( !mValue.empty() ) {
		Vector2f vectorF( asVector2f( node, Vector2f( defaultValue.x, defaultValue.y ) ) );
		return Vector2i( vectorF.x, vectorF.y );
	}
	return defaultValue;
}

Sizef StyleSheetProperty::asSizef( UINode* node, const Sizef& defaultValue ) const {
	return Sizef( asVector2f( node, defaultValue ) );
}

Sizei StyleSheetProperty::asSizei( UINode* node, const Sizei& defaultValue ) const {
	return Sizei( asVector2i( node, defaultValue ) );
}

bool StyleSheetProperty::usesFontRelativeLength() const {
	if ( mFontRelative != FontRelative::Unknown )
		return mFontRelative == FontRelative::Yes;
	// What a variable holds is only known once it is resolved.
	bool relative = needsValueSubstitution();
	for ( size_t i = 1; !relative && i + 1 < mValue.size(); ++i ) {
		if ( !std::isdigit( static_cast<unsigned char>( mValue[i - 1] ) ) && mValue[i - 1] != '.' )
			continue;
		const std::string_view unit( std::string_view( mValue ).substr( i, 2 ) );
		relative = ( String::iequals( unit, "em" ) || String::iequals( unit, "ex" ) ||
					 String::iequals( unit, "ch" ) ) &&
				   ( i + 2 == mValue.size() ||
					 !std::isalnum( static_cast<unsigned char>( mValue[i + 2] ) ) );
	}
	mFontRelative = relative ? FontRelative::Yes : FontRelative::No;
	return relative;
}

StyleSheetLength StyleSheetProperty::asStyleSheetLength( Float defaultValue ) const {
	if ( parsed() == Parsed::Length )
		return StyleSheetLength( std::bit_cast<Float>( mParsedBits ), getPlainLengthUnit() );
	return StyleSheetLength( mValue, defaultValue );
}

StyleSheetProperty::Parsed StyleSheetProperty::parsed() const {
	const Parsed known = mParsed;
	if ( known == Parsed::Length || known == Parsed::Other )
		return known;
	// Not a color: a property is read as one or as the other. Text that is not a number depends on
	// the default, or is a function.
	StyleSheetLength length;
	Parsed result = Parsed::Other;
	if ( StyleSheetLength::parsePlain( mValue, length ) ) {
		mParsedBits = std::bit_cast<ParsedBits>( length.getValue() );
		mParsedUnit = static_cast<Uint8>( length.getUnit() );
		result = Parsed::Length;
	}
	mParsed = result;
	return result;
}

const String::HashType& StyleSheetProperty::getValueHash() const {
	return mValueHash;
}

std::span<const VariableFunctionCache> StyleSheetProperty::getVarCache() const {
	return { mVarCache.data(), mVarCacheSize };
}

StyleSheetProperty& StyleSheetProperty::setCachedProperty( bool cached ) {
	mCachedProperty = cached;
	return *this;
}

bool StyleSheetProperty::isCachedProperty() const {
	return mCachedProperty;
}

void StyleSheetProperty::setImportant( bool important ) {
	if ( mImportant == important )
		return;
	mImportant = important;
	if ( important ) {
		mSpecificity += StyleSheetSelectorRule::SpecificityImportant;
	} else {
		mSpecificity -= StyleSheetSelectorRule::SpecificityImportant;
	}
}

}}} // namespace EE::UI::CSS
