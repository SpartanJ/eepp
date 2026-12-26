#ifndef EE_GRAPHICS_TEXT_HPP
#define EE_GRAPHICS_TEXT_HPP

#include <eepp/graphics/font.hpp>
#include <eepp/graphics/fontstyleconfig.hpp>
#include <eepp/graphics/linewrap.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/textlayout.hpp>
#include <eepp/graphics/textselectionrange.hpp>
#include <eepp/graphics/texttransform.hpp>

#include <functional>
#include <optional>

namespace EE { namespace Graphics {

class FontTrueType;

enum class CharacterAlignment : Uint32 { Left = 0, Center = 1, Right = 2 };

struct WhitespaceDisplayConfig {
	String::StringBaseType spaceDisplayCharacter{ 0 };
	String::StringBaseType tabDisplayCharacter{ 0 };
	CharacterAlignment tabAlign{ CharacterAlignment::Center };
	Color color;
	std::optional<Float> tabOffset;
};

class EE_API Text {
  public:
	static bool TextShaperEnabled;
	static bool TextShaperOptimizations;
	static Uint32 GlobalInvalidationId;

	enum Style {
		Regular = 0,			///< Regular characters, no style
		Bold = 1 << 0,			///< Bold characters
		Italic = 1 << 1,		///< Italic characters
		Underlined = 1 << 2,	///< Underlined characters
		StrikeThrough = 1 << 3, ///< Strike through characters
		Shadow = 1 << 4			///< Draw a shadow below the text
	};

	enum class LigatureCaretMode : Uint8 { ClosestGlyph, Interpolate };

	static inline bool canSkipShaping( Uint32 textDrawHints ) {
		return Text::TextShaperOptimizations && !( textDrawHints & TextHints::OpenTypeFeatures ) &&
			   ( textDrawHints & ( TextHints::AllLatin1 | TextHints::AllAscii ) ) != 0;
	}

	static inline Float tabAdvance( Float spaceHorizontalAdvance, Uint32 tabLength,
									std::optional<Float> tabOffset ) {
		Float advance = spaceHorizontalAdvance * tabLength;
		if ( tabOffset ) {
			Float offset = fmodf( *tabOffset, advance );
			advance = advance - offset;
			// If there is not enough space until the next stop, skip it
			if ( advance < spaceHorizontalAdvance )
				advance += spaceHorizontalAdvance * tabLength;
		}
		return advance;
	}

	static std::string styleFlagToString( const Uint32& flags );

	static Uint32 stringToStyleFlag( const std::string& str );

	static std::string fontWeightToString( FontWeight weight );

	static FontWeight stringToFontWeight( const std::string& str );

	static Uint32 fontFeaturesFromString( const std::string& value );

	static std::string fontFeaturesToString( Uint32 features );

	static Float getTextWidth( Font* font, const Uint32& fontSize, const String& string,
							   const Uint32& style, const Uint32& tabWidth = 4,
							   const Float& outlineThickness = 0.f, Uint32 textDrawHints = 0,
							   TextDirection direction = TextDirection::Unspecified,
							   std::optional<Float> tabOffset = {} );

	static Float getTextWidth( Font* font, const Uint32& fontSize, const String::View& string,
							   const Uint32& style, const Uint32& tabWidth = 4,
							   const Float& outlineThickness = 0.f, Uint32 textDrawHints = 0,
							   TextDirection direction = TextDirection::Unspecified,
							   std::optional<Float> tabOffset = {} );

	static Float getTextWidth( const String& string, const FontStyleConfig& config,
							   const Uint32& tabWidth = 4, Uint32 textDrawHints = 0,
							   TextDirection direction = TextDirection::Unspecified,
							   std::optional<Float> tabOffset = {} );

	static Float getTextWidth( const String::View& string, const FontStyleConfig& config,
							   const Uint32& tabWidth = 4, Uint32 textDrawHints = 0,
							   TextDirection direction = TextDirection::Unspecified,
							   std::optional<Float> tabOffset = {} );

	static Sizef draw( const String& string, const Vector2f& pos, Font* font, Float fontSize,
					   const Color& fontColor, Uint32 style = 0, Float outlineThickness = 0.f,
					   const Color& outlineColor = Color::Black,
					   const Color& shadowColor = Color::Black,
					   const Vector2f& shadowOffset = { 1, 1 }, const Uint32& tabWidth = 4,
					   Uint32 textDrawHints = 0,
					   TextDirection direction = TextDirection::Unspecified,
					   const WhitespaceDisplayConfig& whitespaceDisplayConfig = {} );

