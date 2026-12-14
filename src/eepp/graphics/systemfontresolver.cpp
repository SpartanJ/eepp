#ifdef __APPLE__
#define Rect AppleRect
#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>
#undef Rect
#endif

#include <eepp/core/lrucache.hpp>
#include <eepp/core/string.hpp>
#include <eepp/graphics/font.hpp>
#include <eepp/graphics/systemfontresolver.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/lock.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/mutex.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/window/engine.hpp>

#if EE_PLATFORM == EE_PLATFORM_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dwrite.h>
#include <dwrite_1.h>
#include <dwrite_2.h>
#include <windows.h>
#include <wrl/client.h>
#ifdef _MSC_VER
#pragma comment( lib, "dwrite.lib" )
#endif
#endif

#if EE_PLATFORM == EE_PLATFORM_ANDROID
#if __ANDROID_API__ >= 29
#include <android/font.h>
#include <android/font_matcher.h>
#endif
#include <pugixml/pugixml.hpp>
#endif

#include <ft2build.h>
#include FT_FREETYPE_H
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include <memory>

using namespace EE::System;

// EE_SYSTEM_FONT_RESOLVER_FORCE_FONTCONFIG allows the dynamically loaded Fontconfig backend to be
// compiled and exercised on another POSIX host (notably macOS CI/developer machines).
#if defined( EE_SYSTEM_FONT_RESOLVER_FORCE_FONTCONFIG ) || EE_PLATFORM == EE_PLATFORM_WIN || \
	EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS ||                    \
	EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD ||                    \
	EE_PLATFORM == EE_PLATFORM_HAIKU
#define EE_SYSTEM_FONT_NATIVE_MATCHING 1
#else
#define EE_SYSTEM_FONT_NATIVE_MATCHING 0
#endif

namespace EE::Graphics::SystemFontResolverDetail {

enum class FontProbeKind : Uint8 { Codepoint, SfntTable };

struct FontProbeKey {
	std::string path;
	FT_ULong value;
	EE::Uint32 faceIndex;
	FontProbeKind kind;

	bool operator==( const FontProbeKey& other ) const {
		return value == other.value && faceIndex == other.faceIndex && kind == other.kind &&
			   path == other.path;
	}
};

} // namespace EE::Graphics::SystemFontResolverDetail

namespace std {

template <> struct hash<EE::Graphics::SystemFontResolverDetail::FontProbeKey> {
	std::size_t
	operator()( const EE::Graphics::SystemFontResolverDetail::FontProbeKey& key ) const noexcept {
		return hashCombine(
			std::hash<std::string>{}( key.path ), std::hash<FT_ULong>{}( key.value ),
			std::hash<EE::Uint32>{}( key.faceIndex ), static_cast<std::size_t>( key.kind ) );
	}
};

} // namespace std

namespace {

using FontProbeKey = EE::Graphics::SystemFontResolverDetail::FontProbeKey;
using FontProbeKind = EE::Graphics::SystemFontResolverDetail::FontProbeKind;

struct FreeTypeState {
	static constexpr std::size_t MaxCachedProbes = 4096;
	struct FaceIndexCacheEntry {
		FT_Long numFaces{ -1 };
		std::vector<std::pair<std::string, EE::Uint32>> postScriptNames;
	};

	FT_Library library{ nullptr };
	Mutex mutex;
	EE::LRUCache<MaxCachedProbes, FontProbeKey, bool> probeCache;
	EE::UnorderedMap<std::string, FaceIndexCacheEntry> faceIndexCache;

	FreeTypeState() { FT_Init_FreeType( &library ); }

	~FreeTypeState() {
		Lock lock( mutex );
		if ( library )
			FT_Done_FreeType( library );
	}

	bool containsCodepoint( const std::string& path, EE::Uint32 codepoint, EE::Uint32 faceIndex ) {
		Lock lock( mutex );
		FontProbeKey key{ path, codepoint, faceIndex, FontProbeKind::Codepoint };
		if ( auto cached = probeCache.get( key ) )
			return *cached;

		FT_Face face{ nullptr };
		bool contains = false;
		if ( library && FT_New_Face( library, path.c_str(), faceIndex, &face ) == 0 ) {
			contains = FT_Get_Char_Index( face, codepoint ) != 0;
			FT_Done_Face( face );
		}

		probeCache.put( std::move( key ), contains );
		return contains;
	}

	bool hasSfntTable( const std::string& path, FT_ULong tag, EE::Uint32 faceIndex ) {
		Lock lock( mutex );
		FontProbeKey key{ path, tag, faceIndex, FontProbeKind::SfntTable };
		if ( auto cached = probeCache.get( key ) )
			return *cached;

		FT_Face face{ nullptr };
		bool found = false;
		if ( library && FT_New_Face( library, path.c_str(), faceIndex, &face ) == 0 ) {
			FT_ULong length = 0;
			found = FT_Load_Sfnt_Table( face, tag, 0, nullptr, &length ) == 0 && length > 0;
			FT_Done_Face( face );
		}

		probeCache.put( std::move( key ), found );
		return found;
	}

	bool findFaceIndex( const std::string& path, const std::string& postScriptName,
						EE::Uint32& faceIndex ) {
		Lock lock( mutex );
		auto cached = faceIndexCache.find( path );
		if ( cached == faceIndexCache.end() ) {
			FaceIndexCacheEntry entry;
			FT_Face face{ nullptr };
			if ( library && FT_New_Face( library, path.c_str(), -1, &face ) == 0 ) {
				entry.numFaces = face->num_faces;
				FT_Done_Face( face );
				if ( entry.numFaces > 1 ) {
					entry.postScriptNames.reserve( static_cast<std::size_t>( entry.numFaces ) );
					for ( FT_Long i = 0; i < entry.numFaces; ++i ) {
						if ( FT_New_Face( library, path.c_str(), i, &face ) != 0 ) {
							// Some CoreText-only virtual collections expose a face count but no
							// face FreeType can open. Do not repeat the same failure for every
							// advertised face.
							if ( i == 0 ) {
								entry.numFaces = -1;
								break;
							}
							continue;
						}
						const char* facePostScriptName = FT_Get_Postscript_Name( face );
						if ( facePostScriptName )
							entry.postScriptNames.emplace_back( facePostScriptName,
																static_cast<EE::Uint32>( i ) );
						FT_Done_Face( face );
					}
				}
			}
			cached = faceIndexCache.emplace( path, std::move( entry ) ).first;
		}

		if ( cached->second.numFaces == 1 ) {
			faceIndex = 0;
			return true;
		}
		if ( postScriptName.empty() )
			return false;
		for ( const auto& face : cached->second.postScriptNames ) {
			if ( postScriptName == face.first ) {
				faceIndex = face.second;
				return true;
			}
		}
		return false;
	}

	void clearProbeCache() {
		Lock lock( mutex );
		probeCache.clear();
		faceIndexCache.clear();
	}
};

std::shared_ptr<FreeTypeState> gFtState;
Mutex gStateInitMutex;

std::shared_ptr<FreeTypeState> getFTState() {
	Lock lock( gStateInitMutex );
	if ( !gFtState )
		gFtState = std::make_shared<FreeTypeState>();
	return gFtState;
}

void destroyFTState() {
	Lock lock( gStateInitMutex );
	gFtState.reset();
}

void clearFTProbeCache() {
	std::shared_ptr<FreeTypeState> state;
	{
		Lock lock( gStateInitMutex );
		state = gFtState;
	}
	if ( state )
		state->clearProbeCache();
}

bool fontHasSfntTable( const std::string& path, FT_ULong tag, EE::Uint32 faceIndex ) {
	std::shared_ptr<FreeTypeState> state = getFTState();
	return state && state->hasSfntTable( path, tag, faceIndex );
}

bool fontHasSvgTable( const std::string& path, EE::Uint32 faceIndex ) {
	return fontHasSfntTable( path, FT_MAKE_TAG( 'S', 'V', 'G', ' ' ), faceIndex );
}

} // namespace

