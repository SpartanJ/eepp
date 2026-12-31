#ifndef EE_GRAPHICS_FONTTRUETYPE_HPP
#define EE_GRAPHICS_FONTTRUETYPE_HPP

#include <array>
#include <eepp/graphics/base.hpp>
#include <eepp/graphics/font.hpp>
#include <eepp/graphics/texture.hpp>
#include <memory>

namespace EE { namespace System {
class Pack;
class IOStream;
}} // namespace EE::System

namespace EE { namespace Graphics {

enum class FontWeight : Uint16;
struct FontDesc;
struct ShapedGlyph;
class ResourceScope;

class FontTrueType;
class FontService;
using FontTrueTypePtr = ResourcePtr<FontTrueType>;
using FontTrueTypeWeakPtr = ResourceWeakPtr<FontTrueType>;

class EE_API FontTrueType : public Font {
  public:
	static FontTrueTypePtr New( const std::string& FontName );
	static FontTrueTypePtr New( const std::string& FontName, ResourceScope& resourceScope );

	static FontTrueTypePtr New( const std::string& FontName, const std::string& filename );
	static FontTrueTypePtr New( const std::string& FontName, const std::string& filename,
								ResourceScope& resourceScope );

	static FontTrueTypePtr New( const std::string& FontName, const std::string& filename,
								Uint32 faceIndex );
	static FontTrueTypePtr New( const std::string& FontName, const std::string& filename,
								Uint32 faceIndex, ResourceScope& resourceScope );

	~FontTrueType();

	bool loadFromFile( const std::string& filename, Uint32 faceIndex = 0 );

	bool loadFromMemory( const void* data, std::size_t sizeInBytes, bool copyData = true,
						 Uint32 faceIndex = 0 );

	bool loadFromStream( IOStream& stream, Uint32 faceIndex = 0 );

	bool loadFromPack( Pack* pack, std::string filePackPath, Uint32 faceIndex = 0 );

	const Font::Info& getInfo() const;

	bool getFontDesc( FontDesc& desc ) const;

	/** @return The absolute path of the file font was loaded from, empty when it is not a
	 * TrueType font loaded from a file. */
	static std::string filePathOf( const Font* font );

	const Uint32& getFaceIndex() const { return mFaceIndex; }

	/** Sets the OpenType variable font "wght" axis, if available. */
	bool setVariableFontWeight( FontWeight weight );

	Glyph getGlyph( Uint32 codePoint, unsigned int characterSize, bool bold, bool italic,
					Float outlineThickness = 0 ) const;

	/** The advances and kernings of the printable ASCII characters in one size and style, as
	 * getGlyph() and getKerning() return them, read from tables instead of from their hash maps.
	 * Loops that measure text ask for it once per text. The library is built with both tables, only
	 * the advances or none, see EE_FONT_ASCII_METRICS in fonttruetype.cpp. */
	class EE_API AsciiMetrics {
	  public:
		static constexpr Uint32 First = 32;
		static constexpr Uint32 Count = 95;

		static bool covers( Uint32 codePoint ) {
			return codePoint >= First && codePoint < First + Count;
		}

		/** @param codePoint A covered code point. */
		Float getAdvance( Uint32 codePoint ) {
			const Float advance = mAdvances[codePoint - First];
			return advance != Unknown ? advance : loadAdvance( codePoint );
		}

		/** @param first A covered code point.
		 * @param second A covered code point. */
		Float getKerning( Uint32 first, Uint32 second ) {
			if ( !mKernings )
				return loadKerning( first, second );
			const Int8 kerning = mKernings[( first - First ) * Count + second - First];
			return kerning != UnknownKerning ? static_cast<Float>( kerning )
											 : loadKerning( first, second );
		}

	  private:
		friend class FontTrueType;

		static constexpr Float Unknown = -1.f;
		static constexpr Int8 UnknownKerning = -128;

		AsciiMetrics( const FontTrueType& font, unsigned int characterSize, bool bold,
					  bool italic );

		Float loadAdvance( Uint32 codePoint );

		Float loadKerning( Uint32 first, Uint32 second );

		bool canStore( Uint32 codePoint ) const;