	static Sizef draw( const String& string, const Vector2f& pos, const FontStyleConfig& config,
					   const Uint32& tabWidth = 4, Uint32 textDrawHints = 0,
					   TextDirection direction = TextDirection::Unspecified,
					   const WhitespaceDisplayConfig& whitespaceDisplayConfig = {} );

	static Sizef draw( const String::View& string, const Vector2f& pos, Font* font, Float fontSize,
					   const Color& fontColor, Uint32 style = 0, Float outlineThickness = 0.f,
					   const Color& outlineColor = Color::Black,
					   const Color& shadowColor = Color::Black,
					   const Vector2f& shadowOffset = { 1, 1 }, const Uint32& tabWidth = 4,
					   Uint32 textDrawHints = 0,
					   TextDirection direction = TextDirection::Unspecified,
					   const WhitespaceDisplayConfig& whitespaceDisplayConfig = {} );

	static Sizef draw( const String::View& string, const Vector2f& pos,
					   const FontStyleConfig& config, const Uint32& tabWidth = 4,
					   Uint32 textDrawHints = 0,
					   TextDirection direction = TextDirection::Unspecified,
					   const WhitespaceDisplayConfig& whitespaceDisplayConfig = {} );

	static void drawUnderline( const Vector2f& pos, Float width, Font* font, Float fontSize,
							   const Color& fontColor, const Uint32& style, Float outlineThickness,
							   const Color& outlineColor, const Color& shadowColor,
							   const Vector2f& shadowOffset );

	static void drawStrikeThrough( const Vector2f& pos, Float width, Font* font, Float fontSize,
								   const Color& fontColor, const Uint32& style,
								   Float outlineThickness, const Color& outlineColor,
								   const Color& shadowColor, const Vector2f& shadowOffset );

	static Int32 findCharacterFromPos( const Vector2i& pos, bool returnNearest, Font* font,
									   const Uint32& fontSize, const String& string,
									   const Uint32& style, const Uint32& tabWidth = 4,
									   const Float& outlineThickness = 0.f,
									   std::optional<Float> tabOffset = {}, Uint32 textHints = 0,
									   TextDirection direction = TextDirection::Unspecified,
									   const Vector2f& initialOffset = {} );

	static Vector2f findCharacterPos(
		std::size_t index, Font* font, const Uint32& fontSize, const String& string,
		const Uint32& style, const Uint32& tabWidth = 4, const Float& outlineThickness = 0.f,
		std::optional<Float> tabOffset = {}, bool allowNewLine = true, Uint32 textHints = 0,
		TextDirection direction = TextDirection::Unspecified, const Vector2f& initialOffset = {},
		LigatureCaretMode ligatureCaretMode = LigatureCaretMode::Interpolate );

	static std::size_t
	findLastCharPosWithinLength( Font* font, const Uint32& fontSize, const String& string,
								 Float maxWidth, const Uint32& style, const Uint32& tabWidth = 4,
								 const Float& outlineThickness = 0.f,
								 std::optional<Float> tabOffset = {}, Uint32 textHints = 0,
								 TextDirection direction = TextDirection::Unspecified );

	static std::size_t
	findLastCharPosWithinLength( Font* font, const Uint32& fontSize, const String::View& string,
								 Float maxWidth, const Uint32& style, const Uint32& tabWidth = 4,
								 const Float& outlineThickness = 0.f,
								 std::optional<Float> tabOffset = {}, Uint32 textHints = 0,
								 TextDirection direction = TextDirection::Unspecified );

	static std::size_t
	findLastCharPosWithinLength( const String& string, Float maxWidth,
								 const FontStyleConfig& config, const Uint32& tabWidth = 4,
								 std::optional<Float> tabOffset = {}, Uint32 textHints = 0,
								 TextDirection direction = TextDirection::Unspecified );

	static std::size_t
	findLastCharPosWithinLength( const String::View& string, Float maxWidth,
								 const FontStyleConfig& config, const Uint32& tabWidth = 4,
								 std::optional<Float> tabOffset = {}, Uint32 textHints = 0,
								 TextDirection direction = TextDirection::Unspecified );

	static bool hardWrapText( Font* font, const Uint32& fontSize, String& string,
							  const Float& maxWidth, const Uint32& style,
							  const Uint32& tabWidth = 4, const Float& outlineThickness = 0.f,
							  std::optional<Float> tabOffset = {}, Uint32 textHints = 0 );