namespace EE { namespace Graphics {

static void destroyNativeFontResolverState();

SINGLETON_DECLARE_IMPLEMENTATION( SystemFontResolver )

std::atomic<bool> SystemFontResolver::sEnabled{ false };

SystemFontResolver::SystemFontResolver() {}

SystemFontResolver::~SystemFontResolver() {
	sEnabled.store( false, std::memory_order_release );
	invalidateCache();
	destroyNativeFontResolverState();
	destroyFTState();
}

void SystemFontResolver::setEnabled( bool enabled ) {
	// Enabling establishes the invariant used by hot glyph lookup paths: an enabled resolver always
	// has an initialized singleton. Font enumeration remains lazy and can be warmed on a worker.
	if ( enabled )
		instance();
	sEnabled.store( enabled, std::memory_order_release );
}

bool SystemFontResolver::isEnabled() {
	return sEnabled.load( std::memory_order_acquire );
}

void SystemFontResolver::invalidateCache() {
	{
		Lock lock( mMutex );
		mResolveCache.clear();
		mGenericCache.clear();
		mCodepointFallbackCache.clear();
		mFontList.clear();
		mGenericFallbacks.clear();
		mFontListPopulated.store( false, std::memory_order_release );
	}
	clearFTProbeCache();
}

static std::string normalizeFamily( const std::string& family ) {
	return String::toLower( String::trim( family ) );
}

static const char* genericFamilyStrings[] = { "",		 "serif",	"sans-serif", "monospace",
											  "cursive", "fantasy", "system-ui",  "emoji" };

GenericFamily SystemFontResolver::genericFamilyFromName( const std::string& name ) {
	std::string lower = String::toLower( String::trim( name ) );
	for ( int i = 1; i <= static_cast<int>( GenericFamily::Emoji ); ++i ) {
		if ( lower == genericFamilyStrings[i] )
			return static_cast<GenericFamily>( i );
	}
	return GenericFamily::None;
}

void SystemFontResolver::ensureFontListPopulated() const {
	if ( !mFontListPopulated.load( std::memory_order_acquire ) ) {
		Lock lock( mMutex );
		if ( !mFontListPopulated.load( std::memory_order_relaxed ) ) {
			AtomicBoolScopedOp op( mFontListLoading, true );
			populateFontList();
			populateGenericFallbacks();
			mFontListPopulated.store( true, std::memory_order_release );
		}
	}
}

void SystemFontResolver::warmUp() const {
	Clock c;
#if EE_SYSTEM_FONT_NATIVE_MATCHING
	// Rendering uses native, on-demand matching. Prime the small generic set used by UI/CSS without
	// flattening every installed font into mFontList; enumeration is reserved for font-picking
	// APIs.
	resolveGenericCached( GenericFamily::Serif, FontWeight::Normal, false );
	resolveGenericCached( GenericFamily::SansSerif, FontWeight::Normal, false );
	resolveGenericCached( GenericFamily::Monospace, FontWeight::Normal, false );
	resolveGenericCached( GenericFamily::Cursive, FontWeight::Normal, false );
	resolveGenericCached( GenericFamily::Fantasy, FontWeight::Normal, false );
	resolveGenericCached( GenericFamily::SystemUi, FontWeight::Normal, false );
	resolveGenericCached( GenericFamily::Emoji, FontWeight::Normal, false );
#else
	ensureFontListPopulated();
#endif
	Log::info( "SystemFontResolver::warmUp took: %s", c.getElapsedTime().toString() );
}

std::vector<FontDesc> SystemFontResolver::enumerate() {
	ensureFontListPopulated();
	Lock lock( mMutex );
	return mFontList;
}

std::vector<FontDesc> SystemFontResolver::enumerateFamily( const std::string& family ) {
	ensureFontListPopulated();
	Lock lock( mMutex );
	std::vector<FontDesc> result;
	std::string normFamily = normalizeFamily( family );
	for ( const auto& desc : mFontList ) {
		if ( normalizeFamily( desc.family ) == normFamily )
			result.push_back( desc );
	}
	return result;
}

Uint64 SystemFontResolver::makeCacheKey( const std::string& normFamily, FontWeight weight,
										 FontStretch stretch, bool italic ) {
	return ( static_cast<Uint64>( String::hash( normFamily ) ) << 32 ) |
		   ( static_cast<Uint64>( static_cast<Uint16>( weight ) ) << 16 ) |
		   ( static_cast<Uint64>( static_cast<Uint8>( stretch ) ) << 8 ) |
		   ( static_cast<Uint64>( italic ) );
}

int SystemFontResolver::scoreMatch( const FontQuery& query, const FontDesc& candidate ) {
	int score = 0;
	bool familyMatched = false;

	std::string qFamily = normalizeFamily( query.family );
	std::string cFamily = normalizeFamily( candidate.family );

	if ( cFamily.empty() )
		return -1;

	if ( qFamily.empty() )
		return -1;

	if ( cFamily == qFamily ) {
		score -= 100;
		familyMatched = true;
	} else if ( String::startsWith( cFamily, qFamily ) ) {
		score -= 60;
		familyMatched = true;
	} else if ( String::startsWith( qFamily, cFamily ) ) {
		score -= 50;
		familyMatched = true;
	} else {
		score += 200;
	}

	if ( candidate.monospace && qFamily == "monospace" )
		score -= 50;

	int weightDiff =
		eeabs( static_cast<int>( candidate.weight ) - static_cast<int>( query.weight ) );
	score += weightDiff / 100;

	int stretchDiff =
		eeabs( static_cast<int>( candidate.stretch ) - static_cast<int>( query.stretch ) );
	score += stretchDiff * 10;

	if ( candidate.italic == query.italic )
		score -= 30;
	else
		score += 40;

	return familyMatched ? score : -1;
}

FontDesc SystemFontResolver::resolve( const FontQuery& query ) {
	if ( query.family.empty() )
		return FontDesc();

	std::string normFamily = normalizeFamily( query.family );
	Uint64 key = makeCacheKey( normFamily, query.weight, query.stretch, query.italic );
	{
		Lock lock( mMutex );
		auto cacheIt = mResolveCache.find( key );
		if ( cacheIt != mResolveCache.end() )
			return cacheIt->second;
	}

	GenericFamily generic = genericFamilyFromName( query.family );
	if ( generic != GenericFamily::None ) {
		FontDesc result = resolveGenericCached( generic, query.weight, query.italic );
		Lock lock( mMutex );
		mResolveCache[key] = result;
		return result;
	}

#if EE_SYSTEM_FONT_NATIVE_MATCHING
	FontDesc nativeMatch = matchFont( query );
	{
		Lock lock( mMutex );
		mResolveCache[key] = nativeMatch;
	}
	return nativeMatch;
#else
	ensureFontListPopulated();
	Lock lock( mMutex );
	auto cacheIt = mResolveCache.find( key );
	if ( cacheIt != mResolveCache.end() )
		return cacheIt->second;

	FontDesc best;
	int bestScore = 100000;

	for ( const auto& desc : mFontList ) {
		int score = scoreMatch( query, desc );
		if ( score != -1 && score < bestScore ) {
			bestScore = score;
			best = desc;
		}
	}

	if ( bestScore == 100000 )
		mResolveCache[key] = FontDesc();
	else
		mResolveCache[key] = best;
	return mResolveCache[key];
#endif
}

FontDesc SystemFontResolver::resolveFromNamesList( const std::string& namesList, FontWeight weight,
												   bool italic ) {
	FontDesc result;
	String::readBySeparatorStoppable(
		namesList,
		[&result, weight, italic]( std::string_view name ) {
			name = String::trim( name, ' ' );
			name = String::trim( name, '\'' );
			name = String::trim( name, '"' );
			FontQuery query;
			query.family = std::string{ name };
			query.weight = weight;
			query.italic = italic;
			result = SystemFontResolver::instance()->resolve( query );
			return !result.path.empty();
		},
		',' );

	return result;
}

FontDesc SystemFontResolver::resolveGeneric( GenericFamily generic, FontWeight weight,
											 bool italic ) {
	return resolveGenericCached( generic, weight, italic );
}

FontDesc SystemFontResolver::resolveGenericCached( GenericFamily generic, FontWeight weight,
												   bool italic ) const {
	if ( generic == GenericFamily::None )
		return {};

	Uint32 cacheKey = ( static_cast<Uint32>( generic ) << 16 ) |
					  ( static_cast<Uint32>( weight ) << 1 ) | ( italic ? 1 : 0 );
	{
		Lock lock( mMutex );
		auto it = mGenericCache.find( cacheKey );
		if ( it != mGenericCache.end() )
			return it->second;
	}

	FontDesc result;

#if EE_SYSTEM_FONT_NATIVE_MATCHING
	result = matchGenericFont( generic, weight, italic );
#else
	ensureFontListPopulated();
	{
		Lock listLock( mMutex );
		auto cached = mGenericCache.find( cacheKey );
		if ( cached != mGenericCache.end() )
			return cached->second;

		for ( const auto& entry : mGenericFallbacks ) {
			if ( entry.generic == generic ) {
				int entryWeight = static_cast<int>( entry.desc.weight );
				int queryWeight = static_cast<int>( weight );
				int weightDiff = eeabs( entryWeight - queryWeight );
				bool styleMatch = entry.desc.italic == italic;
				int bestWeightDiff =
					result.path.empty()
						? 100000
						: eeabs( static_cast<int>( result.weight ) - static_cast<int>( weight ) );
				bool bestStyleMatch = result.path.empty() ? false : ( result.italic == italic );

				if ( styleMatch && !bestStyleMatch ) {
					result = entry.desc;
				} else if ( styleMatch == bestStyleMatch &&
							( result.path.empty() || weightDiff < bestWeightDiff ) ) {
					result = entry.desc;
				}
			}
		}
	}
#endif

	Lock lock( mMutex );
	mGenericCache[cacheKey] = result;
	return result;
}

FontDesc SystemFontResolver::getSystemFont() const {
	return resolveGenericCached( GenericFamily::SystemUi, FontWeight::Normal, false );
}

FontDesc SystemFontResolver::getSystemMonospaceFont() const {
	return resolveGenericCached( GenericFamily::Monospace, FontWeight::Normal, false );
}

FontDesc SystemFontResolver::getFallbackForCodepoint( Uint32 codepoint, FontWeight weight,
													  bool italic ) {
	const bool isEmoji = Font::isEmojiCodePoint( codepoint );

	{
		Lock lock( mMutex );
		auto it = mCodepointFallbackCache.find( codepoint );
		if ( it != mCodepointFallbackCache.end() ) {
			if ( it->second.path.empty() )
				return FontDesc();
			FontDesc result = it->second;
			result.weight = weight;
			result.italic = italic;
			return result;
		}
	}

	auto coversCodepoint = [&]( const FontDesc& candidate ) {
		return !candidate.path.empty() &&
			   fontContainsCodepoint( candidate.path, codepoint, candidate.faceIndex ) &&
			   !( isEmoji && fontHasSvgTable( candidate.path, candidate.faceIndex ) );
	};
	FontDesc nativeMatch = matchFallbackForCodepoint( codepoint, weight, italic, isEmoji );
	bool matched = coversCodepoint( nativeMatch );
#if defined( EE_SYSTEM_FONT_RESOLVER_FORCE_FONTCONFIG ) || EE_PLATFORM == EE_PLATFORM_LINUX || \
	EE_PLATFORM == EE_PLATFORM_BSD || EE_PLATFORM == EE_PLATFORM_HAIKU
	// A strong emoji family match can outrank charset coverage (e.g. U+2713).
	if ( !matched && isEmoji ) {
		nativeMatch = matchFallbackForCodepoint( codepoint, weight, italic, false );
		matched = coversCodepoint( nativeMatch );
	}
#endif
	if ( matched ) {
		Lock lock( mMutex );
		mCodepointFallbackCache[codepoint] = nativeMatch;
		return nativeMatch;
	}

#if EE_SYSTEM_FONT_NATIVE_MATCHING
	if ( !mFontListPopulated.load( std::memory_order_acquire ) ) {
		Lock lock( mMutex );
		mCodepointFallbackCache[codepoint] = {};
		return {};
	}
#else
	ensureFontListPopulated();
#endif

	static thread_local std::vector<FontDesc> snapshot;
	{
		Lock lock( mMutex );
		snapshot.assign( mFontList.begin(), mFontList.end() );
	}

	for ( const auto& desc : snapshot ) {
		if ( fontContainsCodepoint( desc.path, codepoint, desc.faceIndex ) ) {
			if ( isEmoji && fontHasSvgTable( desc.path, desc.faceIndex ) )
				continue;

			Lock lock( mMutex );
			FontDesc result = desc;
			result.weight = weight;
			result.italic = italic;
			mCodepointFallbackCache[codepoint] = result;
			return result;
		}
	}

	{
		Lock lock( mMutex );
		mCodepointFallbackCache[codepoint] = {};
	}
	return FontDesc();
}

bool SystemFontResolver::fontContainsCodepoint( const std::string& path, Uint32 codepoint,
												Uint32 faceIndex ) {
	std::shared_ptr<FreeTypeState> state = getFTState();
	return state && state->containsCodepoint( path, codepoint, faceIndex );
}

void SystemFontResolver::populateGenericFallbacks() const {
	mGenericFallbacks.clear();

	struct Mapping {
		GenericFamily generic;
		const char* family;
	};

	static const Mapping mappings[] = {
		// Prefer native/open desktop families for CSS generics.
		// Exact requests such as "Arial" or "Verdana" are still handled by resolve().
		{ GenericFamily::Serif, "noto serif" },
		{ GenericFamily::Serif, "dejavu serif" },
		{ GenericFamily::Serif, "liberation serif" },
		{ GenericFamily::Serif, "times new roman" },
		{ GenericFamily::Serif, "times" },
		{ GenericFamily::Serif, "serif" },

		{ GenericFamily::SansSerif, "noto sans" },
		{ GenericFamily::SansSerif, "dejavu sans" },
		{ GenericFamily::SansSerif, "liberation sans" },
		{ GenericFamily::SansSerif, "roboto" },
		{ GenericFamily::SansSerif, "arial" },
		{ GenericFamily::SansSerif, "helvetica" },
		{ GenericFamily::SansSerif, "sans-serif" },

		{ GenericFamily::Monospace, "noto sans mono" },
		{ GenericFamily::Monospace, "dejavu sans mono" },
		{ GenericFamily::Monospace, "liberation mono" },
		{ GenericFamily::Monospace, "droid sans mono" },
		{ GenericFamily::Monospace, "consolas" },
		{ GenericFamily::Monospace, "menlo" },
		{ GenericFamily::Monospace, "monospace" },
		{ GenericFamily::Cursive, "comic sans ms" },
		{ GenericFamily::Cursive, "apple chancery" },
		{ GenericFamily::Cursive, "cursive" },
		{ GenericFamily::Fantasy, "impact" },
		{ GenericFamily::Fantasy, "papyrus" },
		{ GenericFamily::Fantasy, "fantasy" },
		{ GenericFamily::SystemUi, "segoe ui" },
		{ GenericFamily::SystemUi, "sf pro" },
		{ GenericFamily::SystemUi, "dejavu sans" },
		{ GenericFamily::SystemUi, "system-ui" },
		{ GenericFamily::Emoji, "segoe ui emoji" },
		{ GenericFamily::Emoji, "apple color emoji" },
		{ GenericFamily::Emoji, "noto color emoji" },
		{ GenericFamily::Emoji, "emoji" },
	};

	for ( const auto& mapping : mappings ) {
		std::string searchFamily = normalizeFamily( mapping.family );
		for ( const auto& desc : mFontList ) {
			std::string descFamily = normalizeFamily( desc.family );
			if ( descFamily == searchFamily ) {
				mGenericFallbacks.push_back( { mapping.generic, desc } );
			}
		}
	}
}

// =====================================================================
// Platform: Windows (DirectWrite)
// =====================================================================
#if EE_PLATFORM == EE_PLATFORM_WIN

static std::string wideToUtf8( const WCHAR* wstr ) {
	if ( !wstr || !*wstr )
		return {};
	int len = WideCharToMultiByte( CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr );
	if ( len <= 0 )
		return {};
	std::string result( len, '\0' );
	WideCharToMultiByte( CP_UTF8, 0, wstr, -1, &result[0], len, nullptr, nullptr );
	result.resize( len - 1 );
	return result;
}

static std::wstring utf8ToWide( const std::string& str ) {
	if ( str.empty() )
		return {};
	int len = MultiByteToWideChar( CP_UTF8, 0, str.c_str(), -1, nullptr, 0 );
	if ( len <= 0 )
		return {};
	std::wstring result( len, L'\0' );
	MultiByteToWideChar( CP_UTF8, 0, str.c_str(), -1, &result[0], len );
	result.resize( len - 1 );
	return result;
}

static IDWriteFactory* getDWriteFactory() {
	static Microsoft::WRL::ComPtr<IDWriteFactory> sFactory;
	if ( !sFactory ) {
		HRESULT hr = DWriteCreateFactory( DWRITE_FACTORY_TYPE_SHARED, __uuidof( IDWriteFactory ),
										  reinterpret_cast<IUnknown**>( sFactory.GetAddressOf() ) );
		if ( FAILED( hr ) )
			return nullptr;
	}
	return sFactory.Get();
}

class CodepointAnalysisSource final : public IDWriteTextAnalysisSource {
  public:
	explicit CodepointAnalysisSource( Uint32 codepoint ) {
		if ( codepoint <= 0xFFFF ) {
			mText[0] = static_cast<WCHAR>( codepoint );
			mLength = 1;
		} else {
			codepoint -= 0x10000;
			mText[0] = static_cast<WCHAR>( 0xD800 + ( codepoint >> 10 ) );
			mText[1] = static_cast<WCHAR>( 0xDC00 + ( codepoint & 0x3FF ) );
			mLength = 2;
		}
	}

