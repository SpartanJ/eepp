#pragma once

#include <eepp/config.hpp>
#include <eepp/graphics/fontstyleconfig.hpp>

namespace EE::Graphics {

enum class LineWrapMode { NoWrap, Letter, Word };

enum class LineWrapType { Viewport, LineBreakingColumn };

struct LineWrapInfo {
	SmallVector<Int64, 4> wraps; // Each wrap character position (where the wrap must happen)
	Float paddingStart{ 0 };	 // Padding of the wrapped lines
};

struct LineWrapInfoEx : public LineWrapInfo {
	SmallVector<Float, 4> wrapsWidth; // Each wrap width
};

class EE_API LineWrap {
  public:
	static LineWrapMode toLineWrapMode( std::string mode );

	static std::string fromLineWrapMode( LineWrapMode mode );

	static LineWrapType toLineWrapType( std::string type );

	static std::string fromLineWrapType( LineWrapType type );

	static inline bool isWrapChar( String::StringBaseType ch ) {
		return ch == ' ' || ch == '.' || ch == '-' || ch == ',';
	}

	/** In Word mode the spaces that end a line hang: they stay on the line past the maximum width,
	 * instead of starting the next line, and the line width does not count what exceeds it. */
	static LineWrapInfo
	computeLineBreaks( const String::View& string, Font* font, Uint32 characterSize, Float maxWidth,
					   LineWrapMode mode, Uint32 fontStyle = 0, Float outlineThickness = 0.f,
					   bool keepIndentation = false, Uint32 tabWidth = 4,
					   Float whiteSpaceWidth = 0.f /* 0 = should calculate it */,
					   Uint32 textHints = TextHints::None, bool tabStops = false,
					   Float initialXOffset = 0.f );

	static LineWrapInfo computeLineBreaks(
		const String& string, Font* font, Uint32 characterSize, Float maxWidth, LineWrapMode mode,
		Uint32 fontStyle = 0, Float outlineThickness = 0.f, bool keepIndentation = false,
		Uint32 tabWidth = 4, Float whiteSpaceWidth = 0.f /* 0 = should calculate it */,
		Uint32 textHints = TextHints::None, bool tabStops = false, Float initialXOffset = 0.f );

	static LineWrapInfo
	computeLineBreaks( const String::View& string, const FontStyleConfig& fontStyle, Float maxWidth,
					   LineWrapMode mode, bool keepIndentation = false, Uint32 tabWidth = 4,
					   Float whiteSpaceWidth = 0.f /* 0 = should calculate it */,
					   Uint32 textHints = TextHints::None, bool tabStops = false,
					   Float initialXOffset = 0.f );

	static LineWrapInfo computeLineBreaks( const String& string, const FontStyleConfig& fontStyle,
										   Float maxWidth, LineWrapMode mode,
										   bool keepIndentation = false, Uint32 tabWidth = 4,
										   Float whiteSpaceWidth = 0.f,
										   Uint32 textHints = TextHints::None,
										   bool tabStops = false, Float initialXOffset = 0.f );

	static LineWrapInfoEx computeLineBreaksEx(
		const String::View& string, Font* font, Uint32 characterSize, Float maxWidth,
		LineWrapMode mode, Uint32 fontStyle = 0, Float outlineThickness = 0.f,
		bool keepIndentation = false, Uint32 tabWidth = 4,
		Float whiteSpaceWidth = 0.f /* 0 = should calculate it */,
		Uint32 textHints = TextHints::None, bool tabStops = false, Float initialXOffset = 0.f );

	static LineWrapInfoEx computeLineBreaksEx(
		const String& string, Font* font, Uint32 characterSize, Float maxWidth, LineWrapMode mode,
		Uint32 fontStyle = 0, Float outlineThickness = 0.f, bool keepIndentation = false,
		Uint32 tabWidth = 4, Float whiteSpaceWidth = 0.f /* 0 = should calculate it */,
		Uint32 textHints = TextHints::None, bool tabStops = false, Float initialXOffset = 0.f );

	static LineWrapInfoEx computeLineBreaksEx(
		const String::View& string, const FontStyleConfig& fontStyle, Float maxWidth,
		LineWrapMode mode, bool keepIndentation = false, Uint32 tabWidth = 4,
		Float whiteSpaceWidth = 0.f /* 0 = should calculate it */,
		Uint32 textHints = TextHints::None, bool tabStops = false, Float initialXOffset = 0.f );

	static LineWrapInfoEx computeLineBreaksEx( const String& string,
											   const FontStyleConfig& fontStyle, Float maxWidth,
											   LineWrapMode mode, bool keepIndentation = false,
											   Uint32 tabWidth = 4, Float whiteSpaceWidth = 0.f,
											   Uint32 textHints = TextHints::None,
											   bool tabStops = false, Float initialXOffset = 0.f );

	static Float computeOffsets( const String::View& string, Font* font, Uint32 characterSize,
								 Uint32 fontStyle, Float outlineThickness, Uint32 tabWidth = 0.f,
								 Float maxWidth = 0.f, bool tabStops = false );

	static inline Float computeOffsets( const String::View& string,
										const FontStyleConfig& fontStyle, Uint32 tabWidth,
										Float maxWidth = 0.f, bool tabStops = false ) {
		return LineWrap::computeOffsets( string, fontStyle.Font, fontStyle.CharacterSize,
										 fontStyle.Style, fontStyle.OutlineThickness, tabWidth,
										 maxWidth, tabStops );
	}

  protected:
	template <typename T>
	static T computeLineBreaksInternal( const String::View& string, Font* font,
										Uint32 characterSize, Float maxWidth, LineWrapMode mode,
										Uint32 fontStyle, Float outlineThickness,
										bool keepIndentation, Uint32 tabWidth,
										Float whiteSpaceWidth, Uint32 textDrawHints, bool tabStops,
										Float initialXOffset );
};

} // namespace EE::Graphics