	static bool hardWrapText( String& string, const Float& maxWidth, const FontStyleConfig& config,
							  const Uint32& tabWidth = 4, std::optional<Float> tabOffset = {},
							  Uint32 textHints = 0 );

	static Text* New();

	static Text* New( const String& string, Font* font,
					  unsigned int characterSize = PixelDensity::dpToPx( 12 ) );

	static Text* New( Font* font, unsigned int characterSize = PixelDensity::dpToPx( 12 ) );

	Text();

	Text( const String& string, Font* font,
		  unsigned int characterSize = PixelDensity::dpToPx( 12 ) );

	Text( Font* font, unsigned int characterSize = PixelDensity::dpToPx( 12 ) );

	/** Create a text from a font */
	void create( Graphics::Font* font, const String& text = "",
				 Color FontColor = Color( 255, 255, 255, 255 ),
				 Color FontShadowColor = Color( 0, 0, 0, 255 ),
				 Uint32 characterSize = PixelDensity::dpToPx( 12 ) );

	bool setString( const String::View& string );

	bool setString( const String& string );

	bool setString( String&& string );

	void setFont( Font* font );

	void setFontSize( unsigned int size );

	void setStyle( Uint32 style );

	void setColor( const Color& color );

	void setFillColor( const Color& color );

	void setFillColor( const Color& color, Uint32 from, Uint32 to );

	void setFillColor( const std::vector<Color>& colors );

	void setOutlineColor( const Color& color );

	void setOutlineThickness( Float thickness );

	void transformText( const TextTransform::Value& transform );

	const String& getString() const;

	String& getString();

	Font* getFont() const;

	unsigned int getCharacterSize() const;

	Uint32 getStyle() const;

	/** @see Set the alpha of each individual character.
	**	This doesn't break any custom color per-character set. */
	void setAlpha( const Uint8& alpha );

	const Color& getFillColor() const;

	const Color& getColor() const;

	const Color& getOutlineColor() const;

	Float getOutlineThickness() const;

	Vector2f
	findCharacterPos( std::size_t index,
					  LigatureCaretMode ligatureCaretMode = LigatureCaretMode::Interpolate ) const;

	/** @return The current text local bounds. */
	Rectf getLocalBounds();

	/** @return The cached text width */
	Float getTextWidth();

	/** @return The cached text height */
	Float getTextHeight();

	/** @return The line spacing */
	Float getLineSpacing() const;

	/** Draw the cached text on screen */
	void draw( const Float& X, const Float& Y, const Vector2f& scale = Vector2f::One,
			   const Float& rotation = 0, BlendMode effect = BlendMode::Alpha(),
			   const OriginPoint& rotationCenter = OriginPoint::OriginCenter,
			   const OriginPoint& scaleCenter = OriginPoint::OriginCenter );

	/** @return The Shadow Font Color */
	const Color& getShadowColor() const;

	/** Set the shadow color of the string rendered */
	void setShadowColor( const Color& color );

	/** @return Every cached text line width */
	const SmallVector<Float, 4>& getLinesWidth();

	/** @return The last line width */
	Float getLastLineWidth();

	/** Set the text draw align */
	void setAlign( const Uint32& align );

	/** @return The text align */
	const Uint32& getAlign() const;

	/** @return The number of lines that the cached text contains */
	Uint32 getNumLines();

	void setStyleConfig( const FontStyleConfig& styleConfig );

	/** Finds the closest cursor position to the point position */
	Int32 findCharacterFromPos( const Vector2i& pos, bool returnNearest = true ) const;

	/** Simulates a selection request and return the initial and end cursor position when the
	 * selection worked. Otherwise both parameters will be -1. */
	void findWordFromCharacterIndex( Int32 characterIndex, Int32& initCur, Int32& endCur ) const;

	/** Shrink the String to a max width
	 * @param MaxWidth The maximum possible width
	 */
	void hardWrapText( const Uint32& maxWidth );

	/** Invalidates the color cache */
	void invalidateColors();

	/** Invalidates the text cache */
	void invalidate();

	/** Sets the tab character width. */
	void setTabWidth( const Uint32& tabWidth );

	/** @return The tab character width */
	const Uint32& getTabWidth() const;

	/** @return The text background color */
	Color getBackgroundColor() const;

	/** Sets text background color. */
	void setBackgroundColor( const Color& backgroundColor );

	/** @return True if the text width cache is disabled. */
	bool getDisableCacheWidth() const;

	/** The text width is cached every time the geometry of the text is updated. It's possible to
	 * disable this to improve performance in very specific scenarios. */
	void setDisableCacheWidth( bool newDisableCacheWidth );