		const FontTrueType& mFont;
		unsigned int mCharacterSize;
		bool mBold;
		bool mItalic;
		std::array<Float, Count> mAdvances;
		// Kernings are whole pixels in scalable fonts. One that doesn't fit isn't stored.
		// Null when the library is built without this table. It isn't a member array so that the
		// class is the same in every build, since the programs that use the library inline its
		// functions.
		std::unique_ptr<Int8[]> mKernings;
	};

	/** @return The table for a size and style, valid until the font changes, or null for the fonts
	 * measured in other ways (with an outline or monospaced) and when built without the tables. */
	AsciiMetrics* getAsciiMetrics( unsigned int characterSize, bool bold, bool italic,
								   Float outlineThickness ) const;

	Float getGlyphAdvance( Uint32 codePoint, unsigned int characterSize, bool bold = false,
						   bool italic = false, Float outlineThickness = 0 ) const;

	Glyph getGlyphByIndex( Uint32 index, unsigned int characterSize, bool bold, bool italic,
						   Float outlineThickness = 0 ) const;

	GlyphDrawable* getGlyphDrawable( Uint32 codePoint, unsigned int characterSize,
									 bool bold = false, bool italic = false,
									 Float outlineThickness = 0 ) const;

	GlyphDrawable* getGlyphDrawableFromGlyphIndex( Uint32 glyphIndex, unsigned int characterSize,
												   bool bold = false, bool italic = false,
												   Float outlineThickness = 0 ) const;

	/** The font that shapes the grapheme cluster @p cluster as one run: the color emoji font for
	 * an emoji sequence it fully covers (variation selector 16, keycap, skin tone, ZWJ, flag or
	 * tag sequence), this font for a text presentation sequence (variation selector 15) it covers,
	 * otherwise the font of its first codepoint, or else the first fallback font that covers
	 * every codepoint. Joiners and variation selectors need no glyph. Emoji and fallback fonts
	 * are used only while setEnableEmojiFallback() and setEnableFallbackFont() allow them. A
	 * single codepoint gets the font getGlyph() resolves for it. */
	Font* getClusterFont( String::View cluster, unsigned int characterSize, bool bold = false,
						  bool italic = false, Float outlineThickness = 0 ) const;

	/** The drawable of a glyph that TextLayout shaped with this font, whichever fallback font
	 * provided it. It is stored in this font's page, so it shares getTexture( characterSize ) with
	 * the glyphs of getGlyphDrawable(). */
	GlyphDrawable* getShapedGlyphDrawable( const ShapedGlyph& glyph, unsigned int characterSize,
										   bool bold = false, bool italic = false,
										   Float outlineThickness = 0 ) const;

	Float getKerning( Uint32 first, Uint32 second, unsigned int characterSize, bool bold,
					  bool italic, Float outlineThickness = 0 ) const;

	Float getKerningFromGlyphIndex( Uint32 first, Uint32 second, unsigned int characterSize,
									bool bold, bool italic, Float outlineThickness = 0 ) const;

	Float getLineSpacing( unsigned int characterSize ) const;

	Float getAscent( unsigned int characterSize ) const;

	Float getDescent( unsigned int characterSize ) const;

	Uint32 getFontHeight( const Uint32& characterSize ) const;

	Float getUnderlinePosition( unsigned int characterSize ) const;

	Float getUnderlineThickness( unsigned int characterSize ) const;

	const TexturePtr& getTexture( unsigned int characterSize ) const;

	bool loaded() const;
	FontService* getFontService() const;

	FontTrueType( const FontTrueType& ) = delete;
	FontTrueType& operator=( const FontTrueType& ) = delete;

	bool getBoldAdvanceSameAsRegular() const;

	/** You can enable this to not add more space in the advance properties for bold fonts, so they
	 * advance like a regular glyph (useful for monospaced fonts). */
	void setBoldAdvanceSameAsRegular( bool boldAdvanceSameAsRegular );

	bool isColorEmojiFont() const;

	bool hasSvgGlyphs() const;

	bool hasColrGlyphs() const;

	/** @return True if the face and its configured styles share fixed advances and the font
	 * currently does not hold fallback glyphs. Compatibility is cached when the family changes. */
	bool isMonospace() const;

