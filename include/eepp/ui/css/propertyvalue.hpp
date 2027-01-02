#ifndef EE_UI_CSS_PROPERTYVALUE_HPP
#define EE_UI_CSS_PROPERTYVALUE_HPP

#include <eepp/core/string.hpp>
#include <eepp/system/color.hpp>

#include <string>

namespace EE { namespace UI { namespace CSS {

/** The value of a property as a color or as numbers, for reading it without writing its text. */
class PropertyValue {
  public:
	enum class Unit : Uint8 { None, Dp, Px };

	PropertyValue() = default;

	static PropertyValue fromColor( const System::Color& color ) {
		PropertyValue value;
		value.mType = Type::Color;
		value.mColor = color.getValue();
		return value;
	}

	static PropertyValue fromNumber( Float number, Unit unit ) {
		PropertyValue value;
		value.mUnit = unit;
		value.mNumbers[0] = number;
		return value;
	}

	/** Two lengths, as the radii of a corner. */
	static PropertyValue fromPair( Float first, Float second, Unit unit ) {
		PropertyValue value = fromNumber( first, unit );
		value.mType = Type::Pair;
		value.mNumbers[1] = second;
		return value;
	}

	/** The value as it is written in a stylesheet. */
	std::string toString() const {
		if ( mType == Type::Color )
			return System::Color( mColor ).toHexString();
		const char* unit = mUnit == Unit::Dp ? "dp" : ( mUnit == Unit::Px ? "px" : "" );
		std::string text( String::fromFloat( mNumbers[0], unit ) );
		if ( mType == Type::Pair )
			text += " " + String::fromFloat( mNumbers[1], unit );
		return text;
	}

  private:
	enum class Type : Uint8 { Color, Number, Pair };

	Type mType{ Type::Number };
	Unit mUnit{ Unit::None };
	union {
		Float mNumbers[2]{};
		Uint32 mColor;
	};
};

}}} // namespace EE::UI::CSS

#endif