	const Vector2f& getShadowOffset() const;

	void setShadowOffset( const Vector2f& shadowOffset );

	bool hasSameFontStyleConfig( const FontStyleConfig& styleConfig );

	void setTabStops( bool enabled );

	bool hasTabStops() const { return mTabStops; }

	const FontStyleConfig& getFontStyleConfig() const { return mFontStyleConfig; }

	Uint32 getTextHints() const;

	void setTextHints( Uint32 textHints );

	void setDirection( TextDirection direction );

	TextDirection getDirection() const;

	/** Sets the initial position offset for this text.
	 * This is useful for RichText where spans continue from a previous text segment.
	 * @param offset The initial X/Y offset to apply to all position calculations
	 */
	void setInitialOffset( const Vector2f& offset );

	/** @return The current initial position offset */
	const Vector2f& getInitialOffset() const { return mInitialOffset; }

	/** Sets the line wrap mode for soft wrapping.
	 * When enabled, text will wrap at the specified max width without modifying the string.
	 * @param mode The wrap mode (NoWrap, Letter, or Word)
	 */
	void setLineWrapMode( LineWrapMode mode );

	/** @return The current line wrap mode */
	LineWrapMode getLineWrapMode() const { return mLineWrapMode; }

	/** Sets the maximum width for line wrapping.
	 * Only used when line wrap mode is not NoWrap.
	 * @param maxWidth The maximum width in pixels before wrapping
	 */
	void setMaxWrapWidth( Float maxWidth );

	/** @return The current max wrap width */
	Float getMaxWrapWidth() const { return mMaxWrapWidth; }

	/** Sets whether to preserve indentation on wrapped lines. */
	void setLineWrapKeepIndentation( bool keep );

	/** @return Whether indentation is preserved on wrapped lines */
	bool getLineWrapKeepIndentation() const { return mLineWrapKeepIndentation; }

	/** @return The number of visual lines (considering soft wraps) */
	Uint32 getVisualLineCount();

	/** Callback type for iterating over visual lines.
	 * Parameters: visual line index, start char index, end char index (exclusive), line width
	 */
	using VisualLineCallback = std::function<void( size_t, size_t, size_t, Float )>;

	/** Iterates over each visual line, calling the callback with line info.
	 * This is useful for selection drawing and other operations that need visual line info.
	 */
	void forEachVisualLine( const VisualLineCallback& callback );

	/** Finds the visual line index that contains the given character index. */
	size_t findVisualLineFromCharIndex( size_t charIndex );

	/** @return A list of rectangles that cover the selection of the string, each rectangle
	 * has the line spacing height and covers the width of the selection.
	 */
	SmallVector<Rectf> getSelectionRects( TextSelectionRange range );

  protected:
	struct VertexCoords {
		Vector2f texCoords;
		Vector2f position;
	};

	String mString; ///< String to display
	FontStyleConfig mFontStyleConfig;

	mutable Rectf mBounds; ///< Bounding rectangle of the text (in local coordinates)
	mutable bool mGeometryNeedUpdate : 1 { false }; ///< Does the geometry need to be recomputed?
	mutable bool mColorsNeedUpdate : 1 { false };
	mutable bool mContainsColorGlyphs : 1 { false };
	mutable bool mContainsSubpixel : 1 { false };
	mutable bool mVisualLinesNeedUpdate : 1 { true };
	mutable bool mCachedWidthNeedUpdate : 1 { true };
	bool mTabStops : 1 { false };
	bool mLineWrapKeepIndentation : 1 { false };

	Float mCachedWidth{ 0 };
	Uint32 mAlign{ TEXT_ALIGN_LEFT };
	Uint32 mTabWidth{ 4 };
	Uint32 mInvalidationId{ GlobalInvalidationId };
	Uint32 mTextHints{ 0 };
	Float mMaxWrapWidth{ 0 };
	LineWrapMode mLineWrapMode{ LineWrapMode::NoWrap };
	TextDirection mDirection{ TextDirection::Unspecified };
	Vector2f mInitialOffset{ 0.f, 0.f };
	Uint32 mTextDrawHints{ 0 };

	mutable SmallVector<Int64, 4> mVisualLines;
	mutable SmallVector<Float, 4> mLinesWidth;

	std::vector<VertexCoords> mVertices;
	std::vector<Color> mColors;
	std::vector<Color> mShadowColors;
	std::vector<GlyphRenderMode> mRenderModes;
	std::vector<VertexCoords> mOutlineVertices;
	std::vector<Color> mOutlineColors;
	std::vector<GlyphRenderMode> mOutlineRenderModes;