	/** Like isMonospace(), but ignores fallback use outside ASCII. Related styles must still
	 * share the regular face's advances. Reads cached state; compatibility is evaluated when
	 * the font family changes (deferred to the main thread for worker-loaded families). */
	bool isMonospaceForAscii() const;

	/** @return True if the font identifies itself as a monospace font */
	bool isIdentifiedAsMonospace() const;

	bool isScalable() const;

	bool isEmojiFont() const;

	bool hasGlyph( Uint32 codePoint ) const;

	void setIsColorEmojiFont( bool isColorEmojiFont );

	void setIsEmojiFont( bool isEmojiFont );

	void setForceIsMonospace( bool isMonospace );

	bool isEmojiFallbackEnabled() const;

	void setEnableEmojiFallback( bool enableEmojiFallback );

	const Uint32& getFontInternalId() const;

	bool isFallbackFontEnabled() const;

	void setEnableFallbackFont( bool enableFallbackFont );

	bool isSystemFallbackEnabled() const;

	void setEnableSystemFallback( bool enableSystemFallback );

	bool getEnableDynamicMonospace() const;

	void setEnableDynamicMonospace( bool enableDynamicMonospace );

	FontHinting getHinting() const;

	void setHinting( FontHinting hinting );

	FontAntialiasing getAntialiasing() const;

	void setAntialiasing( FontAntialiasing antialiasing );

	virtual bool isBold() const { return mIsBold && !mIsItalic; }

	virtual bool isItalic() const { return mIsItalic && !mIsBold; }

	virtual bool isBoldItalic() const { return mIsBold && mIsItalic; }

	virtual bool hasBold() const { return mIsBold || mFontBold != nullptr; }

	virtual bool hasItalic() const { return mIsItalic || mFontItalic != nullptr; }

	virtual bool hasBoldItalic() const { return isBoldItalic() || mFontBoldItalic != nullptr; }

	const FontTrueTypePtr& getBoldFont() const { return mFontBold; }

	const FontTrueTypePtr& getItalicFont() const { return mFontItalic; }

	const FontTrueTypePtr& getBoldItalicFont() const { return mFontBoldItalic; }

	void setBoldFont( const FontTrueTypePtr& fontBold );

	void setItalicFont( const FontTrueTypePtr& fontItalic );

	void setBoldItalicFont( const FontTrueTypePtr& fontBoldItalic );

	void* face() const { return mFace; }

	void* hb() const { return mHBFont; }

	bool setCurrentSize( unsigned int characterSize ) const;

	void clearCache();

	Uint32 getGlyphIndex( const Uint32& codePoint ) const;

  protected:
	friend class Text;
	friend class TextLayout;
	friend class FontService;
	friend class ResourceScope;

	explicit FontTrueType( const std::string& FontName, FontService& fontService );
	void setFontService( FontService* fontService );

	struct Row {
		Row( unsigned int rowTop, unsigned int rowHeight ) :
			width( 0 ), top( rowTop ), height( rowHeight ) {}

		unsigned int width;	 ///< Current width of the row
		unsigned int top;	 ///< Y position of the row into the texture
		unsigned int height; ///< Height of the row
	};

	typedef UnorderedMap<Uint64, Glyph> GlyphTable; ///< Table mapping a codepoint to its glyph
	typedef UnorderedMap<Uint64, GlyphDrawable*> GlyphDrawableTable;

	struct Page {
		explicit Page( const Uint32 fontInternalId, const std::string& pageName,
					   const FontTrueType* font );

		~Page();

		GlyphTable glyphs; ///< Table mapping code points to their corresponding glyph
		GlyphDrawableTable
			drawables;		///> Table mapping code points to their corresponding glyph drawables.
		TexturePtr texture; ///< Texture containing the pixels of the glyphs
		std::vector<Row> rows;		///< List containing the position of all the existing rows
		Uint32 fontInternalId{ 0 }; // The font internal id
		unsigned int nextRow;		///< Y position of the next new row in the texture
		const FontTrueType* font{ nullptr };
	};

	void cleanup();