	UINT32 length() const { return mLength; }

	HRESULT STDMETHODCALLTYPE QueryInterface( REFIID iid, void** object ) override {
		if ( !object )
			return E_POINTER;
		if ( iid == __uuidof( IUnknown ) || iid == __uuidof( IDWriteTextAnalysisSource ) ) {
			*object = this;
			return S_OK;
		}
		*object = nullptr;
		return E_NOINTERFACE;
	}

	ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
	ULONG STDMETHODCALLTYPE Release() override { return 1; }

	HRESULT STDMETHODCALLTYPE GetTextAtPosition( UINT32 position, const WCHAR** text,
												 UINT32* length ) override {
		if ( !text || !length )
			return E_POINTER;
		if ( position >= mLength ) {
			*text = nullptr;
			*length = 0;
		} else {
			*text = mText + position;
			*length = mLength - position;
		}
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE GetTextBeforePosition( UINT32 position, const WCHAR** text,
													 UINT32* length ) override {
		if ( !text || !length )
			return E_POINTER;
		if ( position == 0 || position > mLength ) {
			*text = nullptr;
			*length = 0;
		} else {
			*text = mText;
			*length = position;
		}
		return S_OK;
	}

	DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override {
		return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
	}

	HRESULT STDMETHODCALLTYPE GetLocaleName( UINT32 position, UINT32* length,
											 const WCHAR** localeName ) override {
		if ( !length || !localeName )
			return E_POINTER;
		*length = position < mLength ? mLength - position : 0;
		*localeName = L"en-us";
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE GetNumberSubstitution(
		UINT32 position, UINT32* length, IDWriteNumberSubstitution** substitution ) override {
		if ( !length || !substitution )
			return E_POINTER;
		*length = position < mLength ? mLength - position : 0;
		*substitution = nullptr;
		return S_OK;
	}

  private:
	WCHAR mText[2]{};
	UINT32 mLength{ 0 };
};

static FontDesc fontDescFromDWriteFont( IDWriteFont* font, FontWeight weight, bool italic ) {
	using Microsoft::WRL::ComPtr;
	FontDesc desc;
	if ( !font )
		return desc;

	ComPtr<IDWriteFontFamily> family;
	ComPtr<IDWriteLocalizedStrings> familyNames;
	if ( FAILED( font->GetFontFamily( &family ) ) || !family ||
		 FAILED( family->GetFamilyNames( &familyNames ) ) || !familyNames )
		return desc;
	UINT32 nameLength = 0;
	if ( FAILED( familyNames->GetStringLength( 0, &nameLength ) ) )
		return desc;
	std::wstring familyName( nameLength + 1, L'\0' );
	if ( FAILED( familyNames->GetString( 0, &familyName[0], nameLength + 1 ) ) )
		return desc;

	ComPtr<IDWriteFontFace> face;
	if ( FAILED( font->CreateFontFace( &face ) ) || !face )
		return desc;
	UINT32 fileCount = 0;
	if ( FAILED( face->GetFiles( &fileCount, nullptr ) ) || fileCount == 0 )
		return desc;
	std::vector<IDWriteFontFile*> rawFiles( fileCount, nullptr );
	if ( FAILED( face->GetFiles( &fileCount, rawFiles.data() ) ) )
		return desc;
	for ( UINT32 i = 1; i < fileCount; ++i )
		rawFiles[i]->Release();
	ComPtr<IDWriteFontFile> fontFile;
	fontFile.Attach( rawFiles[0] );

	ComPtr<IDWriteFontFileLoader> loader;
	ComPtr<IDWriteLocalFontFileLoader> localLoader;
	if ( FAILED( fontFile->GetLoader( &loader ) ) || !loader ||
		 FAILED( loader.As( &localLoader ) ) || !localLoader )
		return desc;
	const void* key = nullptr;
	UINT32 keySize = 0;
	if ( FAILED( fontFile->GetReferenceKey( &key, &keySize ) ) )
		return desc;
	UINT32 pathLength = 0;
	if ( FAILED( localLoader->GetFilePathLengthFromKey( key, keySize, &pathLength ) ) )
		return desc;
	std::wstring path( pathLength + 1, L'\0' );
	if ( FAILED( localLoader->GetFilePathFromKey( key, keySize, &path[0], pathLength + 1 ) ) )
		return desc;

	desc.family = wideToUtf8( familyName.c_str() );
	desc.path = wideToUtf8( path.c_str() );
	desc.faceIndex = face->GetIndex();
	desc.weight = weight;
	desc.stretch = static_cast<FontStretch>( static_cast<Uint8>( font->GetStretch() ) );
	desc.italic = italic;
	desc.monospace = false;
	ComPtr<IDWriteFont1> font1;
	if ( SUCCEEDED( font->QueryInterface( __uuidof( IDWriteFont1 ), &font1 ) ) && font1 ) {
		DWRITE_PANOSE panose;
		font1->GetPanose( &panose );
		const BYTE* raw = reinterpret_cast<const BYTE*>( &panose );
		desc.monospace = raw[0] == 2 && raw[3] == 9;
	}
	return desc;
}

FontDesc SystemFontResolver::matchFont( const FontQuery& query ) const {
	using Microsoft::WRL::ComPtr;
	IDWriteFactory* factory = getDWriteFactory();
	if ( !factory )
		return {};

	std::wstring familyName = utf8ToWide( query.family );
	if ( familyName.empty() )
		return {};

	ComPtr<IDWriteFontCollection> collection;
	if ( FAILED( factory->GetSystemFontCollection( &collection, FALSE ) ) || !collection )
		return {};
	UINT32 familyIndex = 0;
	BOOL familyExists = FALSE;
	if ( FAILED( collection->FindFamilyName( familyName.c_str(), &familyIndex, &familyExists ) ) ||
		 !familyExists )
		return {};

	ComPtr<IDWriteFontFamily> family;
	if ( FAILED( collection->GetFontFamily( familyIndex, &family ) ) || !family )
		return {};
	ComPtr<IDWriteFont> font;
	if ( FAILED( family->GetFirstMatchingFont(
			 static_cast<DWRITE_FONT_WEIGHT>( static_cast<Uint16>( query.weight ) ),
			 static_cast<DWRITE_FONT_STRETCH>( static_cast<Uint8>( query.stretch ) ),
			 query.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, &font ) ) ||
		 !font )
		return {};
	return fontDescFromDWriteFont( font.Get(), query.weight, query.italic );
}

FontDesc SystemFontResolver::matchGenericFont( GenericFamily generic, FontWeight weight,
											   bool italic ) const {
	static const char* serif[] = { "Times New Roman", "Georgia", nullptr };
	static const char* sansSerif[] = { "Segoe UI", "Arial", nullptr };
	static const char* monospace[] = { "Cascadia Mono", "Consolas", nullptr };
	static const char* cursive[] = { "Comic Sans MS", nullptr };
	static const char* fantasy[] = { "Impact", nullptr };
	static const char* systemUi[] = { "Segoe UI", nullptr };
	static const char* emoji[] = { "Segoe UI Emoji", "Segoe UI Symbol", nullptr };
	const char* const* families = nullptr;
	if ( generic == GenericFamily::Serif )
		families = serif;
	else if ( generic == GenericFamily::SansSerif )
		families = sansSerif;
	else if ( generic == GenericFamily::Monospace )
		families = monospace;
	else if ( generic == GenericFamily::Cursive )
		families = cursive;
	else if ( generic == GenericFamily::Fantasy )
		families = fantasy;
	else if ( generic == GenericFamily::SystemUi )
		families = systemUi;
	else if ( generic == GenericFamily::Emoji )
		families = emoji;

	for ( std::size_t i = 0; families && families[i]; ++i ) {
		FontDesc match = matchFont( { families[i], weight, FontStretch::Normal, italic } );
		if ( !match.path.empty() )
			return match;
	}
	return {};
}

void SystemFontResolver::populateFontList() const {
	using Microsoft::WRL::ComPtr;

	IDWriteFactory* factory = getDWriteFactory();
	if ( !factory )
		return;

	ComPtr<IDWriteFontCollection> collection;
	HRESULT hr = factory->GetSystemFontCollection( &collection, FALSE );
	if ( FAILED( hr ) || !collection )
		return;

	UINT32 familyCount = collection->GetFontFamilyCount();

	for ( UINT32 i = 0; i < familyCount; ++i ) {
		ComPtr<IDWriteFontFamily> fontFamily;
		hr = collection->GetFontFamily( i, &fontFamily );
		if ( FAILED( hr ) || !fontFamily )
			continue;

		ComPtr<IDWriteLocalizedStrings> familyNames;
		hr = fontFamily->GetFamilyNames( &familyNames );
		if ( FAILED( hr ) || !familyNames )
			continue;

		UINT32 nameLen = 0;
		hr = familyNames->GetStringLength( 0, &nameLen );
		if ( FAILED( hr ) )
			continue;

		std::wstring familyNameW( nameLen + 1, L'\0' );
		familyNames->GetString( 0, &familyNameW[0], nameLen + 1 );

		std::string familyName = wideToUtf8( familyNameW.c_str() );
		if ( familyName.empty() )
			continue;

		UINT32 fontCount = fontFamily->GetFontCount();
		for ( UINT32 j = 0; j < fontCount; ++j ) {
			ComPtr<IDWriteFont> dwriteFont;
			hr = fontFamily->GetFont( j, &dwriteFont );
			if ( FAILED( hr ) || !dwriteFont )
				continue;

			if ( dwriteFont->IsSymbolFont() )
				continue;

			DWRITE_FONT_WEIGHT dwWeight = dwriteFont->GetWeight();
			DWRITE_FONT_STRETCH dwStretch = dwriteFont->GetStretch();
			DWRITE_FONT_STYLE dwStyle = dwriteFont->GetStyle();

			ComPtr<IDWriteFontFace> fontFace;
			hr = dwriteFont->CreateFontFace( &fontFace );
			if ( FAILED( hr ) || !fontFace )
				continue;

			UINT32 fileCount = 0;
			hr = fontFace->GetFiles( &fileCount, nullptr );
			if ( FAILED( hr ) || fileCount == 0 )
				continue;

			// Get raw pointers temporarily, then immediately take ownership
			std::vector<IDWriteFontFile*> rawFiles( fileCount, nullptr );
			hr = fontFace->GetFiles( &fileCount, rawFiles.data() );
			if ( FAILED( hr ) )
				continue;

			for ( UINT32 k = 0; k < fileCount; ++k ) {
				ComPtr<IDWriteFontFile> fontFile;
				fontFile.Attach( rawFiles[k] ); // Attach takes ownership and guarantees Release()

				ComPtr<IDWriteFontFileLoader> loader;
				hr = fontFile->GetLoader( &loader );
				if ( FAILED( hr ) || !loader )
					continue;

				ComPtr<IDWriteLocalFontFileLoader> localLoader;
				hr = loader.As( &localLoader ); // .As() replaces QueryInterface boilerplate
				if ( FAILED( hr ) || !localLoader )
					continue;

				const void* refKey = nullptr;
				UINT32 refKeySize = 0;
				hr = fontFile->GetReferenceKey( &refKey, &refKeySize );
				if ( FAILED( hr ) )
					continue;

				UINT32 pathLen = 0;
				hr = localLoader->GetFilePathLengthFromKey( refKey, refKeySize, &pathLen );
				if ( FAILED( hr ) )
					continue;

				std::wstring filePathW( pathLen + 1, L'\0' );
				hr = localLoader->GetFilePathFromKey( refKey, refKeySize, &filePathW[0],
													  pathLen + 1 );
				if ( FAILED( hr ) )
					continue;

				std::string filePath = wideToUtf8( filePathW.c_str() );
				if ( filePath.empty() )
					continue;

				FontDesc desc;
				desc.family = familyName;
				desc.path = filePath;
				desc.faceIndex = fontFace->GetIndex();
				desc.weight = static_cast<FontWeight>( static_cast<Uint16>( dwWeight ) );
				desc.stretch = static_cast<FontStretch>( static_cast<Uint8>( dwStretch ) );
				desc.italic =
					( dwStyle == DWRITE_FONT_STYLE_ITALIC || dwStyle == DWRITE_FONT_STYLE_OBLIQUE );
				desc.monospace = false;

#ifdef _MSC_VER
				__if_exists( IDWriteFont1 ) {
#else
				{
#endif
					ComPtr<IDWriteFont1> dwriteFont1;
					if ( SUCCEEDED( dwriteFont.As( &dwriteFont1 ) ) && dwriteFont1 ) {
						DWRITE_PANOSE panose;
						dwriteFont1->GetPanose( &panose );
						const BYTE* raw = reinterpret_cast<const BYTE*>( &panose );
						desc.monospace = ( raw[0] == 2 && raw[3] == 9 );
					}
				}

				mFontList.push_back( desc );
			}
		}
	}
}

// =====================================================================
// Platform: macOS / iOS (Core Text)
// =====================================================================
#elif ( EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS ) && \
	!defined( EE_SYSTEM_FONT_RESOLVER_FORCE_FONTCONFIG )

static std::string cfStringToStd( CFStringRef str ) {
	if ( !str )
		return {};
	CFIndex len = CFStringGetLength( str );
	CFIndex maxLen = CFStringGetMaximumSizeForEncoding( len, kCFStringEncodingUTF8 );
	std::string result( maxLen, '\0' );
	CFStringGetCString( str, &result[0], maxLen, kCFStringEncodingUTF8 );
	result.resize( strlen( result.c_str() ) );
	return result;
}

static FontWeight ctWeightToFontWeight( CGFloat weight ) {
	if ( weight <= -0.8 )
		return FontWeight::Thin;
	if ( weight <= -0.6 )
		return FontWeight::ExtraLight;
	if ( weight <= -0.4 )
		return FontWeight::Light;
	if ( weight <= 0.0 )
		return FontWeight::Normal;
	if ( weight <= 0.2 )
		return FontWeight::Medium;
	if ( weight <= 0.3 )
		return FontWeight::SemiBold;
	if ( weight <= 0.4 )
		return FontWeight::Bold;
	if ( weight <= 0.6 )
		return FontWeight::ExtraBold;
	return FontWeight::Black;
}

static FontStretch ctWidthToFontStretch( CGFloat width ) {
	if ( width <= -0.8 )
		return FontStretch::UltraCondensed;
	if ( width <= -0.6 )
		return FontStretch::ExtraCondensed;
	if ( width <= -0.4 )
		return FontStretch::Condensed;
	if ( width <= -0.2 )
		return FontStretch::SemiCondensed;
	if ( width <= 0.1 )
		return FontStretch::Normal;
	if ( width <= 0.4 )
		return FontStretch::SemiExpanded;
	if ( width <= 0.6 )
		return FontStretch::Expanded;
	if ( width <= 0.8 )
		return FontStretch::ExtraExpanded;
	return FontStretch::UltraExpanded;
}

static CGFloat fontWeightToCTWeight( FontWeight weight ) {
	switch ( weight ) {
		case FontWeight::Thin:
			return -0.8;
		case FontWeight::ExtraLight:
			return -0.6;
		case FontWeight::Light:
			return -0.4;
		case FontWeight::Normal:
			return 0.0;
		case FontWeight::Medium:
			return 0.2;
		case FontWeight::SemiBold:
			return 0.3;
		case FontWeight::Bold:
			return 0.4;
		case FontWeight::ExtraBold:
			return 0.6;
		case FontWeight::Black:
			return 0.8;
	}
	return 0.0;
}

static CGFloat fontStretchToCTWidth( FontStretch stretch ) {
	switch ( stretch ) {
		case FontStretch::UltraCondensed:
			return -0.8;
		case FontStretch::ExtraCondensed:
			return -0.6;
		case FontStretch::Condensed:
			return -0.4;
		case FontStretch::SemiCondensed:
			return -0.2;
		case FontStretch::Normal:
			return 0.0;
		case FontStretch::SemiExpanded:
			return 0.4;
		case FontStretch::Expanded:
			return 0.6;
		case FontStretch::ExtraExpanded:
			return 0.8;
		case FontStretch::UltraExpanded:
			return 1.0;
	}
	return 0.0;
}

static FontDesc fontDescFromCTFont( CTFontRef font, FontWeight weight, bool italic ) {
	FontDesc desc;
	if ( !font )
		return desc;

	CTFontDescriptorRef descriptor = CTFontCopyFontDescriptor( font );
	if ( !descriptor )
		return desc;
	CFURLRef url =
		static_cast<CFURLRef>( CTFontDescriptorCopyAttribute( descriptor, kCTFontURLAttribute ) );
	CFRelease( descriptor );
	if ( !url )
		return desc;
	CFStringRef pathRef = CFURLCopyFileSystemPath( url, kCFURLPOSIXPathStyle );
	CFRelease( url );
	desc.path = cfStringToStd( pathRef );
	if ( pathRef )
		CFRelease( pathRef );
	if ( desc.path.empty() )
		return {};
	// These are virtual CoreText resources rather than normal sfnt files. Attempting to open one
	// with FreeType is both unsuccessful and expensive (some are tens of megabytes).
	if ( desc.path.find( "/FontServices.framework/Resources/Reserved/" ) != std::string::npos )
		return {};

	CFStringRef familyRef = CTFontCopyFamilyName( font );
	desc.family = cfStringToStd( familyRef );
	if ( familyRef )
		CFRelease( familyRef );
	CFStringRef postScriptNameRef = CTFontCopyPostScriptName( font );
	std::string postScriptName = cfStringToStd( postScriptNameRef );
	if ( postScriptNameRef )
		CFRelease( postScriptNameRef );

	std::shared_ptr<FreeTypeState> ftState = getFTState();
	if ( !ftState || !ftState->findFaceIndex( desc.path, postScriptName, desc.faceIndex ) )
		return {};

	CGFloat widthValue = 0.0;
	CFDictionaryRef traits = CTFontCopyTraits( font );
	if ( traits ) {
		CFNumberRef widthNumber =
			static_cast<CFNumberRef>( CFDictionaryGetValue( traits, kCTFontWidthTrait ) );
		if ( widthNumber )
			CFNumberGetValue( widthNumber, kCFNumberCGFloatType, &widthValue );
		CFRelease( traits );
	}
	desc.weight = weight;
	desc.stretch = ctWidthToFontStretch( widthValue );
	desc.italic = italic;
	desc.monospace = ( CTFontGetSymbolicTraits( font ) & kCTFontMonoSpaceTrait ) != 0;
	return desc;
}

FontDesc SystemFontResolver::matchFont( const FontQuery& query ) const {
	CFStringRef family = CFStringCreateWithCString( kCFAllocatorDefault, query.family.c_str(),
													kCFStringEncodingUTF8 );
	if ( !family )
		return {};

	CGFloat weightValue = fontWeightToCTWeight( query.weight );
	CGFloat widthValue = fontStretchToCTWidth( query.stretch );
	int symbolicValue = query.italic ? kCTFontItalicTrait : 0;
	CFNumberRef weight = CFNumberCreate( kCFAllocatorDefault, kCFNumberCGFloatType, &weightValue );
	CFNumberRef width = CFNumberCreate( kCFAllocatorDefault, kCFNumberCGFloatType, &widthValue );
	CFNumberRef symbolic = CFNumberCreate( kCFAllocatorDefault, kCFNumberIntType, &symbolicValue );
	const void* traitKeys[] = { kCTFontWeightTrait, kCTFontWidthTrait, kCTFontSymbolicTrait };
	const void* traitValues[] = { weight, width, symbolic };
	CFDictionaryRef traits =
		CFDictionaryCreate( kCFAllocatorDefault, traitKeys, traitValues, 3,
							&kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks );
	CFRelease( weight );
	CFRelease( width );
	CFRelease( symbolic );

	const void* descriptorKeys[] = { kCTFontFamilyNameAttribute, kCTFontTraitsAttribute };
	const void* descriptorValues[] = { family, traits };
	CFDictionaryRef attributes =
		CFDictionaryCreate( kCFAllocatorDefault, descriptorKeys, descriptorValues, 2,
							&kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks );
	CFRelease( traits );
	CTFontDescriptorRef queryDescriptor = CTFontDescriptorCreateWithAttributes( attributes );
	CFRelease( attributes );

	const void* mandatoryValue = kCTFontFamilyNameAttribute;
	CFSetRef mandatoryFamily =
		CFSetCreate( kCFAllocatorDefault, &mandatoryValue, 1, &kCFTypeSetCallBacks );
	CTFontDescriptorRef matchedDescriptor =
		queryDescriptor
			? CTFontDescriptorCreateMatchingFontDescriptor( queryDescriptor, mandatoryFamily )
			: nullptr;
	CFRelease( mandatoryFamily );
	if ( queryDescriptor )
		CFRelease( queryDescriptor );
	CFRelease( family );
	if ( !matchedDescriptor )
		return {};

	CTFontRef font = CTFontCreateWithFontDescriptor( matchedDescriptor, 12.0, nullptr );
	CFRelease( matchedDescriptor );
	FontDesc desc = fontDescFromCTFont( font, query.weight, query.italic );
	if ( font )
		CFRelease( font );
	return desc;
}

FontDesc SystemFontResolver::matchGenericFont( GenericFamily generic, FontWeight weight,
											   bool italic ) const {
	if ( generic == GenericFamily::None )
		return {};

	if ( generic == GenericFamily::SystemUi ) {
		CTFontRef systemFont = CTFontCreateUIFontForLanguage( kCTFontUIFontSystem, 12.0, nullptr );
		if ( !systemFont )
			return {};
		CFStringRef familyRef = CTFontCopyFamilyName( systemFont );
		CFRelease( systemFont );
		std::string family = cfStringToStd( familyRef );
		if ( familyRef )
			CFRelease( familyRef );
		if ( family.empty() )
			return {};
		return matchFont( { family, weight, FontStretch::Normal, italic } );
	}

	const char* family = nullptr;
	switch ( generic ) {
		case GenericFamily::Serif:
			family = "Times";
			break;
		case GenericFamily::SansSerif:
			family = "Helvetica";
			break;
		case GenericFamily::Monospace:
			family = "Menlo";
			break;
		case GenericFamily::Cursive:
			family = "Apple Chancery";
			break;
		case GenericFamily::Fantasy:
			family = "Papyrus";
			break;
		case GenericFamily::Emoji:
			family = "Apple Color Emoji";
			break;
		case GenericFamily::None:
		case GenericFamily::SystemUi:
			break;
	}
	return family ? matchFont( { family, weight, FontStretch::Normal, italic } ) : FontDesc{};
}

void SystemFontResolver::populateFontList() const {
	CTFontCollectionRef collection = CTFontCollectionCreateFromAvailableFonts( nullptr );
	if ( !collection )
		return;
	CFArrayRef descriptors = CTFontCollectionCreateMatchingFontDescriptors( collection );
	CFRelease( collection );
	if ( !descriptors )
		return;

	CFIndex count = CFArrayGetCount( descriptors );
	std::shared_ptr<FreeTypeState> ftState = getFTState();
	if ( !ftState ) {
		CFRelease( descriptors );
		return;
	}
	mFontList.reserve( mFontList.size() + static_cast<std::size_t>( count ) );

	for ( CFIndex i = 0; i < count; ++i ) {
		CTFontDescriptorRef desc =
			static_cast<CTFontDescriptorRef>( CFArrayGetValueAtIndex( descriptors, i ) );

		CFURLRef url =
			static_cast<CFURLRef>( CTFontDescriptorCopyAttribute( desc, kCTFontURLAttribute ) );
		if ( !url )
			continue;

		CFStringRef pathRef = CFURLCopyFileSystemPath( url, kCFURLPOSIXPathStyle );
		CFRelease( url );

		std::string fontPath = cfStringToStd( pathRef );
		if ( pathRef )
			CFRelease( pathRef );

		if ( fontPath.empty() )
			continue;

		CFStringRef postScriptNameRef =
			static_cast<CFStringRef>( CTFontDescriptorCopyAttribute( desc, kCTFontNameAttribute ) );
		std::string postScriptName = cfStringToStd( postScriptNameRef );
		if ( postScriptNameRef )
			CFRelease( postScriptNameRef );

		CFStringRef familyRef = static_cast<CFStringRef>(
			CTFontDescriptorCopyAttribute( desc, kCTFontFamilyNameAttribute ) );
		std::string family = cfStringToStd( familyRef );
		if ( familyRef )
			CFRelease( familyRef );
		if ( family.empty() )
			continue;

		CFDictionaryRef traits = static_cast<CFDictionaryRef>(
			CTFontDescriptorCopyAttribute( desc, kCTFontTraitsAttribute ) );
		CGFloat weightVal = 0.0;
		CGFloat widthVal = 0.0;
		CGFloat slantVal = 0.0;
		int isMono = 0;

		if ( traits ) {
			CFNumberRef weightNum =
				static_cast<CFNumberRef>( CFDictionaryGetValue( traits, kCTFontWeightTrait ) );
			if ( weightNum )
				CFNumberGetValue( weightNum, kCFNumberCGFloatType, &weightVal );

			CFNumberRef widthNum =
				static_cast<CFNumberRef>( CFDictionaryGetValue( traits, kCTFontWidthTrait ) );
			if ( widthNum )
				CFNumberGetValue( widthNum, kCFNumberCGFloatType, &widthVal );

			CFNumberRef slantNum =
				static_cast<CFNumberRef>( CFDictionaryGetValue( traits, kCTFontSlantTrait ) );
			if ( slantNum )
				CFNumberGetValue( slantNum, kCFNumberCGFloatType, &slantVal );

			CFNumberRef symbolicTraitsNum =
				static_cast<CFNumberRef>( CFDictionaryGetValue( traits, kCTFontSymbolicTrait ) );
			if ( symbolicTraitsNum ) {
				int symbolicTraits = 0;
				CFNumberGetValue( symbolicTraitsNum, kCFNumberIntType, &symbolicTraits );
				isMono = ( symbolicTraits & kCTFontMonoSpaceTrait ) != 0;
			}

			CFRelease( traits );
		}

		FontDesc fontDesc;
		fontDesc.family = std::move( family );
		fontDesc.path = std::move( fontPath );
		// A descriptor's position in the CoreText collection is unrelated to its face index inside
		// a TTC. Match the PostScript name against the actual file faces; each collection file is
		// scanned once.
		if ( !ftState->findFaceIndex( fontDesc.path, postScriptName, fontDesc.faceIndex ) )
			continue;
		fontDesc.weight = ctWeightToFontWeight( weightVal );
		fontDesc.stretch = ctWidthToFontStretch( widthVal );
		fontDesc.italic = ( slantVal > 0.0 );
		fontDesc.monospace = ( isMono != 0 );

		mFontList.push_back( std::move( fontDesc ) );
	}

	CFRelease( descriptors );
}

// =====================================================================
// Platform: Linux / FreeBSD / Haiku (Fontconfig — dynamically loaded)
// =====================================================================
#elif defined( EE_SYSTEM_FONT_RESOLVER_FORCE_FONTCONFIG ) || EE_PLATFORM == EE_PLATFORM_LINUX || \
	EE_PLATFORM == EE_PLATFORM_BSD || EE_PLATFORM == EE_PLATFORM_HAIKU

struct FcLib {
	void* handle{ nullptr };

	using FcChar8 = unsigned char;
	using FcBool = int;
	using FcResult = int;

	struct FcConfig;
	struct FcPattern;
	struct FcCharSet;
	struct FcObjectSet;
	struct FcFontSet {
		int nfont;
		int sfont;
		FcPattern** fonts;
	};

	static constexpr int FcResultMatch = 0;

	static constexpr int FC_WEIGHT_THIN = 0;
	static constexpr int FC_WEIGHT_EXTRALIGHT = 40;
	static constexpr int FC_WEIGHT_LIGHT = 50;
	static constexpr int FC_WEIGHT_REGULAR = 80;
	static constexpr int FC_WEIGHT_MEDIUM = 100;
	static constexpr int FC_WEIGHT_SEMIBOLD = 180;
	static constexpr int FC_WEIGHT_BOLD = 200;
	static constexpr int FC_WEIGHT_EXTRABOLD = 205;
	static constexpr int FC_WEIGHT_BLACK = 210;

	static constexpr int FC_WIDTH_ULTRACONDENSED = 50;
	static constexpr int FC_WIDTH_EXTRACONDENSED = 63;
	static constexpr int FC_WIDTH_CONDENSED = 75;
	static constexpr int FC_WIDTH_SEMICONDENSED = 87;
	static constexpr int FC_WIDTH_NORMAL = 100;
	static constexpr int FC_WIDTH_SEMIEXPANDED = 113;
	static constexpr int FC_WIDTH_EXPANDED = 125;
	static constexpr int FC_WIDTH_EXTRAEXPANDED = 150;

	static constexpr int FC_SLANT_ROMAN = 0;
	static constexpr int FC_SLANT_ITALIC = 100;
	static constexpr int FC_SLANT_OBLIQUE = 110;

	static constexpr int FC_PROPORTIONAL = 0;
	static constexpr int FC_DUAL = 90;
	static constexpr int FC_MONO = 100;

	FcConfig* ( *InitLoadConfigAndFonts )( void );
	void ( *ConfigDestroy )( FcConfig* );
	void ( *Fini )( void );
	FcPattern* ( *PatternCreate )( void );
	FcObjectSet* ( *ObjectSetCreate )( void );
	FcBool ( *ObjectSetAdd )( FcObjectSet*, const char* );
	FcFontSet* ( *FontList )( FcConfig*, FcPattern*, FcObjectSet* );
	void ( *PatternDestroy )( FcPattern* );
	void ( *ObjectSetDestroy )( FcObjectSet* );
	void ( *FontSetDestroy )( FcFontSet* );
	FcResult ( *PatternGetString )( const FcPattern*, const char*, int, FcChar8** );
	FcResult ( *PatternGetInteger )( const FcPattern*, const char*, int, int* );
	FcBool ( *PatternAddString )( FcPattern*, const char*, const FcChar8* );
	FcBool ( *PatternAddInteger )( FcPattern*, const char*, int );
	FcCharSet* ( *CharSetCreate )( void );
	void ( *CharSetDestroy )( FcCharSet* );
	FcBool ( *CharSetAddChar )( FcCharSet*, Uint32 );
	FcBool ( *PatternAddCharSet )( FcPattern*, const char*, const FcCharSet* );
	FcBool ( *ConfigSubstitute )( FcConfig*, FcPattern*, int );
	void ( *DefaultSubstitute )( FcPattern* );
	FcPattern* ( *FontMatch )( FcConfig*, FcPattern*, FcResult* );

	bool load() {
		handle = Sys::loadObject( "libfontconfig.so.1" );
		if ( !handle )
			handle = Sys::loadObject( "libfontconfig.so" );
#if defined( EE_SYSTEM_FONT_RESOLVER_FORCE_FONTCONFIG ) && \
	( EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS )
		if ( !handle )
			handle = Sys::loadObject( "libfontconfig.1.dylib" );
		if ( !handle )
			handle = Sys::loadObject( "/opt/homebrew/lib/libfontconfig.1.dylib" );
		if ( !handle )
			handle = Sys::loadObject( "/usr/local/lib/libfontconfig.1.dylib" );
#endif
		if ( !handle )
			return false;

		InitLoadConfigAndFonts = (decltype( InitLoadConfigAndFonts ))Sys::loadFunction(
			handle, "FcInitLoadConfigAndFonts" );
		ConfigDestroy = (decltype( ConfigDestroy ))Sys::loadFunction( handle, "FcConfigDestroy" );
		Fini = (decltype( Fini ))Sys::loadFunction( handle, "FcFini" );
		PatternCreate = (decltype( PatternCreate ))Sys::loadFunction( handle, "FcPatternCreate" );
		ObjectSetCreate =
			(decltype( ObjectSetCreate ))Sys::loadFunction( handle, "FcObjectSetCreate" );
		ObjectSetAdd = (decltype( ObjectSetAdd ))Sys::loadFunction( handle, "FcObjectSetAdd" );
		FontList = (decltype( FontList ))Sys::loadFunction( handle, "FcFontList" );
		PatternDestroy =
			(decltype( PatternDestroy ))Sys::loadFunction( handle, "FcPatternDestroy" );
		ObjectSetDestroy =
			(decltype( ObjectSetDestroy ))Sys::loadFunction( handle, "FcObjectSetDestroy" );
		FontSetDestroy =
			(decltype( FontSetDestroy ))Sys::loadFunction( handle, "FcFontSetDestroy" );
		PatternGetString =
			(decltype( PatternGetString ))Sys::loadFunction( handle, "FcPatternGetString" );
		PatternGetInteger =
			(decltype( PatternGetInteger ))Sys::loadFunction( handle, "FcPatternGetInteger" );
		PatternAddString =
			(decltype( PatternAddString ))Sys::loadFunction( handle, "FcPatternAddString" );
		PatternAddInteger =
			(decltype( PatternAddInteger ))Sys::loadFunction( handle, "FcPatternAddInteger" );
		CharSetCreate = (decltype( CharSetCreate ))Sys::loadFunction( handle, "FcCharSetCreate" );
		CharSetDestroy =
			(decltype( CharSetDestroy ))Sys::loadFunction( handle, "FcCharSetDestroy" );
		CharSetAddChar =
			(decltype( CharSetAddChar ))Sys::loadFunction( handle, "FcCharSetAddChar" );
		PatternAddCharSet =
			(decltype( PatternAddCharSet ))Sys::loadFunction( handle, "FcPatternAddCharSet" );
		ConfigSubstitute =
			(decltype( ConfigSubstitute ))Sys::loadFunction( handle, "FcConfigSubstitute" );
		DefaultSubstitute =
			(decltype( DefaultSubstitute ))Sys::loadFunction( handle, "FcDefaultSubstitute" );
		FontMatch = (decltype( FontMatch ))Sys::loadFunction( handle, "FcFontMatch" );

		return InitLoadConfigAndFonts && ConfigDestroy && Fini && PatternCreate &&
			   ObjectSetCreate && ObjectSetAdd && FontList && PatternDestroy && ObjectSetDestroy &&
			   FontSetDestroy && PatternGetString && PatternGetInteger && PatternAddString &&
			   PatternAddInteger && CharSetCreate && CharSetDestroy && CharSetAddChar &&
			   PatternAddCharSet && ConfigSubstitute && DefaultSubstitute && FontMatch;
	}

	void finish( FcConfig* config ) {
		if ( config )
			ConfigDestroy( config );
		Fini();
	}

	void unload() {
		if ( handle ) {
			Sys::unloadObject( handle );
			handle = nullptr;
		}
	}
};

struct FontconfigState {
	FcLib fc;
	FcLib::FcConfig* config{ nullptr };
	Mutex mutex;

	FontconfigState() {
		if ( fc.load() )
			config = fc.InitLoadConfigAndFonts();
	}

	~FontconfigState() {
		Lock lock( mutex );
		if ( fc.handle ) {
			fc.finish( config );
			fc.unload();
		}
	}

	bool ready() const { return config != nullptr; }
};

Mutex sFontconfigStateMutex;
std::shared_ptr<FontconfigState> sFontconfigState;

static std::shared_ptr<FontconfigState> getFontconfigState() {
	Lock lock( sFontconfigStateMutex );
	if ( !sFontconfigState )
		sFontconfigState = std::make_shared<FontconfigState>();
	return sFontconfigState;
}

#define FC_W( v ) FcLib::FC_WEIGHT_##v
#define FC_S( v ) FcLib::FC_SLANT_##v
#define FC_WI( v ) FcLib::FC_WIDTH_##v

static FontWeight fcWeightToFontWeight( int fcWeight ) {
	if ( fcWeight <= FC_W( THIN ) )
		return FontWeight::Thin;
	if ( fcWeight <= FC_W( EXTRALIGHT ) )
		return FontWeight::ExtraLight;
	if ( fcWeight <= FC_W( LIGHT ) )
		return FontWeight::Light;
	if ( fcWeight <= FC_W( REGULAR ) )
		return FontWeight::Normal;
	if ( fcWeight <= FC_W( MEDIUM ) )
		return FontWeight::Medium;
	if ( fcWeight <= FC_W( SEMIBOLD ) )
		return FontWeight::SemiBold;
	if ( fcWeight <= FC_W( BOLD ) )
		return FontWeight::Bold;
	if ( fcWeight <= FC_W( EXTRABOLD ) )
		return FontWeight::ExtraBold;
	return FontWeight::Black;
}

static FontStretch fcWidthToFontStretch( int fcWidth ) {
	if ( fcWidth <= FC_WI( ULTRACONDENSED ) )
		return FontStretch::UltraCondensed;
	if ( fcWidth <= FC_WI( EXTRACONDENSED ) )
		return FontStretch::ExtraCondensed;
	if ( fcWidth <= FC_WI( CONDENSED ) )
		return FontStretch::Condensed;
	if ( fcWidth <= FC_WI( SEMICONDENSED ) )
		return FontStretch::SemiCondensed;
	if ( fcWidth <= FC_WI( NORMAL ) )
		return FontStretch::Normal;
	if ( fcWidth <= FC_WI( SEMIEXPANDED ) )
		return FontStretch::SemiExpanded;
	if ( fcWidth <= FC_WI( EXPANDED ) )
		return FontStretch::Expanded;
	if ( fcWidth <= FC_WI( EXTRAEXPANDED ) )
		return FontStretch::ExtraExpanded;
	return FontStretch::UltraExpanded;
}

static int fontWeightToFcWeight( FontWeight weight ) {
	switch ( weight ) {
		case FontWeight::Thin:
			return FC_W( THIN );
		case FontWeight::ExtraLight:
			return FC_W( EXTRALIGHT );
		case FontWeight::Light:
			return FC_W( LIGHT );
		case FontWeight::Normal:
			return FC_W( REGULAR );
		case FontWeight::Medium:
			return FC_W( MEDIUM );
		case FontWeight::SemiBold:
			return FC_W( SEMIBOLD );
		case FontWeight::Bold:
			return FC_W( BOLD );
		case FontWeight::ExtraBold:
			return FC_W( EXTRABOLD );
		case FontWeight::Black:
			return FC_W( BLACK );
	}
	return FC_W( REGULAR );
}

static int fontStretchToFcWidth( FontStretch stretch ) {
	switch ( stretch ) {
		case FontStretch::UltraCondensed:
			return FC_WI( ULTRACONDENSED );
		case FontStretch::ExtraCondensed:
			return FC_WI( EXTRACONDENSED );
		case FontStretch::Condensed:
			return FC_WI( CONDENSED );
		case FontStretch::SemiCondensed:
			return FC_WI( SEMICONDENSED );
		case FontStretch::Normal:
			return FC_WI( NORMAL );
		case FontStretch::SemiExpanded:
			return FC_WI( SEMIEXPANDED );
		case FontStretch::Expanded:
			return FC_WI( EXPANDED );
		case FontStretch::ExtraExpanded:
			return FC_WI( EXTRAEXPANDED );
		case FontStretch::UltraExpanded:
			return 200;
	}
	return FC_WI( NORMAL );
}

static FontDesc fontDescFromFcPattern( FcLib& fc, FcLib::FcPattern* pattern ) {
	FontDesc desc;
	FcLib::FcChar8* family = nullptr;
	FcLib::FcChar8* file = nullptr;
	if ( !pattern || fc.PatternGetString( pattern, "family", 0, &family ) != FcLib::FcResultMatch ||
		 !family || fc.PatternGetString( pattern, "file", 0, &file ) != FcLib::FcResultMatch ||
		 !file )
		return desc;

	int fcIndex = 0;
	int fcWeight = FC_W( REGULAR );
	int fcWidth = FC_WI( NORMAL );
	int fcSlant = FC_S( ROMAN );
	int fcSpacing = FcLib::FC_PROPORTIONAL;
	fc.PatternGetInteger( pattern, "index", 0, &fcIndex );
	fc.PatternGetInteger( pattern, "weight", 0, &fcWeight );
	fc.PatternGetInteger( pattern, "width", 0, &fcWidth );
	fc.PatternGetInteger( pattern, "slant", 0, &fcSlant );
	fc.PatternGetInteger( pattern, "spacing", 0, &fcSpacing );

	desc.family = reinterpret_cast<const char*>( family );
	desc.path = reinterpret_cast<const char*>( file );
	desc.faceIndex = fcIndex >= 0 ? static_cast<Uint32>( fcIndex & 0xFFFF ) : 0;
	desc.weight = fcWeightToFontWeight( fcWeight );
	desc.stretch = fcWidthToFontStretch( fcWidth );
	desc.italic = fcSlant == FC_S( ITALIC ) || fcSlant == FC_S( OBLIQUE );
	// Dual-width fonts use single- and double-cell advances and belong in monospace lists.
	desc.monospace = fcSpacing == FcLib::FC_MONO || fcSpacing == FcLib::FC_DUAL;
	return desc;
}

static FontDesc matchFontconfig( const FontQuery& query, bool requireExactFamily ) {
	std::shared_ptr<FontconfigState> state = getFontconfigState();
	if ( !state || !state->ready() )
		return {};
	Lock stateLock( state->mutex );
	FcLib& fc = state->fc;
	FcLib::FcPattern* pattern = fc.PatternCreate();
	if ( !pattern )
		return {};

	bool validPattern =
		fc.PatternAddString( pattern, "family",
							 reinterpret_cast<const FcLib::FcChar8*>( query.family.c_str() ) ) &&
		fc.PatternAddInteger( pattern, "weight", fontWeightToFcWeight( query.weight ) ) &&
		fc.PatternAddInteger( pattern, "width", fontStretchToFcWidth( query.stretch ) ) &&
		fc.PatternAddInteger( pattern, "slant", query.italic ? FC_S( ITALIC ) : FC_S( ROMAN ) ) &&
		fc.ConfigSubstitute( state->config, pattern, 0 );
	if ( validPattern )
		fc.DefaultSubstitute( pattern );

	FcLib::FcPattern* match = nullptr;
	FcLib::FcResult matchResult{};
	if ( validPattern )
		match = fc.FontMatch( state->config, pattern, &matchResult );
	FontDesc desc;
	if ( match && matchResult == FcLib::FcResultMatch )
		desc = fontDescFromFcPattern( fc, match );
	if ( requireExactFamily && normalizeFamily( desc.family ) != normalizeFamily( query.family ) )
		desc = {};

	if ( match )
		fc.PatternDestroy( match );
	fc.PatternDestroy( pattern );
	return desc;
}

FontDesc SystemFontResolver::matchFont( const FontQuery& query ) const {
	return matchFontconfig( query, true );
}

FontDesc SystemFontResolver::matchGenericFont( GenericFamily generic, FontWeight weight,
											   bool italic ) const {
	const char* family = nullptr;
	switch ( generic ) {
		case GenericFamily::Serif:
			family = "serif";
			break;
		case GenericFamily::SansSerif:
			family = "sans-serif";
			break;
		case GenericFamily::Monospace:
			family = "monospace";
			break;
		case GenericFamily::Cursive:
			family = "cursive";
			break;
		case GenericFamily::Fantasy:
			family = "fantasy";
			break;
		case GenericFamily::SystemUi:
			family = "system-ui";
			break;
		case GenericFamily::Emoji:
			family = "emoji";
			break;
		case GenericFamily::None:
			break;
	}
	return family ? matchFontconfig( { family, weight, FontStretch::Normal, italic }, false )
				  : FontDesc{};
}

void SystemFontResolver::populateFontList() const {
	std::shared_ptr<FontconfigState> state = getFontconfigState();
	if ( !state || !state->ready() ) {
		populateFontListFallback();
		return;
	}
	Lock stateLock( state->mutex );
	FcLib& fc = state->fc;
	FcLib::FcConfig* config = state->config;

	FcLib::FcPattern* pattern = fc.PatternCreate();
	FcLib::FcObjectSet* os = fc.ObjectSetCreate();
	if ( !pattern || !os ) {
		if ( pattern )
			fc.PatternDestroy( pattern );
		if ( os )
			fc.ObjectSetDestroy( os );
		populateFontListFallback();
		return;
	}

	bool objectSetOk = fc.ObjectSetAdd( os, "family" ) && fc.ObjectSetAdd( os, "file" ) &&
					   fc.ObjectSetAdd( os, "index" ) && fc.ObjectSetAdd( os, "weight" ) &&
					   fc.ObjectSetAdd( os, "width" ) && fc.ObjectSetAdd( os, "slant" ) &&
					   fc.ObjectSetAdd( os, "spacing" );
	if ( !objectSetOk ) {
		fc.PatternDestroy( pattern );
		fc.ObjectSetDestroy( os );
		populateFontListFallback();
		return;
	}

	FcLib::FcFontSet* fontSet = fc.FontList( config, pattern, os );

	fc.PatternDestroy( pattern );
	fc.ObjectSetDestroy( os );

	if ( !fontSet ) {
		populateFontListFallback();
		return;
	}

	for ( int i = 0; i < fontSet->nfont; ++i ) {
		FontDesc desc = fontDescFromFcPattern( fc, fontSet->fonts[i] );
		if ( !desc.path.empty() )
			mFontList.push_back( std::move( desc ) );
	}

	fc.FontSetDestroy( fontSet );
}

// =====================================================================
// Platform: Android (XML fallback)
// =====================================================================
#elif EE_PLATFORM == EE_PLATFORM_ANDROID

void SystemFontResolver::populateFontList() const {
	// Android's NDK ASystemFontIterator lacks family name exposure,
	// and AFontMatcher only matches text to a single font.
	// Parsing fonts.xml is the standard way to get logical font families.
	static const char* fontPaths[] = { "/system/etc/fonts.xml", "/system/fonts/fonts.xml",
									   "/vendor/etc/fonts.xml", nullptr };

	const char* xmlPath = nullptr;
	for ( int i = 0; fontPaths[i]; ++i ) {
		if ( FileSystem::fileExists( fontPaths[i] ) ) {
			xmlPath = fontPaths[i];
			break;
		}
	}

	if ( !xmlPath )
		return;

	pugi::xml_document doc;
	pugi::xml_parse_result result = doc.load_file( xmlPath );
	if ( !result )
		return;

	pugi::xml_node families = doc.child( "familyset" );
	if ( !families )
		return;

	for ( pugi::xml_node familyNode : families.children( "family" ) ) {
		std::string familyName = familyNode.attribute( "name" ).as_string();
		if ( familyName.empty() )
			continue;

		for ( pugi::xml_node fontNode : familyNode.children( "font" ) ) {
			std::string fontFile = fontNode.text().as_string();
			if ( fontFile.empty() )
				continue;

			std::string fontPath = "/system/fonts/" + fontFile;
			if ( !FileSystem::fileExists( fontPath ) )
				fontPath = fontFile;

			std::string weightStr = fontNode.attribute( "weight" ).as_string();
			FontWeight weight = FontWeight::Normal;
			if ( !weightStr.empty() )
				weight = static_cast<FontWeight>( std::atoi( weightStr.c_str() ) );

			std::string styleStr = fontNode.attribute( "style" ).as_string();
			bool italic = ( styleStr == "italic" );

			FontDesc desc;
			desc.family = familyName;
			desc.path = fontPath;
			desc.faceIndex = 0;
			desc.weight = weight;
			desc.italic = italic;
			// Note: Android XML doesn't strictly provide a generic monospace flag in this node,
			// so you may need to default to false or infer from the family name.
			desc.monospace = ( familyName.find( "monospace" ) != std::string::npos );

			mFontList.push_back( desc );
		}
	}
}

// =====================================================================
// Platform: Emscripten / Unknown (no system font access)
// =====================================================================
#else

void SystemFontResolver::populateFontList() const {}

#endif

FontDesc SystemFontResolver::matchFallbackForCodepoint( Uint32 codepoint, FontWeight weight,
														bool italic,
														[[maybe_unused]] bool preferEmoji ) const {
#if EE_PLATFORM == EE_PLATFORM_WIN
	using Microsoft::WRL::ComPtr;
	IDWriteFactory* factory = getDWriteFactory();
	if ( !factory )
		return {};
	ComPtr<IDWriteFactory2> factory2;
	if ( FAILED( factory->QueryInterface( __uuidof( IDWriteFactory2 ),
										  reinterpret_cast<void**>( factory2.GetAddressOf() ) ) ) ||
		 !factory2 )
		return {};
	ComPtr<IDWriteFontFallback> fallback;
	if ( FAILED( factory2->GetSystemFontFallback( &fallback ) ) || !fallback )
		return {};

	CodepointAnalysisSource source( codepoint );
	UINT32 mappedLength = 0;
	FLOAT scale = 1.f;
	ComPtr<IDWriteFont> mappedFont;
	HRESULT result =
		fallback->MapCharacters( &source, 0, source.length(), nullptr, nullptr,
								 static_cast<DWRITE_FONT_WEIGHT>( static_cast<Uint16>( weight ) ),
								 italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
								 DWRITE_FONT_STRETCH_NORMAL, &mappedLength, &mappedFont, &scale );
	if ( FAILED( result ) || !mappedFont || mappedLength < source.length() )
		return {};
	return fontDescFromDWriteFont( mappedFont.Get(), weight, italic );
#elif ( EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS ) && \
	!defined( EE_SYSTEM_FONT_RESOLVER_FORCE_FONTCONFIG )
	if ( codepoint > 0x10FFFF || ( codepoint >= 0xD800 && codepoint <= 0xDFFF ) )
		return {};
	UniChar characters[2];
	CFIndex length = 1;
	if ( codepoint <= 0xFFFF ) {
		characters[0] = static_cast<UniChar>( codepoint );
	} else {
		codepoint -= 0x10000;
		characters[0] = static_cast<UniChar>( 0xD800 + ( codepoint >> 10 ) );
		characters[1] = static_cast<UniChar>( 0xDC00 + ( codepoint & 0x3FF ) );
		length = 2;
	}
	CFStringRef text = CFStringCreateWithCharacters( kCFAllocatorDefault, characters, length );
	if ( !text )
		return {};

	CTFontRef baseFont = CTFontCreateWithName( CFSTR( "Helvetica" ), 12.0, nullptr );
	if ( !baseFont ) {
		CFRelease( text );
		return {};
	}
	// Styling the base first can select private virtual fonts (for example PingFangUI.ttc) that
	// CoreText can render but FreeType cannot open. Select coverage from the unstyled base so the
	// descriptor points to a public, renderable font asset. The requested style remains in desc.
	CTFontRef fallbackFont = CTFontCreateForString( baseFont, text, CFRangeMake( 0, length ) );
	FontDesc desc = fontDescFromCTFont( fallbackFont, weight, italic );
	if ( fallbackFont )
		CFRelease( fallbackFont );

	// CoreText can return private virtual fonts that FreeType cannot open. Continue through the
	// native cascade and select the first covering font backed by a FreeType-readable file.
	if ( desc.path.empty() ) {
		CFArrayRef cascade = CTFontCopyDefaultCascadeListForLanguages( baseFont, nullptr );
		if ( cascade ) {
			const CFIndex count = CFArrayGetCount( cascade );
			for ( CFIndex i = 0; i < count && desc.path.empty(); ++i ) {
				CTFontDescriptorRef descriptor =
					static_cast<CTFontDescriptorRef>( CFArrayGetValueAtIndex( cascade, i ) );
				CTFontRef candidate = CTFontCreateWithFontDescriptor( descriptor, 12.0, nullptr );
				CGGlyph glyphs[2]{};
				if ( candidate &&
					 CTFontGetGlyphsForCharacters( candidate, characters, glyphs, length ) )
					desc = fontDescFromCTFont( candidate, weight, italic );
				if ( candidate )
					CFRelease( candidate );
			}
			CFRelease( cascade );
		}
	}
	CFRelease( baseFont );
	CFRelease( text );
	return desc;
#elif defined( EE_SYSTEM_FONT_RESOLVER_FORCE_FONTCONFIG ) || EE_PLATFORM == EE_PLATFORM_LINUX || \
	EE_PLATFORM == EE_PLATFORM_BSD || EE_PLATFORM == EE_PLATFORM_HAIKU
	// Fontconfig caches charset coverage, so ask it to match the codepoint instead of opening every
	// font file with FreeType. Its dynamically loaded API uses process-global internals.
	std::shared_ptr<FontconfigState> state = getFontconfigState();
	if ( !state || !state->ready() )
		return {};
	Lock stateLock( state->mutex );
	FcLib& fc = state->fc;
	FcLib::FcConfig* config = state->config;
	FcLib::FcPattern* pattern = fc.PatternCreate();
	FcLib::FcCharSet* charset = pattern ? fc.CharSetCreate() : nullptr;
	FontDesc desc;
	const bool familyAdded =
		!preferEmoji ||
		( pattern && fc.PatternAddString( pattern, "family",
										  reinterpret_cast<const FcLib::FcChar8*>( "emoji" ) ) );

	if ( familyAdded && charset && fc.CharSetAddChar( charset, codepoint ) &&
		 fc.PatternAddCharSet( pattern, "charset", charset ) &&
		 fc.PatternAddInteger( pattern, "weight", fontWeightToFcWeight( weight ) ) &&
		 fc.PatternAddInteger( pattern, "slant", italic ? FC_S( ITALIC ) : FC_S( ROMAN ) ) &&
		 fc.ConfigSubstitute( config, pattern, 0 ) ) {
		fc.DefaultSubstitute( pattern );
		FcLib::FcResult matchResult{};
		FcLib::FcPattern* match = fc.FontMatch( config, pattern, &matchResult );
		if ( match && matchResult == FcLib::FcResultMatch )
			desc = fontDescFromFcPattern( fc, match );
		if ( !desc.path.empty() ) {
			// Fontconfig may return a nearby style while satisfying the charset query.
			// Preserve the requested style so callers can apply the same policy on every
			// native backend.
			desc.weight = weight;
			desc.italic = italic;
		}
		if ( match )
			fc.PatternDestroy( match );
	}

	if ( charset )
		fc.CharSetDestroy( charset );
	if ( pattern )
		fc.PatternDestroy( pattern );
	return desc;
#else
	(void)codepoint;
	(void)weight;
	(void)italic;
	return {};
#endif
}

static void destroyNativeFontResolverState() {
#if defined( EE_SYSTEM_FONT_RESOLVER_FORCE_FONTCONFIG ) || EE_PLATFORM == EE_PLATFORM_LINUX || \
	EE_PLATFORM == EE_PLATFORM_BSD || EE_PLATFORM == EE_PLATFORM_HAIKU
	std::shared_ptr<FontconfigState> state;
	{
		Lock lock( sFontconfigStateMutex );
		state = std::move( sFontconfigState );
	}
	state.reset();
#endif
}

void SystemFontResolver::populateFontListFallback() const {
	// Added Haiku font paths so testing this fallback on Haiku actually finds files
	static const char* fontDirs[] = {
		"/usr/share/fonts",
		"/usr/share/fonts/truetype",
		"/usr/local/share/fonts",
#if EE_PLATFORM == EE_PLATFORM_HAIKU
		"/system/data/fonts/ttfonts",
		"/system/data/fonts/otfonts",
		"/system/non-packaged/data/fonts",
#endif
		nullptr
	};

	FT_Library ftLibrary;
	if ( FT_Init_FreeType( &ftLibrary ) != 0 )
		return;

	for ( int d = 0; fontDirs[d]; ++d ) {
		std::string dir( fontDirs[d] );

		if ( !FileSystem::isDirectory( dir ) )
			continue;

		auto files = FileSystem::filesGetInPath( dir, false, true );
		for ( const auto& file : files ) {
			std::string ext = FileSystem::fileExtension( file );
			if ( ext != "ttf" && ext != "otf" && ext != "ttc" && ext != "otc" && ext != "woff" &&
				 ext != "woff2" && ext != "bdf" && ext != "otb" )
				continue;

			FileSystem::dirAddSlashAtEnd( dir );
			std::string path = dir + file;

			// Temporarily load the face to get the total number of sub-faces
			FT_Face tempFace;
			if ( FT_New_Face( ftLibrary, path.c_str(), 0, &tempFace ) == 0 ) {
				long numFaces = tempFace->num_faces;
				FT_Done_Face( tempFace );

				// Loop through all faces in the file (Crucial for .ttc/.otc files)
				for ( long i = 0; i < numFaces; ++i ) {
					FT_Face face;
					if ( FT_New_Face( ftLibrary, path.c_str(), i, &face ) == 0 ) {
						FontDesc desc;
						desc.family = face->family_name ? face->family_name : "Unknown";
						desc.path = path;
						desc.faceIndex = static_cast<Uint32>( i );

						desc.weight = ( face->style_flags & FT_STYLE_FLAG_BOLD )
										  ? FontWeight::Bold
										  : FontWeight::Normal;
						desc.italic = ( face->style_flags & FT_STYLE_FLAG_ITALIC ) != 0;
						desc.monospace = FT_IS_FIXED_WIDTH( face ) != 0;

						mFontList.push_back( desc );
						FT_Done_Face( face );
					}
				}
			}
		}
	}

	FT_Done_FreeType( ftLibrary );
}

}} // namespace EE::Graphics