	void ensureGeometryUpdate();

	void ensureColorUpdate();

	template <typename Callable> void forEachShapedGlyphQuad( Callable cb ) const;

	/** Force to cache the width of the current text */
	void cacheWidth();

	inline void setQuadRenderMode( const std::vector<VertexCoords>& vertices, GlyphRenderMode mode,
								   size_t* nextFillMode );

	void addLine( std::vector<VertexCoords>& vertices, Float lineLength, Float lineTop,
				  Float offset, Float thickness, Float outlineThickness, Int32 centerDiffX,
				  size_t* nextFillMode = nullptr );

	void addGlyphQuad( std::vector<VertexCoords>& vertices, Vector2f position,
					   const EE::Graphics::Glyph& glyph, Float italic, Float outlineThickness,
					   Int32 centerDiffX, size_t* nextFillMode = nullptr );

	/** Cache the with of the current text */
	void updateWidthCache();

	void draw( const Float& X, const Float& Y, const Vector2f& scale, const Float& rotation,
			   BlendMode effect, const OriginPoint& rotationCenter, const OriginPoint& scaleCenter,
			   const std::vector<Color>& colors, const std::vector<Color>& outlineColors,
			   const Color& backgroundColor );

	/** Queues the glyphs in the global batch, so that they share draw calls with their neighbors.
	 * @return False if the text is not suited for it and has to be drawn from its own vertices. */
	bool drawBatched( const Vector2f& position, const BlendMode& effect,
					  const std::vector<Color>& colors ) const;

	void onNewString();

	template <typename StringType>
	static Float getTextWidth( Font* font, const Uint32& fontSize, const StringType& string,
							   const Uint32& style, const Uint32& tabWidth = 4,
							   const Float& outlineThickness = 0.f, Uint32 textDrawHints = 0,
							   TextDirection direction = TextDirection::Unspecified,
							   std::optional<Float> tabOffset = {} );

	template <typename StringType>
	static Sizef
	draw( const StringType& string, const Vector2f& pos, Font* font, Float fontSize,
		  const Color& fontColor, Uint32 style = 0, Float outlineThickness = 0.f,
		  const Color& outlineColor = Color::Black, const Color& shadowColor = Color::Black,
		  const Vector2f& shadowOffset = { 1, 1 }, const Uint32& tabWidth = 4,
		  Uint32 textDrawHints = 0, TextDirection direction = TextDirection::Unspecified,
		  const WhitespaceDisplayConfig& whitespaceDisplayConfig = {} );

	template <typename StringType>
	static Sizef draw( const StringType& string, const Vector2f& pos, const FontStyleConfig& config,
					   const Uint32& tabWidth = 4, Uint32 textDrawHints = 0,
					   TextDirection direction = TextDirection::Unspecified,
					   const WhitespaceDisplayConfig& whitespaceDisplayConfig = {} );

	template <typename StringType>
	static std::size_t
	findLastCharPosWithinLength( Font* font, const Uint32& fontSize, const StringType& string,
								 Float width, const Uint32& style, const Uint32& tabWidth = 4,
								 const Float& outlineThickness = 0.f,
								 std::optional<Float> tabOffset = {}, Uint32 textHints = 0,
								 TextDirection direction = TextDirection::Unspecified );

	/** Computes visual line info for soft wrapping.
	 * Populates mVisualLines with start/end indices and widths.
	 */
	void computeVisualLines();

	/** Ensures visual line info is up to date. */
	void ensureVisualLinesUpdate();

	static Vector2f
	findCharacterPos( std::size_t index, Font* font, const Uint32& fontSize, const String& string,
					  const Uint32& style, const Uint32& tabWidth, const Float& outlineThickness,
					  std::optional<Float> tabOffset, bool allowNewLine, Uint32 textHints,
					  TextDirection direction, LineWrapMode lineWrapMode, Float maxWrapWidth,
					  const Vector2f& initialOffset = {},
					  LigatureCaretMode ligatureCaretMode = LigatureCaretMode::Interpolate );

	static Int32 findCharacterFromPos( const Vector2i& pos, bool returnNearest, Font* font,
									   const Uint32& fontSize, const String& string,
									   const Uint32& style, const Uint32& tabWidth,
									   const Float& outlineThickness,
									   std::optional<Float> tabOffset, Uint32 textHints,
									   TextDirection direction, LineWrapMode lineWrapMode,
									   Float maxWrapWidth, const Vector2f& initialOffset = {} );
};

}} // namespace EE::Graphics

#endif