	Glyph getGlyphByIndex( Uint32 index, unsigned int characterSize, bool bold, bool italic,
						   Float outlineThickness, Page& page ) const;

	Glyph getGlyph( Uint32 codePoint, unsigned int characterSize, bool bold, bool italic,
					Float outlineThickness, Page& page ) const;

	GlyphDrawable* getGlyphDrawableFromGlyphIndex( Uint32 glyphIndex, unsigned int characterSize,
												   bool bold, bool italic, Float outlineThickness,
												   Page& page ) const;

	Glyph loadGlyphByIndex( Uint32 codePoint, unsigned int characterSize, bool bold, bool italic,
							Float outlineThickness, Page& page ) const;

	Rect findGlyphRect( Page& page, unsigned int width, unsigned int height ) const;

	Page& getPage( unsigned int characterSize ) const;

	typedef UnorderedMap<unsigned int, std::unique_ptr<Page>>
		PageTable; ///< Table mapping a character size to its page (texture)

	void* mLibrary{ nullptr }; ///< Pointer to the internal library interface (it is typeless to
							   ///< avoid exposing implementation details)
	void* mFace{ nullptr }; ///< Pointer to the internal font face (it is typeless to avoid exposing
							///< implementation details)
	void* mStreamRec{ nullptr }; ///< Pointer to the stream rec instance (it is typeless to avoid
								 ///< exposing implementation details)
	void* mStroker{ nullptr };	 ///< Pointer to the stroker (it is typeless to avoid exposing
								 ///< implementation details)
	void* mHBFont{ nullptr };
	mutable ScopedBuffer mMemCopy; ///< If loaded from memory, this is the file copy in memory
	Font::Info mInfo;			   ///< Information about the font
	Uint32 mFontInternalId{ 0 };
	mutable PageTable mPages; ///< Table containing the glyphs pages by character size
	mutable std::vector<Uint8>
		mPixelBuffer; ///< Pixel buffer holding a glyph's pixels before being written to the texture
	bool mBoldAdvanceSameAsRegular{ false };
	bool mIsColorEmojiFont{ false };
	bool mIsEmojiFont{ false };
	bool mHasSvgGlyphs{ false };
	bool mHasColrGlyphs{ false };
	bool mIsBitmapOnly{ false };
	mutable bool mIsMonospace{ false };
	mutable bool mIsMonospaceComplete{ false };
	mutable bool mUsingFallback{ false };
	bool mEnableEmojiFallback{ true };
	bool mEnableFallbackFont{ true };
	bool mEnableSystemFallback{ true };
	bool mEnableDynamicMonospace{ false };
	bool mIsBold{ false };
	bool mIsItalic{ false };
	enum MonospaceFlags : Uint8 { MonospacePending = 1, MonospaceStylesCompatible = 2 };
	mutable Uint8 mMonospaceFlags{ 0 };
	mutable UnorderedMap<unsigned int, unsigned int> mClosestCharacterSize;
	mutable UnorderedMap<Uint32, Uint32> mCodePointIndexCache;
	mutable UnorderedMap<Uint32, std::tuple<Uint32, Uint32, bool>> mKeyCache;
	mutable UnorderedMap<Uint64, Float> mKerningCache;		// For codepoints (getKerning)
	mutable UnorderedMap<Uint64, Float> mKerningGlyphCache; // For glyph indices
	mutable UnorderedMap<unsigned int, UnorderedMap<Uint64, Float>> mGlyphAdvanceCache;
	mutable UnorderedMap<Uint32, std::unique_ptr<AsciiMetrics>> mAsciiMetrics;
	FontHinting mHinting{ FontHinting::Full };
	FontAntialiasing mAntialiasing{ FontAntialiasing::Grayscale };
	FontService* mFontService{ nullptr };
	Uint32 mFaceIndex{ 0 };
	FontTrueTypePtr mFontBold;
	FontTrueTypePtr mFontItalic;
	FontTrueTypePtr mFontBoldItalic;

	Float getGlyphTopOffset( unsigned int characterSize ) const;

	void updateFontInternalId();

	bool setFontFace( void* face );

	void updateMonospaceState() const;
};

}} // namespace EE::Graphics

#endif
