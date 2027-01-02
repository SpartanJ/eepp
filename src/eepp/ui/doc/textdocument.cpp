#include <eepp/core/small_vector.hpp>
#include <eepp/core/utf.hpp>
#include <eepp/network/uri.hpp>
#include <eepp/system/base64.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/iostreamfile.hpp>
#include <eepp/system/iostreammemory.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/luapattern.hpp>
#include <eepp/system/md5.hpp>
#include <eepp/system/packregistry.hpp>
#include <eepp/system/regex.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/doc/syntaxhighlighter.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <eepp/window/engine.hpp>

#include <algorithm>
#include <iterator>
#include <set>

using namespace std::literals;

using namespace EE::Network;

namespace EE { namespace UI { namespace Doc {

// Text document is loosely based on the SerenityOS (https://github.com/SerenityOS/serenity)
// TextDocument and the lite editor (https://github.com/rxi/lite) implementations.

static constexpr char DEFAULT_NON_WORD_CHARS[] = " \t\n/\\()\"':,.;<>~!@#$%^&*|+=[]{}`?-";

static UnorderedSet<String::HashType> TEXT_DOCUMENT_COMMANDS = {};

TextDocument::ScopedReadLock::ScopedReadLock( const TextDocument& document ) :
	mLinesLock( document.mLinesMutex ), mDocumentLock( *document.mDocumentMutex ) {}

bool TextDocument::fileMightBeBinary( const std::string& file ) {
	IOStreamFile stream( file );
	return fileMightBeBinary( stream, file );
}

bool TextDocument::fileMightBeBinary( IOStream& f, const std::string& file ) {
	static constexpr size_t MAX_READ = 4096;
	static constexpr std::array<char, 4> NULL_SEQUENCE = { 0, 0, 0, 0 };

	// Common binary file magic numbers
	static constexpr std::array<char, 4> ELF_MAGIC = { 0x7F, 'E', 'L', 'F' };
	static constexpr std::array<char, 4> PNG_MAGIC = { (char)0x89, 'P', 'N', 'G' };
	static constexpr std::array<char, 5> PDF_MAGIC = { '%', 'P', 'D', 'F', '-' };
	static constexpr std::array<char, 4> ZIP_MAGIC = { 'P', 'K', (char)0x03,
													   (char)0x04 }; // Standard ZIP
	static constexpr std::array<char, 4> ZIP_EMPTY = { 'P', 'K', (char)0x05,
													   (char)0x06 }; // Empty ZIP
	static constexpr std::array<char, 4> ZIP_SPANNED = { 'P', 'K', (char)0x07,
														 (char)0x08 }; // Spanned ZIP
	static constexpr std::array<char, 4> ASTC_MAGIC = { (char)0x13, (char)0xAB, (char)0xA1,
														(char)0x5C };
	static constexpr std::array<char, 4> PKM_MAGIC = { 'P', 'K', 'M', ' ' };
	// UTF-8/UTF-16/UTF-32 BOMs (to avoid misclassifying as binary)
	static constexpr std::array<char, 3> UTF8_BOM = { (char)0xEF, (char)0xBB, (char)0xBF };
	static constexpr std::array<char, 2> UTF16BE_BOM = { (char)0xFE, (char)0xFF };
	static constexpr std::array<char, 2> UTF16LE_BOM = { (char)0xFF, (char)0xFE };
	static constexpr std::array<char, 4> UTF32BE_BOM = { (char)0x00, (char)0x00, (char)0xFE,
														 (char)0xFF };
	static constexpr std::array<char, 4> UTF32LE_BOM = { (char)0xFF, (char)0xFE, (char)0x00,
														 (char)0x00 };

	if ( !f.isOpen() ) {
		return false; // File cannot be opened, treat as non-binary or handle differently
	}

	const ios_size position = f.tell();
	if ( position < 0 || f.seek( 0 ) != 0 || f.getSize() < 0 )
		return false;
	ScopedOp restore( nullptr, [&f, position] { f.seek( position ); } );
	std::array<char, MAX_READ> buffer;
	size_t bytesToRead = std::min<size_t>( MAX_READ, f.getSize() );
	const ios_size received = f.read( buffer.data(), bytesToRead );
	if ( received <= 0 || static_cast<Uint64>( received ) > bytesToRead ) {
		return false; // Empty file or read failure
	}
	const size_t bytesRead = static_cast<size_t>( received );

	// Check for text encoding BOMs (indicates text file)
	if ( bytesRead >= 3 && std::equal( UTF8_BOM.begin(), UTF8_BOM.end(), buffer.begin() ) ) {
		return false; // UTF-8 text file
	}
	if ( bytesRead >= 2 ) {
		if ( std::equal( UTF16BE_BOM.begin(), UTF16BE_BOM.end(), buffer.begin() ) ||
			 std::equal( UTF16LE_BOM.begin(), UTF16LE_BOM.end(), buffer.begin() ) ) {
			return false; // UTF-16 text file
		}
	}
	if ( bytesRead >= 4 ) {
		if ( std::equal( UTF32BE_BOM.begin(), UTF32BE_BOM.end(), buffer.begin() ) ||
			 std::equal( UTF32LE_BOM.begin(), UTF32LE_BOM.end(), buffer.begin() ) ) {
			return false; // UTF-32 text file
		}
	}

	// Check for known binary magic numbers (ELF, PNG, PDF, ZIP)
	if ( bytesRead >= 4 ) {
		if ( std::equal( ELF_MAGIC.begin(), ELF_MAGIC.end(), buffer.begin() ) ||
			 std::equal( PNG_MAGIC.begin(), PNG_MAGIC.end(), buffer.begin() ) ||
			 std::equal( ZIP_MAGIC.begin(), ZIP_MAGIC.end(), buffer.begin() ) ||
			 std::equal( ZIP_EMPTY.begin(), ZIP_EMPTY.end(), buffer.begin() ) ||
			 std::equal( ZIP_SPANNED.begin(), ZIP_SPANNED.end(), buffer.begin() ) ||
			 std::equal( ASTC_MAGIC.begin(), ASTC_MAGIC.end(), buffer.begin() ) ||
			 std::equal( PKM_MAGIC.begin(), PKM_MAGIC.end(), buffer.begin() ) ||
			 ( bytesRead >= 5 &&
			   std::equal( PDF_MAGIC.begin(), PDF_MAGIC.end(), buffer.begin() ) ) ) {
			return true; // Known binary file type
		}
	}

	// Check for consecutive null bytes
	if ( bytesRead >= NULL_SEQUENCE.size() ) {
		auto res = std::search( buffer.begin(), buffer.begin() + bytesRead, NULL_SEQUENCE.begin(),
								NULL_SEQUENCE.end() );
		if ( res != buffer.begin() + bytesRead ) {
			return true; // Found null sequence, likely binary
		}
	}

	// Check if the buffer is valid in common text encodings (without BOM)
	auto isValidUtf8 = []( const char* data, size_t len ) -> bool {
		const unsigned char* udata = reinterpret_cast<const unsigned char*>( data );
		size_t i = 0;
		while ( i < len ) {
			if ( udata[i] <= 0x7F ) {
				++i;
				continue;
			}
			if ( udata[i] >= 0xC2 && udata[i] <= 0xDF ) { // 2-byte sequence
				if ( i + 1 >= len || udata[i + 1] < 0x80 || udata[i + 1] > 0xBF ) {
					return false;
				}
				i += 2;
				continue;
			}
			if ( udata[i] >= 0xE0 && udata[i] <= 0xEF ) { // 3-byte sequence
				if ( i + 2 >= len ) {
					return false;
				}
				if ( ( udata[i] == 0xE0 && udata[i + 1] < 0xA0 ) || udata[i + 1] > 0xBF ||
					 ( udata[i] == 0xED && udata[i + 1] > 0x9F ) || udata[i + 2] < 0x80 ||
					 udata[i + 2] > 0xBF ) {
					return false;
				}
				i += 3;
				continue;
			}
			if ( udata[i] >= 0xF0 && udata[i] <= 0xF4 ) { // 4-byte sequence
				if ( i + 3 >= len ) {
					return false;
				}
				if ( ( udata[i] == 0xF0 && udata[i + 1] < 0x90 ) || udata[i + 1] > 0xBF ||
					 ( udata[i] == 0xF4 && udata[i + 1] > 0x8F ) || udata[i + 2] < 0x80 ||
					 udata[i + 2] > 0xBF || udata[i + 3] < 0x80 || udata[i + 3] > 0xBF ) {
					return false;
				}
				i += 4;
				continue;
			}
			return false;
		}
		return true;
	};

	auto isValidUtf16LE = []( const char* data, size_t len ) -> bool {
		const unsigned char* udata = reinterpret_cast<const unsigned char*>( data );
		if ( len < 2 )
			return true;
		len -= len % 2;
		size_t i = 0;
		while ( i < len ) {
			Uint16 word =
				static_cast<Uint16>( udata[i] ) | ( static_cast<Uint16>( udata[i + 1] ) << 8 );
			i += 2;
			if ( word >= 0xD800 && word <= 0xDBFF ) { // High surrogate
				if ( i >= len )
					return false;
				Uint16 next =
					static_cast<Uint16>( udata[i] ) | ( static_cast<Uint16>( udata[i + 1] ) << 8 );
				if ( next < 0xDC00 || next > 0xDFFF )
					return false;
				i += 2;
			} else if ( word >= 0xDC00 && word <= 0xDFFF ) { // Low surrogate without high
				return false;
			}
		}
		return true;
	};

	auto isValidUtf16BE = []( const char* data, size_t len ) -> bool {
		const unsigned char* udata = reinterpret_cast<const unsigned char*>( data );
		if ( len < 2 )
			return true;
		len -= len % 2;
		size_t i = 0;
		while ( i < len ) {
			Uint16 word =
				( static_cast<Uint16>( udata[i] ) << 8 ) | static_cast<Uint16>( udata[i + 1] );
			i += 2;
			if ( word >= 0xD800 && word <= 0xDBFF ) { // High surrogate
				if ( i >= len )
					return false;
				Uint16 next =
					( static_cast<Uint16>( udata[i] ) << 8 ) | static_cast<Uint16>( udata[i + 1] );
				if ( next < 0xDC00 || next > 0xDFFF )
					return false;
				i += 2;
			} else if ( word >= 0xDC00 && word <= 0xDFFF ) { // Low surrogate without high
				return false;
			}
		}
		return true;
	};

	auto isValidUtf32LE = []( const char* data, size_t len ) -> bool {
		const unsigned char* udata = reinterpret_cast<const unsigned char*>( data );
		if ( len < 4 )
			return true;
		len -= len % 4;
		for ( size_t i = 0; i < len; i += 4 ) {
			Uint32 code = static_cast<Uint32>( udata[i] ) |
						  ( static_cast<Uint32>( udata[i + 1] ) << 8 ) |
						  ( static_cast<Uint32>( udata[i + 2] ) << 16 ) |
						  ( static_cast<Uint32>( udata[i + 3] ) << 24 );
			if ( code > 0x10FFFF || ( code >= 0xD800 && code <= 0xDFFF ) ) {
				return false;
			}
		}
		return true;
	};

	auto isValidUtf32BE = []( const char* data, size_t len ) -> bool {
		const unsigned char* udata = reinterpret_cast<const unsigned char*>( data );
		if ( len < 4 )
			return true;
		len -= len % 4;
		for ( size_t i = 0; i < len; i += 4 ) {
			Uint32 code = static_cast<Uint32>( udata[i + 3] ) |
						  ( static_cast<Uint32>( udata[i + 2] ) << 8 ) |
						  ( static_cast<Uint32>( udata[i + 1] ) << 16 ) |
						  ( static_cast<Uint32>( udata[i] ) << 24 );
			if ( code > 0x10FFFF || ( code >= 0xD800 && code <= 0xDFFF ) ) {
				return false;
			}
		}
		return true;
	};

	// Calculate byte entropy to detect binary files
	auto calculateEntropy = []( const char* data, size_t len ) -> double {
		std::array<size_t, 256> freq = { 0 };
		for ( size_t i = 0; i < len; ++i ) {
			freq[static_cast<unsigned char>( data[i] )]++;
		}
		double entropy = 0.0;
		for ( size_t i = 0; i < 256; ++i ) {
			if ( freq[i] > 0 ) {
				double p = static_cast<double>( freq[i] ) / len;
				entropy -= p * std::log2( p );
			}
		}
		return entropy;
	};

	bool isFileFormatSupported = SyntaxDefinitionManager::instance()->isFileFormatSupported(
		file, std::string_view{ buffer.data(), bytesRead } );

	// Check proportion of non-printable characters
	size_t nonPrintableCount = 0;
	for ( size_t i = 0; i < bytesRead; ++i ) {
		unsigned char uch = static_cast<unsigned char>( buffer[i] );
		if ( uch < 32 && uch != '\n' && uch != '\r' && uch != '\t' )
			++nonPrintableCount;
	}

	// Check if the buffer is valid in common text encodings
	bool validUtf8 = isValidUtf8( buffer.data(), bytesRead );
	if ( validUtf8 || isValidUtf16LE( buffer.data(), bytesRead ) ||
		 isValidUtf16BE( buffer.data(), bytesRead ) || isValidUtf32LE( buffer.data(), bytesRead ) ||
		 isValidUtf32BE( buffer.data(), bytesRead ) ) {
		// Even if valid text encoding, check non-printable characters
		if ( nonPrintableCount > bytesRead * 0.2 &&
			 !isFileFormatSupported ) { // 20% threshold for text encodings
			return true;				// Likely binary due to non-printable chars
		}
		// For valid UTF-8, check entropy to catch binary files with valid UTF-8 sequences
		if ( validUtf8 ) {
			double entropy = calculateEntropy( buffer.data(), bytesRead );
			// Binary files typically have higher entropy (>6.5 bits) than text
			if ( entropy > 6.5 && !isFileFormatSupported ) {
				return true; // Likely binary due to high entropy
			}
		}
		return false; // Valid text encoding, treat as text
	}

	// For non-text encodings, check non-printable characters
	if ( nonPrintableCount > bytesRead * 0.1 &&
		 !isFileFormatSupported ) { // 10% threshold for non-text encodings
		return true;				// Likely binary due to extension and non-printable chars
	}

	return false; // Likely a text file
}

bool TextDocument::isTextDocumentCommand( std::string_view cmd ) {
	(void)getBuiltinCommands();
	return TEXT_DOCUMENT_COMMANDS.contains( String::hash( cmd ) );
}

bool TextDocument::isTextDocumentCommand( String::HashType cmdHash ) {
	(void)getBuiltinCommands();
	return TEXT_DOCUMENT_COMMANDS.contains( cmdHash );
}

bool TextDocument::isNonWord( String::StringBaseType ch ) const {
	return mNonWordChars.find_first_of( ch ) != String::InvalidPos;
}

TextDocument::TextDocument( bool verbose ) :
	mUUID( true ),
	mUndoStack( this ),
	mDocumentMutex( std::make_shared<Mutex>() ),
	mVerbose( verbose ),
	mAutoCloseBracketsPairs(
		{ { '(', ')' }, { '[', ']' }, { '{', '}' }, { '\'', '\'' }, { '"', '"' }, { '`', '`' } } ),
	mDefaultFileName( "untitled" ),
	mCleanChangeId( 0 ),
	mNonWordChars( DEFAULT_NON_WORD_CHARS ),
	mHighlighter( std::make_unique<SyntaxHighlighter>( this ) ),
	mFoldRangeService( this ) {
	reset();
	initializeCommands();
}

TextDocument::~TextDocument() {
	stopActiveFindAll();

	if ( mHighlighter->isTokenizingAsync() )
		mHighlighter->setStopTokenizingAsync();

	// TODO: Use a condition variable to wait the thread pool to finish
	while ( true ) {
		{
			Lock l( mStopFlagsMutex );
			if ( mStopFlags.empty() )
				break;
		}
		Sys::sleep( Milliseconds( 0.1 ) );
	}

	if ( mLoading ) {
		mLoading = false;
		Lock l( mLoadingMutex );
	}

	{ Lock l( mClientsMutex ); }

	// Loading has been stopped
	while ( mLoadingAsync ) {
		mLoading = false;
		Sys::sleep( Milliseconds( 0.1 ) );
	}

	notifyDocumentClosed();
	if ( mDeleteOnClose )
		FileSystem::fileRemove( mFilePath );
}

bool TextDocument::hasFilepath() const {
	return mDefaultFileName != mFilePath;
}

bool TextDocument::isEmpty() const {
	return linesCount() == 1 && line( 0 ).size() == 1;
}

bool TextDocument::isUntitledEmpty() const {
	return isEmpty() && !hasFilepath();
}

void TextDocument::reset() {
	mHash = {};
	mMightBeBinary = false;
	mIsBOM = false;
	mDirtyOnFileSystem = false;
	mSaving = false;
	mFilePath = mDefaultFileName;
	mFileURI = URI( "file://" + mFilePath );
	mFileRealPath = FileInfo();
	mSelection.clear();
	mSelection.push_back( { { 0, 0 }, { 0, 0 } } );
	mLastSelection = 0;
	{
		Lock l( mLinesMutex );
		mLines.clear();
		mLines.emplace_back( String( "\n" ), mDocumentMutex );
	}
	// Every content change bumps the modification id, wholesale replacements included, so it can
	// identify a version of the text (LSP responses, accessibility text caches).
	mModificationId++;

	{
		Lock l( mSyntaxDefinitionMutex );
		mSyntaxDefinition = SyntaxDefinitionManager::instance()->getPlainDefinitionPtr();
	}
	mUndoStack.clear();
	cleanChangeId();
	notifySyntaxDefinitionChange();
	notifyCursorChanged();
	notifySelectionChanged();
	notifyDocumentReset();
}

void TextDocument::resetSelection() {
	auto cursor = sanitizeRange( getSelection() );
	mSelection.clear();
	mSelection.push_back( cursor );
	mLastSelection = 0;
	notifyCursorChanged();
	notifySelectionChanged();
}

String shiftJISToUTF32( const std::string_view& shiftJISString ) {
	String string;
	auto* ret = EE::Window::Engine::instance()->getPlatformHelper()->iconv(
		"UTF-32LE", "SHIFT-JIS", shiftJISString.data(), shiftJISString.size() );
	if ( ret ) {
		string = String( reinterpret_cast<String::StringBaseType*>( ret ) );
		EE::Window::Engine::instance()->getPlatformHelper()->iconvFree( ret );
	}
	return string;
}

static constexpr int codepointSize( TextFormat::Encoding enc ) {
	switch ( enc ) {
		case TextFormat::Encoding::UTF16LE:
		case TextFormat::Encoding::UTF16BE:
			return 2;
		case TextFormat::Encoding::UTF8:
		default:
			break;
	}
	return 1;
}

static inline void searchSubstr( char* data, const size_t& size, size_t& position,
								 const std::string_view& substr, const std::string_view& substrfb,
								 int codepointSize ) {
	position = 0;
	const char* found =
		std::search( data, data + size, substr.data(), substr.data() + substr.size() );
	if ( found != data + size ) {
		position = ( found - data );
		position += codepointSize;
	} else {
		found =
			std::search( data, data + size, substrfb.data(), substrfb.data() + substrfb.size() );
		if ( found != data + size ) {
			position = ( found - data );
			position += codepointSize;
		} else {
			position = size;
		}
	}
}

static String ptrGetLine( char* data, const size_t& size, size_t& position,
						  TextFormat::Encoding enc ) {
	static constexpr auto LE_END_LF = "\n\0"sv;
	static constexpr auto LE_END_CR = "\r\0"sv;
	static constexpr auto BE_END_LF = "\0\n"sv;
	static constexpr auto BE_END_CR = "\0\r"sv;
	position = 0;
	switch ( enc ) {
		case TextFormat::Encoding::UTF16LE: {
			searchSubstr( data, size, position, LE_END_LF, LE_END_CR, codepointSize( enc ) );
			if ( position == size )
				return "";
			return String::fromUtf16( data, position, false );
		}
		case TextFormat::Encoding::UTF16BE: {
			searchSubstr( data, size, position, BE_END_LF, BE_END_CR, codepointSize( enc ) );
			if ( position == size )
				return "";
			return String::fromUtf16( data, position, true );
		}
		case TextFormat::Encoding::UTF8:
		case TextFormat::Encoding::Latin1:
		default:
			break;
	}

	while ( position < size && data[position] != '\n' && data[position] != '\r' )
		position++;
	if ( position < size ) {
		if ( position + 1 < size && data[position] == '\r' && data[position + 1] == '\n' )
			position++;
		position++;
	}

	if ( enc == TextFormat::Encoding::Shift_JIS )
		return shiftJISToUTF32( std::string_view{ data, position } );
	else if ( enc == TextFormat::Encoding::Latin1 )
		return String::fromLatin1( data, position );

	return String( data, position );
}

TextDocument::LoadStatus TextDocument::loadFromStream( IOStream& file ) {
	return loadFromStream( file, "untitled", true );
}

TextDocument::LoadStatus TextDocument::loadFromStream( IOStream& file, std::string path,
													   bool callReset ) {
	mLoading = true;
	Lock l( mLoadingMutex );
	Clock clock;
	if ( callReset )
		reset();

	{
		Lock l( mLinesMutex );
		mLines.clear();
		mModificationId++;
	}

	bool readFailed = false;
	MD5::Context md5Ctx;
	if ( file.isOpen() ) {
		const size_t BLOCK_SIZE = EE_1MB;
		size_t total = file.getSize();
		size_t pending = total;
		size_t blockSize = eemin( total, BLOCK_SIZE );
		size_t read = 0;
		String lineBuffer;
		size_t position;
		int consume;
		char* bufferPtr;
		TScopedBuffer<char> data( blockSize );
		MD5::init( md5Ctx );

		while ( pending && mLoading ) {
			const ios_size received = file.read( data.get(), blockSize );
			if ( received <= 0 || static_cast<Uint64>( received ) > blockSize ) {
				readFailed = true;
				break;
			}
			read = static_cast<size_t>( received );
			bufferPtr = data.get();
			consume = read;

			MD5::update( md5Ctx, data.get(), read );

			if ( pending == total ) {
				// Check UTF-8 BOM header
				if ( read >= 3 && (char)0xef == data.get()[0] && (char)0xbb == data.get()[1] &&
					 (char)0xbf == data.get()[2] ) {
					bufferPtr += 3;
					consume -= 3;
					mIsBOM = true;
					mEncoding = TextFormat::Encoding::UTF8;
				}
				// Check UTF-16 LE BOM header
				else if ( read >= 2 && (char)0xFF == data.get()[0] &&
						  (char)0xFE == data.get()[1] ) {
					bufferPtr += 2;
					consume -= 2;
					mIsBOM = true;
					mEncoding = TextFormat::Encoding::UTF16LE;
				}
				// Check UTF-16 BE BOM header
				else if ( read >= 2 && (char)0xFE == data.get()[0] &&
						  (char)0xFF == data.get()[1] ) {
					bufferPtr += 2;
					consume -= 2;
					mIsBOM = true;
					mEncoding = TextFormat::Encoding::UTF16BE;
				}
				// Try to guess
				else {
					mIsBOM = false;
					IOStreamMemory iomem( bufferPtr, read );
					mEncoding = TextFormat::autodetect( iomem ).encoding;
				}
			}

			while ( consume && mLoading ) {
				lineBuffer += ptrGetLine( bufferPtr, consume, position, mEncoding );
				bufferPtr += position;
				consume -= position;
				size_t lineBufferSize = lineBuffer.size();
				if ( lineBufferSize == 0 )
					break;
				char lastChar = lineBuffer[lineBufferSize - 1];

				if ( lastChar == '\n' || lastChar == '\r' ) {
					if ( linesCount() == 0 ) {
						if ( lineBufferSize > 1 && lineBuffer[lineBufferSize - 2] == '\r' &&
							 lastChar == '\n' ) {
							mLineEnding = TextFormat::LineEnding::CRLF;
						} else if ( lastChar == '\r' ) {
							mLineEnding = TextFormat::LineEnding::CR;
						} else {
							mLineEnding = TextFormat::LineEnding::LF;
						}

						static constexpr auto BINARY_STR = "\0\0\0\0"sv;
						mMightBeBinary =
							std::search( lineBuffer.begin(), lineBuffer.end(), BINARY_STR.data(),
										 BINARY_STR.data() + BINARY_STR.size() ) !=
							lineBuffer.end();

						if ( mMightBeBinary && mEncoding == TextFormat::Encoding::UTF16BE ) {
							mEncoding = TextFormat::Encoding::UTF8;
						}
					}

					if ( mLineEnding == TextFormat::LineEnding::CRLF && lineBufferSize > 1 &&
						 lastChar == '\n' && lineBuffer[lineBuffer.size() - 2] == '\r' ) {
						lineBuffer[lineBuffer.size() - 2] = '\n';
						lineBuffer.resize( lineBufferSize - 1 );
					} else if ( mLineEnding == TextFormat::LineEnding::CR && lineBufferSize > 0 ) {
						lineBuffer[lineBuffer.size() - 1] = '\n';
					} else if ( mLineEnding == TextFormat::LineEnding::LF ) {
						if ( lineBufferSize > 1 && lineBuffer[lineBufferSize - 2] == '\r' &&
							 lastChar == '\n' ) {
							lineBuffer.pop_back();
							lineBuffer[lineBuffer.size() - 1] = '\n';
						}
					}

					{
						Lock l( mLinesMutex );
						mLines.emplace_back( lineBuffer, mDocumentMutex );
					}
					lineBuffer.resize( 0 );
				} else if ( consume <= 0 && pending - read == 0 ) {
					Lock l( mLinesMutex );
					mLines.emplace_back( lineBuffer, mDocumentMutex );
				}

				if ( consume < 0 ) {
					eeASSERT( !consume );
					break;
				}
			}

			if ( !read )
				break;
			pending -= read;
			blockSize = eemin( pending, BLOCK_SIZE );
		};
	}

	auto lineCount = linesCount();
	if ( lineCount != 0 ) {
		Lock l( mLinesMutex );
		const String& lastLine = mLines[lineCount - 1].getText();
		if ( lastLine[lastLine.size() - 1] == '\n' ) {
			mLines.emplace_back( String( "\n" ), mDocumentMutex );
		} else {
			mLines[lineCount - 1].append( "\n" );
		}
	} else {
		Lock l( mLinesMutex );
		mLines.emplace_back( String( "\n" ), mDocumentMutex );
	}

	if ( mAutoDetectIndentType )
		guessIndentType();

	if ( mVerbose )
		Log::info( "Document \"%s\" loaded in %.2fms.", path.c_str(),
				   clock.getElapsedTime().asMilliseconds() );

	bool wasInterrupted = !mLoading;
	if ( wasInterrupted )
		reset();

	mHash = MD5::result( md5Ctx ).digest;
	mLoading = false;

	return wasInterrupted
			   ? LoadStatus::Interrupted
			   : ( !readFailed && file.isOpen() ? LoadStatus::Loaded : LoadStatus::Failed );
}

void TextDocument::guessIndentType() {
	int guessSpaces = 0;
	int guessTabs = 0;
	std::map<int, int> guessWidth;

	const auto guessTabsFn = [&]( size_t start, size_t end ) {
		int guessCountdown = 10;
		for ( size_t i = start; i < end; i++ ) {
			const String& text = mLines[i].getText();
			std::string match = LuaPattern::match(
				text.size() > 128 ? text.substr( 0, 128 ).toUtf8() : text.toUtf8(), "^  +" );
			if ( !match.empty() ) {
				guessSpaces++;
				guessWidth[match.size()]++;
				guessCountdown--;
			} else {
				match = LuaPattern::match( mLines[i].getText().toUtf8(), "^\t+" );
				if ( !match.empty() ) {
					guessTabs++;
					guessCountdown--;
					break; // if tab found assume tabs
				}
			}
			if ( guessCountdown == 0 )
				break;
		}
	};

	size_t start = eemin<size_t>( 100, linesCount() );

	{
		Lock l( mLinesMutex );
		guessTabsFn( 0, start );

		if ( !guessTabs && !guessSpaces ) {
			if ( start == 100 )
				guessTabsFn( start, eemin<size_t>( start + 100, linesCount() ) );
			if ( !guessTabs && !guessSpaces )
				return;
		}
	}

	if ( guessTabs >= guessSpaces ) {
		mIndentType = IndentType::IndentTabs;
	} else {
		mIndentType = IndentType::IndentSpaces;
		mIndentWidth = guessWidth.begin()->first;
	}

	if ( mIndentWidth == 0 )
		mIndentWidth = 4;
}

void TextDocument::mergeSelection() {
	mSelection.merge();
	if ( mLastSelection >= mSelection.size() )
		mLastSelection = mSelection.size() - 1;
}

bool TextDocument::hasSyntaxDefinition() const {
	Lock l( mSyntaxDefinitionMutex );
	return mSyntaxDefinition && !mSyntaxDefinition->getPatterns().empty();
}

const SyntaxDefinition& TextDocument::guessSyntax() const {
	String header( getText(
		{ { 0, 0 },
		  positionOffset( { 0, 0 },
						  FileSystem::fileExtension( mFilePath ) == "h" ? 5 * 1024 : 128 ) } ) );
	return SyntaxDefinitionManager::instance()->find( mFilePath, header.toUtf8(),
													  mHExtLanguageType );
}

void TextDocument::resetSyntax() {
	String header( getText(
		{ { 0, 0 },
		  positionOffset( { 0, 0 },
						  FileSystem::fileExtension( mFilePath ) == "h" ? 5 * 1024 : 128 ) } ) );
	auto oldDef = mSyntaxDefinition ? mSyntaxDefinition->getLanguageIndex() : 0;
	{
		Lock l( mSyntaxDefinitionMutex );
		mSyntaxDefinition = SyntaxDefinitionManager::instance()->findPtr(
			mFilePath, header.toUtf8(), mHExtLanguageType );
	}
	if ( mSyntaxDefinition->getLanguageIndex() != oldDef )
		notifySyntaxDefinitionChange();
}

bool TextDocument::getAutoDetectIndentType() const {
	return mAutoDetectIndentType;
}

void TextDocument::setAutoDetectIndentType( bool autodetect ) {
	if ( !mAutoDetectIndentType && autodetect )
		guessIndentType();
	mAutoDetectIndentType = autodetect;
}

const TextFormat::LineEnding& TextDocument::getLineEnding() const {
	return mLineEnding;
}

void TextDocument::setLineEnding( const TextFormat::LineEnding& lineEnding ) {
	mLineEnding = lineEnding;
}

bool TextDocument::getForceNewLineAtEndOfFile() const {
	return mForceNewLineAtEndOfFile;
}

void TextDocument::setForceNewLineAtEndOfFile( bool forceNewLineAtEndOfFile ) {
	mForceNewLineAtEndOfFile = forceNewLineAtEndOfFile;
}

bool TextDocument::getTrimTrailingWhitespaces() const {
	return mTrimTrailingWhitespaces;
}

void TextDocument::setTrimTrailingWhitespaces( bool trimTrailingWhitespaces ) {
	mTrimTrailingWhitespaces = trimTrailingWhitespaces;
}

TextDocument::Client* TextDocument::getActiveClient() const {
	return mActiveClient;
}

void TextDocument::setActiveClient( Client* activeClient ) {
	mActiveClient = activeClient;
}

void TextDocument::setBOM( bool active ) {
	mIsBOM = active;
}

bool TextDocument::isBOM() const {
	return mIsBOM;
}

void TextDocument::notifyDocumentMoved( const std::string& path ) {
	changeFilePath( path, false );
	notifyDocumentMoved();
}

void TextDocument::toUpperSelection() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextRange selection( getSelectionIndex( i ) );
		String selectedText( getSelectedText( i ) );
		selectedText.toUpper();
		deleteSelection( i );
		insert( i, getSelectionIndex( i ).start(), selectedText );
		setSelection( i, selection );
	}
}

void TextDocument::toLowerSelection() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextRange selection( getSelectionIndex( i ) );
		String selectedText( getSelectedText( i ) );
		selectedText.toLower();
		deleteSelection( i );
		insert( i, getSelectionIndex( i ).start(), selectedText );
		setSelection( i, selection );
	}
}

std::string TextDocument::getLoadingFilePath() const {
	Lock l( mLoadingFilePathMutex );
	return mLoadingFilePath;
}

URI TextDocument::getLoadingFileURI() const {
	Lock l( mLoadingFilePathMutex );
	return mLoadingFileURI;
}

TextDocument::LoadStatus TextDocument::loadFromFile( const std::string& path ) {
	mLoading = true;
	bool fileExists = FileSystem::fileExists( path );

	if ( !fileExists && PackRegistry::instance()->isFallbackToPacksActive() ) {
		std::string pathFix( path );
		Pack* pack = PackRegistry::instance()->exists( pathFix );
		if ( NULL != pack ) {
			changeFilePath( pathFix, false );
			return loadFromPack( pack, pathFix );
		}
	}

	LoadStatus ret = LoadStatus::Failed;
	if ( fileExists ) {
		IOStreamFile file( path, "rb" );
		ret = loadFromStream( file, path, true );
	} else {
		setDirtyUntilSave();
	}

	changeFilePath( path, false );
	resetSyntax();
	mLoading = false;
	if ( !mLoadingAsync )
		notifyDocumentLoaded();
	return ret;
}

bool TextDocument::loadAsyncFromFile( const std::string& path, std::shared_ptr<ThreadPool> pool,
									  std::function<void( TextDocument*, bool )> onLoaded ) {
	mLoading = true;
	mLoadingAsync = true;
	{
		Lock l( mLoadingFilePathMutex );
		mLoadingFilePath = path;
		mLoadingFileURI = URI( "file://" + mLoadingFilePath );
	}
	pool->run( [this, path, onLoaded] {
		auto loaded = loadFromFile( path );
		if ( loaded != LoadStatus::Interrupted && onLoaded ) {
			onLoaded( this, loaded == LoadStatus::Loaded );
		}
		{
			Lock l( mLoadingFilePathMutex );
			mLoadingFilePath.clear();
			mLoadingFileURI = URI();
		}
		notifyDocumentLoaded();
		mLoadingAsync = false;
	} );
	return true;
}

TextDocument::LoadStatus TextDocument::loadFromMemory( const Uint8* data, const Uint32& size ) {
	IOStreamMemory stream( (const char*)data, size );
	return loadFromStream( stream, mFilePath, true );
}

TextDocument::LoadStatus TextDocument::loadFromPack( Pack* pack, std::string filePackPath ) {
	if ( NULL == pack )
		return LoadStatus::Failed;
	LoadStatus ret = LoadStatus::Failed;
	ScopedBuffer buffer;
	if ( pack->isOpen() && pack->extractFileToMemory( filePackPath, buffer ) ) {
		ret = loadFromMemory( buffer.get(), buffer.length() );
	}
	return ret;
}

TextDocument::LoadStatus TextDocument::loadFromURL( const std::string& url,
													const Http::Request::FieldTable& headers ) {
	mLoading = true;
	URI uri( url );

	if ( uri.getScheme().empty() ) {
		mLoading = false;
		return LoadStatus::Failed;
	}

	Http::Response response =
		Http::get( uri, Seconds( 10 ), nullptr, headers, "", true, Http::getEnvProxyURI() );

	if ( response.getStatus() <= Http::Response::Ok ) {
		std::string path( URI::getTempPathFromURI( uri ) );
		FileSystem::fileWrite( path, (const Uint8*)response.getBody().c_str(),
							   response.getBody().size() );
		auto ret = loadFromFile( path );
		setDeleteOnClose( true );
		return ret;
	}

	mLoading = false;
	notifyDocumentLoaded();
	return LoadStatus::Failed;
}

bool TextDocument::loadAsyncFromURL( const std::string& url,
									 const Http::Request::FieldTable& headers,
									 std::function<void( TextDocument*, bool success )> onLoaded,
									 const Http::Request::ProgressCallback& progressCallback ) {
	mLoading = true;
	URI uri( url );

	if ( uri.getScheme().empty() || ( uri.getScheme() != "https" && uri.getScheme() != "http" ) ) {
		mLoading = false;
		return false;
	}

	mLoadingAsync = true;

	Http::getAsync(
		[this, onLoaded = std::move( onLoaded ), uri]( const Http&, Http::Request&,
													   Http::Response& response ) {
			if ( response.getStatus() <= Http::Response::Ok ) {
				std::string path( URI::getTempPathFromURI( uri ) );
				FileSystem::fileWrite( path, (const Uint8*)response.getBody().c_str(),
									   response.getBody().size() );
				if ( loadFromFile( path ) == LoadStatus::Loaded ) {
					setDeleteOnClose( true );
					if ( onLoaded )
						onLoaded( this, true );
				}
			} else {
				onLoaded( this, false );
			}
			mLoading = false;
			notifyDocumentLoaded();
			mLoadingAsync = false;
		},
		uri, Seconds( 10 ), progressCallback, headers, "", true, Http::getEnvProxyURI() );
	return true;
}

TextDocument::LoadStatus TextDocument::reload() {
	TextDocument::LoadStatus ret = LoadStatus::Failed;
	std::string path( mFilePath );
	if ( mFileRealPath.exists() ) {
		auto selection = mSelection;
		mUndoStack.clear();
		cleanChangeId();
		IOStreamFile file( path, "rb" );
		ret = loadFromStream( file, path, false );
		mFileRealPath = FileInfo::isLink( mFilePath ) ? FileInfo( FileInfo( mFilePath ).linksTo() )
													  : FileInfo( mFilePath );
		if ( ret == LoadStatus::Loaded )
			mDirtyOnFileSystem = false;
		resetSyntax();
		notifyDocumentReloaded();
		setSelection( sanitizeRange( selection ) );
	}
	return ret;
}

bool TextDocument::save( const std::string& path ) {
	if ( path.empty() || mDefaultFileName == path || mSaving )
		return false;
	mSaving = true;
	if ( FileSystem::fileWrite( path, "" ) ) {
		IOStreamFile file( path, "wb" );
		std::string oldFilePath( mFilePath );
		URI oldFileURI( mFileURI );
		FileInfo oldFileInfo( mFileRealPath );
		mFilePath = path;
		mFileURI = URI( "file://" + mFilePath );
		if ( save( file ) ) {
			file.close();
			mFileRealPath =
				FileInfo::isLink( mFilePath ) ? FileInfo( mFilePath ).linksTo() : mFilePath;
			mSaving = false;
			notifyDocumentSaved();
			return true;
		} else {
			mFilePath = std::move( oldFilePath );
			mFileURI = std::move( oldFileURI );
			mFileRealPath = std::move( oldFileInfo );
			mSaving = false;
		}
	}
	return false;
}

bool TextDocument::save( IOStream& stream, bool keepUndoRedoStatus ) {
	if ( !stream.isOpen() || linesCount() == 0 )
		return false;
	BoolScopedOp op( mDoingTextInput, true );
	const std::string whitespaces( " \t\f\v\n\r" );
	MD5::Context md5Ctx;
	MD5::init( md5Ctx );

	if ( mIsBOM ) {
		switch ( mEncoding ) {
			case TextFormat::Encoding::UTF16LE: {
				unsigned char bom[] = { 0xFF, 0xFE };
				stream.write( (char*)bom, sizeof( bom ) );
				MD5::update( md5Ctx, bom, sizeof( bom ) );
				break;
			}
			case TextFormat::Encoding::UTF16BE: {
				unsigned char bom[] = { 0xFE, 0xFF };
				stream.write( (char*)bom, sizeof( bom ) );
				MD5::update( md5Ctx, bom, sizeof( bom ) );
				break;
			}
			case TextFormat::Encoding::UTF8: {
				unsigned char bom[] = { 0xEF, 0xBB, 0xBF };
				stream.write( (char*)bom, sizeof( bom ) );
				MD5::update( md5Ctx, bom, sizeof( bom ) );
				break;
			}
			case TextFormat::Encoding::Shift_JIS:
			case TextFormat::Encoding::Latin1:
				break;
		}
	}

	size_t lastLine = linesCount() - 1;
	std::string text;
	for ( size_t i = 0; i <= lastLine; i++ ) {
		text = getLineTextUtf8( i );

		if ( !keepUndoRedoStatus && mTrimTrailingWhitespaces && text.size() > 1 &&
			 whitespaces.find( text[text.size() - 2] ) != std::string::npos ) {
			size_t pos = text.find_last_not_of( whitespaces );
			Int64 curLine = i;
			if ( pos != std::string::npos ) {
				remove( 0, { { curLine, static_cast<Int64>( pos + 1 ) },
							 { curLine, static_cast<Int64>( getLineLength( i ) ) } } );
			} else {
				remove( 0, { startOfLine( { curLine, 0 } ), { endOfLine( { curLine, 0 } ) } } );
			}
			text = getLineTextUtf8( i );
		}

		if ( i == lastLine ) {
			if ( !text.empty() && text[text.size() - 1] == '\n' ) {
				// Last \n is added by the document but it's not part of the document.
				text.pop_back();
				if ( text.empty() )
					continue;
			}
			if ( !keepUndoRedoStatus && mForceNewLineAtEndOfFile && !text.empty() &&
				 text[text.size() - 1] != '\n' ) {
				text += "\n";
				insert( 0, endOfDoc(), "\n" );
			}
		}

		switch ( mLineEnding ) {
			case TextFormat::LineEnding::CRLF: {
				if ( text[text.size() - 1] == '\n' ) {
					text[text.size() - 1] = '\r';
					text += "\n";
				}
				break;
			}
			case TextFormat::LineEnding::CR: {
				text[text.size() - 1] = '\r';
				break;
			}
			case TextFormat::LineEnding::LF: {
				break;
			}
		}

		switch ( mEncoding ) {
			case TextFormat::Encoding::UTF16LE:
			case TextFormat::Encoding::UTF16BE: {
				std::u16string utf16String;
				Utf8::toUtf16( text.begin(), text.end(), std::back_inserter( utf16String ) );
				if ( mEncoding == TextFormat::Encoding::UTF16BE ) {
					for ( char16_t& c : utf16String )
						c = ( ( c >> 8 ) & 0xFF ) | ( ( c << 8 ) & 0xFF00 );
				}
				stream.write( (const char*)utf16String.data(), utf16String.size() * 2 );
				MD5::update( md5Ctx, (const char*)utf16String.data(), utf16String.size() * 2 );
				break;
			}
			case TextFormat::Encoding::Latin1: {
				std::string latin1;
				String utf32( text ); // TODO: Do direct conversion
				latin1.reserve( utf32.size() );
				for ( size_t i = 0; i < utf32.size(); i++ )
					if ( utf32[i] < 0xFF )
						latin1.push_back( utf32[i] );
				stream.write( latin1.c_str(), latin1.size() );
				MD5::update( md5Ctx, latin1.data(), latin1.size() );
				break;
			}
			case TextFormat::Encoding::Shift_JIS: {
				auto* ret = EE::Window::Engine::instance()->getPlatformHelper()->iconv(
					"SHIFT-JIS", "UTF-8", text.c_str(), text.size() );
				auto len = strlen( ret );
				stream.write( ret, len );
				MD5::update( md5Ctx, ret, len );
				EE::Window::Engine::instance()->getPlatformHelper()->iconvFree( ret );
				break;
			}
			case TextFormat::Encoding::UTF8: {
				stream.write( text.c_str(), text.size() );
				MD5::update( md5Ctx, text.data(), text.size() );
				break;
			}
		}
	}

	sanitizeCurrentSelection();

	if ( !keepUndoRedoStatus )
		cleanChangeId();

	mHash = MD5::result( md5Ctx ).digest;
	mDirtyOnFileSystem = false;

	return true;
}

bool TextDocument::save() {
	return save( mFilePath );
}

void TextDocument::sanitizeCurrentSelection() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		auto& selection = mSelection[i];
		auto newSelection = sanitizeRange( selection );
		if ( selection != newSelection )
			setSelection( i, newSelection );
	}
}

bool TextDocument::isLoading() const {
	return mLoading;
}

bool TextDocument::isDeleteOnClose() const {
	return mDeleteOnClose;
}

void TextDocument::setDeleteOnClose( bool deleteOnClose ) {
	mDeleteOnClose = deleteOnClose;
}

std::string TextDocument::getFilename() const {
	return FileSystem::fileNameFromPath( mFilePath );
}

void TextDocument::setSelection( const TextRanges& selection ) {
	if ( selection.empty() ) {
		mSelection.clear();
		mSelection.push_back( { { 0, 0 }, { 0, 0 } } );
		mLastSelection = 0;
		return;
	}

	auto prevSelection = mSelection;

	for ( size_t i = 0; i < selection.size(); ++i ) {
		if ( i >= mSelection.size() )
			mSelection.push_back( selection[i] );
		setSelection( i, selection[i] );
	}

	mSelection.sort();
	mLastSelection = selection.size() - 1;
}

void TextDocument::resetSelection( const TextRanges& selection ) {
	if ( mSelection != selection ) {
		mSelection = selection;
		mSelection.sort();
		notifySelectionChanged();
		notifyCursorChanged();
	}
}

void TextDocument::setSelection( const TextPosition& position ) {
	setSelection( position, position );
}

void TextDocument::setSelection( const size_t& cursorIdx, const TextPosition& position ) {
	setSelection( cursorIdx, position, position );
}

void TextDocument::setSelection( const size_t& cursorIdx, TextPosition start, TextPosition end,
								 bool swap ) {
	eeASSERT( cursorIdx < mSelection.size() );
	if ( cursorIdx >= mSelection.size() )
		return;

	if ( ( start == mSelection[cursorIdx].start() && end == mSelection[cursorIdx].end() &&
		   !swap ) ||
		 ( start == mSelection[cursorIdx].end() && end == mSelection[cursorIdx].start() && swap ) )
		return;

	if ( swap ) {
		auto posT = start;
		start = end;
		end = posT;
	}

	if ( start == end ) {
		start = end = sanitizePosition( start );
	} else {
		start = sanitizePosition( start );
		end = sanitizePosition( end );
	}

	if ( mSelection[cursorIdx] != TextRange( start, end ) ) {
		mSelection[cursorIdx].set( start, end );
		notifyCursorChanged( mSelection[cursorIdx].start() );
		notifySelectionChanged( mSelection[cursorIdx] );

		if ( !mDoingTextInput && mLastCursorChangeWasInteresting ) {
			notifyInterestingCursorChange( mSelection[cursorIdx].start() );
			mLastCursorChangeWasInteresting = false;
		}
	}
}

void TextDocument::setSelection( TextPosition start, TextPosition end, bool swap ) {
	setSelection( 0, start, end, swap );
}

void TextDocument::setSelection( const TextRange& range ) {
	setSelection( range.start(), range.end() );
}

void TextDocument::setSelection( const size_t& cursorIdx, const TextRange& range ) {
	setSelection( cursorIdx, range.start(), range.end() );
}

TextRange TextDocument::addSelection( const TextPosition& selection ) {
	return addSelection( { selection, selection } );
}

TextRange TextDocument::addSelections( TextRanges&& selections ) {
	mSelection.reserve( mSelection.size() + selections.size() );
	for ( auto& selection : selections )
		mSelection.push_back( sanitizeRange( selection ) );
	mSelection.sort();
	mergeSelection();
	notifyCursorChanged( selections.back().start() );
	notifySelectionChanged( selections.back() );
	mLastSelection = mSelection.findIndex( selections.back() );
	return selections.back();
}

TextRange TextDocument::addSelection( TextRange selection ) {
	if ( mSelection.exists( selection ) )
		return {};
	selection = sanitizeRange( selection );
	if ( mSelection.exists( selection ) )
		return {};
	mSelection.push_back( selection );
	mSelection.sort();
	mergeSelection();
	notifyCursorChanged( selection.start() );
	notifySelectionChanged( selection );
	mLastSelection = mSelection.findIndex( selection );
	return selection;
}

int TextDocument::selectionIndex( TextRange selection ) const {
	if ( mSelection.exists( selection ) )
		return mSelection.findIndex( selection );
	selection = sanitizeRange( selection );
	if ( mSelection.exists( selection ) )
		return mSelection.findIndex( selection );
	return -1;
}

void TextDocument::popSelection() {
	mSelection.pop_back();
	if ( mLastSelection >= mSelection.size() )
		mLastSelection = mSelection.size() - 1;
	notifyCursorChanged();
	notifySelectionChanged();
}

TextRange TextDocument::getSelection( bool sort ) const {
	if ( mLastSelection >= 0 && mLastSelection < mSelection.size() )
		return sort ? mSelection[mLastSelection].normalized() : mSelection[mLastSelection];
	return sort ? mSelection.front().normalized() : mSelection.front();
}

const TextRanges& TextDocument::getSelections() const {
	return mSelection;
}

TextRanges TextDocument::getSelectionsSorted() const {
	auto selections( mSelection );
	for ( auto& selection : selections )
		selection.normalize();
	return selections;
}

TextRange TextDocument::getSelectionIndex( const size_t& index, bool sort ) const {
	eeASSERT( index < mSelection.size() );
	return sort ? mSelection[index].normalized() : mSelection[index];
}

const TextRange& TextDocument::getSelection() const {
	if ( mLastSelection >= 0 && mLastSelection < mSelection.size() )
		return mSelection[mLastSelection];
	return mSelection.front();
}

TextDocumentLine& TextDocument::line( const size_t& index ) {
	static TextDocumentLine safeLine = TextDocumentLine( "", nullptr );
	eeASSERT( index < linesCount() );
	return index >= linesCount() ? safeLine : mLines[index];
}

const TextDocumentLine& TextDocument::line( const size_t& index ) const {
	static TextDocumentLine safeLine = TextDocumentLine( "", nullptr );
	eeASSERT( index < linesCount() );
	return index >= linesCount() ? safeLine : mLines[index];
}

std::size_t TextDocument::linesCount() const {
	Lock l( mLinesMutex );
	return mLines.size();
}

const TextDocumentLine& TextDocument::getCurrentLine() const {
	return mLines[getSelection().start().line()];
}

bool TextDocument::hasSelection() const {
	return mSelection.hasSelection();
}

const std::array<Uint8, 16>& TextDocument::getHash() const {
	return mHash;
}

std::string TextDocument::getHashHexString() const {
	return MD5::hexDigest( mHash );
}

String TextDocument::getText( const TextRange& range ) const {
	String result;
	getTextToBuffer( range, result );
	return result;
}

void TextDocument::getTextToBuffer( const TextRange& range, String& buffer ) const {
	Lock l( mLinesMutex );
	Lock l2( *mDocumentMutex );

	buffer.clear();
	appendText( range, buffer );
}

void TextDocument::appendText( const TextRange& range, String& buffer ) const {
	TextRange nrange = sanitizeRange( range.normalized() );
	if ( !nrange.hasSelection() )
		return;

	Int64 startLine = nrange.start().line();
	Int64 endLine = nrange.end().line();
	Int64 startCol = nrange.start().column();
	Int64 endCol = nrange.end().column();

	std::size_t totalSize = 0;
	if ( startLine == endLine ) {
		totalSize = endCol - startCol;
	} else {
		totalSize += ( mLines[startLine].size() - startCol );
		for ( Int64 i = startLine + 1; i < endLine; ++i ) {
			totalSize += mLines[i].size();
		}
		totalSize += endCol;
	}

	buffer.reserve( buffer.size() + totalSize );

	if ( startLine == endLine ) {
		buffer.append( mLines[startLine].getText(), startCol, endCol - startCol );
	} else {
		buffer.append( mLines[startLine].getText(), startCol, mLines[startLine].size() - startCol );

		for ( Int64 i = startLine + 1; i < endLine; ++i ) {
			buffer.append( mLines[i].getText() );
		}

		if ( endCol > 0 ) {
			buffer.append( mLines[endLine].getText(), 0, endCol );
		}
	}
}

String TextDocument::getText() const {
	return getText( getDocRange() );
}

String TextDocument::getAllSelectedText() const {
	String text;
	getAllSelectedTextToBuffer( text );
	return text;
}

void TextDocument::getAllSelectedTextToBuffer( String& buffer ) const {
	Lock l( mLinesMutex );
	Lock l2( *mDocumentMutex );

	buffer.clear();
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		const auto& range = mSelection[i];
		if ( range.start() == range.end() )
			continue;
		const auto size = buffer.size();
		appendText( range, buffer );
		if ( buffer.size() != size && i + 1 < mSelection.size() )
			buffer += '\n';
	}
}

String TextDocument::toString() {
	Lock l( mLinesMutex );
	Lock l2( *mDocumentMutex );
	String stream;
	std::size_t totalSize = 0;
	for ( const auto& line : mLines )
		totalSize += line.size();
	stream.reserve( totalSize );
	for ( const auto& line : mLines )
		stream.append( line.getText() );
	return stream;
}

void TextDocument::toUtf8String( std::string& stream ) {
	Lock l( mLinesMutex );
	Lock l2( *mDocumentMutex );
	std::size_t utf8Size = 0;
	for ( const auto& line : mLines )
		utf8Size += String::utf8EncodedLength( line.getText().getString(), line.getTextHints() );

	stream.clear();
	stream.reserve( utf8Size );

	for ( const auto& line : mLines )
		String::appendUtf8( line.getText().getString(), stream, line.getTextHints() );
}

std::string TextDocument::toUtf8String() {
	std::string stream;
	toUtf8String( stream );
	return stream;
}

std::vector<std::string> TextDocument::getDefaultCommandList() {
	std::vector<std::string> commands;
	commands.reserve( getBuiltinCommands().size() );
	for ( const auto& [name, command] : getBuiltinCommands() )
		commands.push_back( name );
	return commands;
}

std::vector<std::string> TextDocument::getCommandList() const {
	std::vector<std::string> cmds;
	cmds.reserve( getBuiltinCommands().size() + mCommands.size() + mRefCommands.size() +
				  ( mSharedRefCommands ? mSharedRefCommands->size() : 0 ) );
	for ( const auto& cmd : getBuiltinCommands() ) {
		if ( !isDefaultCommandRemoved( cmd.first ) )
			cmds.push_back( cmd.first );
	}
	if ( mSharedRefCommands ) {
		for ( const auto& cmd : *mSharedRefCommands )
			cmds.push_back( cmd.first );
	}
	for ( const auto& cmd : mRefCommands )
		cmds.push_back( cmd.first );
	for ( const auto& cmd : mCommands )
		cmds.push_back( cmd.first );
	return cmds;
}

bool TextDocument::isRunningTransaction() const {
	return mRunningTransaction;
}

void TextDocument::setRunningTransaction( const bool runningTransaction ) {
	mRunningTransaction = runningTransaction;
}

String TextDocument::getSelectedText() const {
	return getText( getSelection() );
}

String TextDocument::getSelectedText( const size_t& cursorIdx ) const {
	return getText( getSelectionIndex( cursorIdx ) );
}

size_t TextDocument::getLastSelection() const {
	return mLastSelection;
}

bool TextDocument::selectionExists( const TextRange& selection ) {
	return mSelection.exists( selection );
}

bool TextDocument::selectionExists( const TextPosition& selection ) {
	return mSelection.exists( { selection, selection } );
}

String::StringBaseType TextDocument::getPrevChar() const {
	return getChar( positionOffset( getSelection().start(), -1 ) );
}

String::StringBaseType TextDocument::getNextChar() const {
	return getChar( positionOffset( getSelection().start(), 1 ) );
}

String::StringBaseType TextDocument::getPrevChar( const TextPosition& pos ) const {
	return getChar( positionOffset( pos, -1 ) );
}

String::StringBaseType TextDocument::getNextChar( const TextPosition& pos ) const {
	return getChar( positionOffset( pos, 1 ) );
}

String::StringBaseType TextDocument::getCurrentChar() const {
	return getChar( getSelection().start() );
}

String::StringBaseType TextDocument::getChar( const TextPosition& position ) const {
	auto pos = sanitizePosition( position );
	Lock l( mLinesMutex );
	return mLines[pos.line()][pos.column()];
}

String::StringBaseType
TextDocument::getCharFromUnsanitizedPosition( const TextPosition& position ) const {
	Lock l( mLinesMutex );
	return mLines[position.line()][position.column()];
}

TextPosition TextDocument::insert( const size_t& cursorIdx, const TextPosition& position,
								   const String& text ) {
	mUndoStack.clearRedoStack();
	return insert( cursorIdx, position, text, mUndoStack.getUndoStackContainer(),
				   mTimer.getElapsedTime() );
}

TextPosition TextDocument::insert( const size_t& cursorIdx, TextPosition position,
								   const String& text, UndoStackContainer& undoStack,
								   const Time& time, bool fromUndoRedo ) {
	if ( text.empty() )
		return position;

	mModificationId++;

	if ( fromUndoRedo ) {
		if ( cursorIdx >= mSelection.size() ) {
			while ( cursorIdx >= mSelection.size() )
				mSelection.push_back( { position, position } );
			notifyCursorChanged();
			notifySelectionChanged();
		}
	} else {
		eeASSERT( cursorIdx < mSelection.size() );
	}

	position = sanitizePosition( position );
	size_t lineCount = linesCount();
	Int64 linesAdd = 0;
	Int64 lastInsertedLineLength = 0;
	bool multiline = text.find( '\n' ) != String::InvalidPos;

	{
		Lock l( mLinesMutex );
		if ( !multiline ) {
			mLines[position.line()].insert( position.column(), text );
		} else {
			Lock l2( *mDocumentMutex );
			String before = mLines[position.line()].substr( 0, position.column() );
			String after = mLines[position.line()].substr( position.column() );
			String::View textView = text.view();
			linesAdd = static_cast<Int64>( std::count( textView.begin(), textView.end(), '\n' ) );
			// Build the new document lines once and insert the complete range. Inserting each
			// line separately repeatedly grows the vector and shifts its trailing elements.
			SmallVector<TextDocumentLine, 8> lines;
			lines.reserve( static_cast<size_t>( linesAdd ) );

			size_t lineStart = 0;
			for ( Int64 i = 0; i <= linesAdd; ++i ) {
				size_t newLine = textView.find( '\n', lineStart );
				size_t lineEnd = newLine == String::InvalidPos ? textView.size() : newLine + 1;
				if ( i == linesAdd )
					lastInsertedLineLength = static_cast<Int64>( lineEnd - lineStart );
				String line( textView.substr( lineStart, lineEnd - lineStart ) );
				if ( i == 0 )
					line.insert( 0, before );
				if ( i == linesAdd )
					line.append( after );
				if ( i == 0 )
					mLines[position.line()].setText( std::move( line ) );
				else
					lines.emplace_back( std::move( line ), mDocumentMutex );
				lineStart = lineEnd;
			}

			mLines.insert( mLines.begin() + position.line() + 1,
						   std::make_move_iterator( lines.begin() ),
						   std::make_move_iterator( lines.end() ) );
		}
	}

	// Never notify with the lines locked: the clients lock is always taken before the lines lock,
	// since the clients read the lines from their callbacks.
	notifyLinesChanged( position.line(), position.line() + linesAdd );

	// The multiline construction above already knows the final line and column. Start from that
	// line instead of walking every inserted line again, while still letting positionOffset() move
	// the endpoint to a grapheme boundary when the inserted text joins the existing suffix.
	TextPosition cursor =
		multiline ? positionOffset( { position.line() + linesAdd, 0 }, lastInsertedLineLength )
				  : positionOffset( position, text.size() );

	mUndoStack.pushSelection( undoStack, cursorIdx, mSelection, time );
	mUndoStack.pushRemove( undoStack, cursorIdx, { position, cursor }, time );

	if ( linesAdd > 0 ) {
		mHighlighter->moveHighlight( position.line(), position.line(), linesAdd );
		notifyDocumentLineMove( position.line(), position.line(), linesAdd );
	}

	notifyTextChanged( { { position, position }, text } );

	if ( lineCount != linesCount() ) {
		notifyLineCountChanged( lineCount, linesCount() );
	}

	if ( mSelection.size() > 1 ) {
		auto lastNL = text.find_last_of( L'\n' );
		Int64 newCols = lastNL != String::InvalidPos ? text.size() - 1 - lastNL : text.size();
		size_t curIdx = 0;
		for ( auto& sel : mSelection ) {
			auto selNorm( sel.normalized() );
			if ( selNorm.start().line() < position.line() ) {
				curIdx++;
				continue;
			}
			Int64 addLines = position.line() < selNorm.start().line() ||
									 position.column() < selNorm.start().column()
								 ? linesAdd
								 : 0;
			if ( lastNL != String::InvalidPos && lastNL != text.size() && curIdx != cursorIdx ) {
				if ( position.line() == sel.start().line() &&
					 position.column() < sel.start().column() )
					sel.start().setColumn( sel.start().column() - position.column() );
				if ( position.line() == sel.end().line() && position.column() < sel.end().column() )
					sel.end().setColumn( sel.end().column() - position.column() );
			}
			sel.start().setLine( sel.start().line() + addLines );
			sel.end().setLine( sel.end().line() + addLines );
			if ( newCols != 0 && selNorm.start().line() == position.line() &&
				 selNorm.start().column() >= position.column() ) {
				sel.start().setColumn( positionOffset( sel.start(), newCols ).column() );
				sel.end().setColumn( positionOffset( sel.end(), newCols ).column() );
			}
			sel = sanitizeRange( sel );
			curIdx++;
		}
	}

	return cursor;
}

size_t TextDocument::remove( const size_t& cursorIdx, TextRange range ) {
	if ( !range.hasSelection() )
		return 0;
	size_t lineCount = linesCount();
	mUndoStack.clearRedoStack();
	size_t linesRemoved = remove( cursorIdx, sanitizeRange( range.normalized() ),
								  mUndoStack.getUndoStackContainer(), mTimer.getElapsedTime() );
	if ( lineCount != linesCount() ) {
		notifyLineCountChanged( lineCount, linesCount() );
	}
	return linesRemoved;
}

size_t TextDocument::remove( const size_t& cursorIdx, TextRange range,
							 UndoStackContainer& undoStack, const Time& time, bool fromUndoRedo ) {
	if ( !range.hasSelection() )
		return 0;

	mModificationId++;

	if ( fromUndoRedo ) {
		if ( cursorIdx >= mSelection.size() ) {
			while ( cursorIdx >= mSelection.size() )
				mSelection.push_back( range );
			mSelection.sort();
			notifyCursorChanged();
			notifySelectionChanged();
		}
	} else {
		eeASSERT( cursorIdx < mSelection.size() );
	}

	TextRange originalRange = range;
	String removedText( getText( range ) );
	mUndoStack.pushSelection( undoStack, cursorIdx, mSelection, time );
	mUndoStack.pushInsert( undoStack, removedText, cursorIdx, range.start(), time );

	Int64 linesRemoved = 0;
	bool deletedAcrossNewLine = false;

	// First delete all the lines in between the first and last one.
	{
		Lock l( mLinesMutex );
		if ( range.start().line() + 1 < range.end().line() ) {
			mLines.erase( mLines.begin() + range.start().line() + 1,
						  mLines.begin() + range.end().line() );
			linesRemoved = range.end().line() - ( range.start().line() + 1 );
			range.end().setLine( range.start().line() + 1 );
		}
	}

	if ( range.start().line() == range.end().line() ) {
		// Delete within same line.
		TextDocumentLine& line = this->line( range.start().line() );
		bool wholeLineIsSelected =
			range.start().column() == 0 && range.end().column() == (Int64)line.size();

		if ( wholeLineIsSelected ) {
			line.setText( "\n" );
		} else {
			auto beforeSelection = line.substr( 0, range.start().column() );
			auto afterSelection =
				!line.empty() && range.end().column() < (Int64)line.size()
					? line.substr( range.end().column(), line.size() - range.end().column() )
					: "";

			if ( !beforeSelection.empty() && beforeSelection[beforeSelection.size() - 1] == '\n' )
				beforeSelection = beforeSelection.substr( 0, beforeSelection.size() - 1 );
			if ( afterSelection.empty() || afterSelection[afterSelection.size() - 1] != '\n' )
				afterSelection += '\n';

			line.setText( beforeSelection + afterSelection );
		}
	} else {
		// Delete across a newline, merging lines.
		eeASSERT( range.start().line() == range.end().line() - 1 );
		TextDocumentLine& firstLine = line( range.start().line() );
		TextDocumentLine& secondLine = line( range.end().line() );
		auto beforeSelection = firstLine.substr( 0, range.start().column() );
		auto afterSelection = !secondLine.empty() && range.end().column() < (Int64)secondLine.size()
								  ? secondLine.substr( range.end().column(),
													   secondLine.size() - range.end().column() )
								  : "";

		if ( !beforeSelection.empty() && beforeSelection[beforeSelection.size() - 1] == '\n' )
			beforeSelection = beforeSelection.substr( 0, beforeSelection.size() - 1 );
		if ( afterSelection.empty() || afterSelection[afterSelection.size() - 1] != '\n' )
			afterSelection += '\n';

		firstLine.setText( beforeSelection + afterSelection );

		Lock l( mLinesMutex );
		mLines.erase( mLines.begin() + range.end().line() );
		linesRemoved += 1;
		deletedAcrossNewLine = true;
	}

	{
		Lock l( mLinesMutex );
		if ( mLines.empty() )
			mLines.emplace_back( String( "\n" ), mDocumentMutex );
	}

	if ( mSelection.size() > 1 ) {
		auto oriNm( originalRange.normalized() );
		Int64 lineRem = oriNm.end().line() - oriNm.start().line();
		size_t curIdx = 0;

		Int64 colRem = oriNm.start().line() == oriNm.end().line()
						   ? oriNm.end().column() - oriNm.start().column()
						   : oriNm.end().column();

		for ( auto& sel : mSelection ) {
			if ( curIdx == cursorIdx ) {
				curIdx++;
				continue;
			}

			auto selNm( sel.normalized() );
			auto selOri( sel );

			if ( selNm.start().line() < oriNm.end().line() ) {
				curIdx++;
				continue;
			}

			if ( lineRem != 0 ) {
				sel.start().setLine( sel.start().line() - lineRem );
				sel.end().setLine( sel.end().line() - lineRem );
			}

			if ( selOri.start().line() == oriNm.end().line() &&
				 selOri.start().column() >= oriNm.end().column() ) {
				if ( sel.start().line() != selOri.start().line() )
					sel.start().setColumn( oriNm.start().column() + sel.start().column() - colRem );
				else
					sel.start().setColumn( sel.start().column() - colRem );
			}

			if ( selOri.end().line() == oriNm.end().line() &&
				 selOri.end().column() >= oriNm.end().column() ) {
				if ( selOri.end().line() != sel.end().line() )
					sel.end().setColumn( oriNm.start().column() + sel.end().column() - colRem );
				else
					sel.end().setColumn( sel.end().column() - colRem );
			}

			sel = sanitizeRange( sel );
			curIdx++;
		}
	}

	if ( linesRemoved > 0 ) {
		mHighlighter->moveHighlight( deletedAcrossNewLine ? range.start().line()
														  : range.end().line(),
									 range.end().line(), -linesRemoved );
		notifyDocumentLineMove( originalRange.start().line(), originalRange.end().line(),
								-linesRemoved );
	}

	notifyTextChanged( { originalRange, "" }, &removedText );
	notifyLineChanged( range.start().line() );

	return linesRemoved;
}

TextPosition TextDocument::positionOffset( TextPosition position, int columnOffset,
										   bool sanitizeInput ) const {
	if ( sanitizeInput )
		position = sanitizePosition( position );
	position.setColumn( position.column() + columnOffset );

	// Try to do the offset respecting graphene boundaries
	if ( columnOffset ) {
		Int64 lineLen = getLineLength( position.line() );

		if ( position.column() > 0 && position.column() < lineLen - 1 ) {
			Int64 cursorIndex = position.column();

			// The Unicode standard recommends that grapheme boundaries
			// be used as text insertion/deletion points since this is
			// what most users would expect from text editing software

			// We first increment/decrement the cursor based on user input
			int direction = columnOffset > 0 ? 1 : -1;

			// As long as we are not at a grapheme boundary yet, keep
			// moving the cursor position until we arrive at one
			if ( position.line() >= 0 && position.line() < static_cast<Int64>( mLines.size() ) ) {
				Lock l( mLinesMutex );
				const auto& text = mLines[position.line()].getText();
				while ( cursorIndex > 0 && cursorIndex < lineLen - 1 &&
						!text.isGraphemeBoundary( cursorIndex ) ) {
					cursorIndex += direction;
				}
			}

			if ( position.column() != cursorIndex )
				position.setColumn( cursorIndex );
		}
	}

	while ( position.line() > 0 && position.column() < 0 ) {
		position.setLine( position.line() - 1 );
		position.setColumn(
			eemax<Int64>( 0, position.column() + (Int64)getLineLength( position.line() ) ) );
	}
	while ( position.line() < (Int64)linesCount() - 1 &&
			position.column() >
				(Int64)eemax<Int64>( 0, (Int64)getLineLength( position.line() ) - 1 ) ) {
		position.setColumn( position.column() - getLineLength( position.line() ) );
		position.setLine( position.line() + 1 );
	}
	return sanitizePosition( position );
}

TextPosition TextDocument::positionOffset( TextPosition position, TextPosition offset ) const {
	return sanitizePosition( position + offset );
}

bool TextDocument::replaceLine( Int64 lineNum, const String& text ) {
	if ( lineNum >= 0 && lineNum < (Int64)linesCount() ) {
		TextRange oldSelection = getSelection();
		setSelection( { startOfLine( { lineNum, 0 } ), endOfLine( { lineNum, 0 } ) } );
		textInput( text, false );
		setSelection( oldSelection );
		return true;
	}
	return false;
}

bool TextDocument::replaceCurrentLine( const String& text ) {
	return replaceLine( getSelection().start().line(), text );
}

TextPosition TextDocument::nextChar( TextPosition position ) const {
	return positionOffset( position, 1 );
}

TextPosition TextDocument::previousChar( TextPosition position ) const {
	return positionOffset( position, -1 );
}

TextPosition TextDocument::previousWordBoundary( TextPosition position, bool ignoreFirstNonWord,
												 std::size_t maxSeekChars,
												 bool returnInvalidOnMaxSeek ) const {
	auto ch = getChar( positionOffset( position, -1 ) );
	bool inWord = !isNonWord( ch );
	if ( !ignoreFirstNonWord && !inWord )
		return position;
	String::StringBaseType nextChar = 0;
	Int64 seekChars = static_cast<Int64>( maxSeekChars );
	do {
		TextPosition curPos = position;
		position = positionOffset( position, -1 );
		if ( curPos == position ) {
			break;
		}
		nextChar = getChar( positionOffset( position, -1 ) );
	} while ( ( ( inWord && !isNonWord( nextChar ) ) || ( !inWord && nextChar == ch ) ) &&
			  --seekChars );
	return returnInvalidOnMaxSeek && seekChars == 0 ? TextPosition() : position;
}

TextPosition TextDocument::nextWordBoundary( TextPosition position, bool ignoreFirstNonWord,
											 std::size_t maxSeekChars,
											 bool returnInvalidOnMaxSeek ) const {
	auto ch = getChar( position );
	bool inWord = !isNonWord( ch );
	if ( !ignoreFirstNonWord && !inWord )
		return position;
	String::StringBaseType nextChar = 0;
	Int64 seekChars = static_cast<Int64>( maxSeekChars );
	do {
		TextPosition curPos = position;
		position = positionOffset( position, 1 );
		if ( curPos == position ) {
			break;
		}
		nextChar = getChar( position );
	} while ( ( ( inWord && !isNonWord( nextChar ) ) || ( !inWord && nextChar == ch ) ) &&
			  --seekChars );
	return returnInvalidOnMaxSeek && seekChars == 0 ? TextPosition() : position;
}

TextPosition TextDocument::previousSpaceBoundaryInLine( TextPosition position,
														std::size_t maxSeekChars,
														bool returnInvalidOnMaxSeek ) const {
	auto ch = getChar( positionOffset( position, -1 ) );
	bool inWord = ch != ' ';
	String::StringBaseType nextChar = 0;
	Int64 seekChars = static_cast<Int64>( maxSeekChars );
	do {
		TextPosition curPos = position;
		position = positionOffset( position, -1 );
		if ( curPos == position )
			break;
		if ( curPos.line() != position.line() ) {
			position = curPos;
			break;
		}
		nextChar = getChar( positionOffset( position, -1 ) );
	} while ( ( ( inWord && nextChar != ' ' ) || ( !inWord && nextChar == ch ) ) && --seekChars );
	return returnInvalidOnMaxSeek && seekChars == 0 ? TextPosition() : position;
}

TextPosition TextDocument::nextSpaceBoundaryInLine( TextPosition position, std::size_t maxSeekChars,
													bool returnInvalidOnMaxSeek ) const {
	auto ch = getChar( position );
	bool inWord = ch != ' ';
	String::StringBaseType nextChar = 0;
	Int64 seekChars = static_cast<Int64>( maxSeekChars );
	do {
		TextPosition curPos = position;
		position = positionOffset( position, 1 );
		if ( curPos == position )
			break;
		if ( curPos.line() != position.line() ) {
			position = curPos;
			break;
		}
		nextChar = getChar( position );
	} while ( ( ( inWord && nextChar != ' ' ) || ( !inWord && nextChar == ch ) ) && --seekChars );
	return returnInvalidOnMaxSeek && seekChars == 0 ? TextPosition() : position;
}

TextPosition TextDocument::startOfWord( TextPosition position ) const {
	while ( true ) {
		TextPosition curPos = positionOffset( position, -1 );
		String::StringBaseType ch = getChar( curPos );
		if ( isNonWord( ch ) || position == curPos ) {
			break;
		}
		position = curPos;
	}
	return position;
}

TextPosition TextDocument::endOfWord( TextPosition position ) const {
	while ( true ) {
		TextPosition curPos = positionOffset( position, 1 );
		String::StringBaseType ch = getChar( position );
		if ( isNonWord( ch ) || position == curPos ) {
			break;
		}
		position = curPos;
	}
	return position;
}

TextPosition TextDocument::startOfLine( TextPosition position ) const {
	position = sanitizePosition( position );
	return TextPosition( position.line(), 0 );
}

TextPosition TextDocument::endOfLine( TextPosition position ) const {
	position = sanitizePosition( position );
	return TextPosition( position.line(), getLineLength( position.line() ) - 1 );
}

TextPosition TextDocument::startOfContent( TextPosition start ) {
	start = sanitizePosition( start );
	const String& ln = line( start.line() ).getText();
	size_t to = start.column();
	int indent = 0;
	for ( size_t i = 0; i < to; i++ ) {
		if ( '\t' == ln[i] || ' ' == ln[i] ) {
			indent++;
		} else {
			break;
		}
	}
	return { start.line(), indent };
}

TextPosition TextDocument::startOfDoc() const {
	return TextPosition( 0, 0 );
}

TextPosition TextDocument::endOfDoc() const {
	auto lineCount = linesCount();
	return TextPosition( lineCount - 1, getLineLength( lineCount - 1 ) - 1 );
}

TextRange TextDocument::getDocRange() const {
	return { startOfDoc(), endOfDoc() };
}

TextRange TextDocument::getLineRange( Int64 line ) const {
	return { startOfLine( { line, 0 } ), endOfLine( { line, 0 } ) };
}

std::size_t TextDocument::getLineLength( Int64 line ) const {
	// eeASSERT( line < (Int64)linesCount() );
	Lock l( mLinesMutex );
	return line >= (Int64)mLines.size() ? 0 : mLines[line].size();
}

Uint64 TextDocument::getLineLengths( std::vector<Int64>& lengths ) const {
	ScopedReadLock lock( *this );
	lengths.resize( mLines.size() );
	for ( size_t line = 0; line < mLines.size(); ++line )
		lengths[line] = static_cast<Int64>( mLines[line].mText.size() );
	return mModificationId;
}

void TextDocument::safeLineOp( Int64 line, std::function<void( TextDocumentLine& )> op ) {
	Lock l( mLinesMutex );
	static TextDocumentLine safeLine = TextDocumentLine( "", nullptr );
	if ( line >= 0 && line < (Int64)mLines.size() ) {
		op( mLines[line] );
	} else {
		op( safeLine );
	}
}

String TextDocument::getLineText( Int64 line ) const {
	// eeASSERT( line < (Int64)linesCount() );
	Lock l( mLinesMutex );
	return line >= (Int64)mLines.size() ? String() : mLines[line].getText();
}

String TextDocument::getLineTextSubStr( Int64 line, std::size_t pos, std::size_t n ) const {
	// eeASSERT( line < (Int64)linesCount() );
	Lock l( mLinesMutex );
	return line >= (Int64)mLines.size() ? String() : mLines[line].getText().substr( pos, n );
}

String::HashType TextDocument::getLineHash( Int64 line ) const {
	// eeASSERT( line < (Int64)linesCount() );
	Lock l( mLinesMutex );
	return line >= (Int64)mLines.size() ? 0 : mLines[line].getHash();
}

String TextDocument::getLineTextWithoutNewLine( Int64 line ) const {
	// eeASSERT( line < (Int64)linesCount() );
	Lock l( mLinesMutex );
	return line >= (Int64)mLines.size() ? String() : mLines[line].getTextWithoutNewLine();
}

String::View TextDocument::getLineTextViewWithoutNewLine( Int64 line ) const {
	// eeASSERT( line < (Int64)linesCount() );
	Lock l( mLinesMutex );
	return line >= (Int64)mLines.size() ? String::View() : mLines[line].getTextViewWithoutNewLine();
}

void TextDocument::getLineTextToBuffer( Int64 line, String& buffer ) const {
	// eeASSERT( line < (Int64)linesCount() );
	Lock l( mLinesMutex );
	if ( line >= (Int64)mLines.size() ) {
		buffer.clear();
		return;
	}
	buffer = mLines[line].getText();
}

std::string TextDocument::getLineTextUtf8( Int64 line ) const {
	// eeASSERT( line < (Int64)linesCount() );
	Lock l( mLinesMutex );
	return line >= (Int64)mLines.size() ? std::string() : mLines[line].getText().toUtf8();
}

void TextDocument::getLineTextToBufferUtf8( Int64 line, std::string& buffer ) const {
	// eeASSERT( line < (Int64)linesCount() );
	Lock l( mLinesMutex );
	if ( line >= (Int64)mLines.size() ) {
		buffer.clear();
		return;
	}
	buffer = mLines[line].getText().toUtf8();
}

void TextDocument::deleteTo( const size_t& cursorIdx, int offset ) {
	eeASSERT( cursorIdx < mSelection.size() );
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );
	TextPosition cursorPos = mSelection[cursorIdx].normalized().start();
	if ( mSelection[cursorIdx].hasSelection() ) {
		remove( cursorIdx, getSelectionIndex( cursorIdx ) );
	} else {
		TextPosition delPos = positionOffset( cursorPos, offset );
		TextRange range( cursorPos, delPos );
		remove( cursorIdx, range );
		range = range.normalized();
		cursorPos = range.start();
	}
	setSelection( cursorIdx, cursorPos );
}

bool TextDocument::deleteSelection( const size_t& cursorIdx ) {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );
	if ( !getSelectionIndex( cursorIdx ).hasSelection() )
		return false;
	TextPosition cursorPos = getSelectionIndex( cursorIdx ).normalized().start();
	remove( cursorIdx, getSelectionIndex( cursorIdx ) );
	setSelection( cursorIdx, cursorPos );
	return true;
}

bool TextDocument::deleteSelection() {
	bool somethingWasDeleted = false;
	for ( size_t i = 0; i < mSelection.size(); ++i )
		somethingWasDeleted |= deleteSelection( i );
	return somethingWasDeleted;
}

void TextDocument::selectTo( TextPosition position ) {
	setSelection( TextRange( sanitizePosition( position ), getSelection().end() ) );
}

void TextDocument::selectTo( int offset ) {
	const TextRange& range = getSelection();
	TextPosition posOffset = positionOffset( range.start(), offset );
	setSelection( TextRange( posOffset, range.end() ) );
}

void TextDocument::selectTo( const size_t& cursorIdx, TextPosition position ) {
	setSelection( cursorIdx,
				  TextRange( sanitizePosition( position ), getSelectionIndex( cursorIdx ).end() ) );
}

void TextDocument::selectTo( const size_t& cursorIdx, int offset ) {
	const TextRange& range = getSelectionIndex( cursorIdx );
	TextPosition posOffset = positionOffset( range.start(), offset );
	setSelection( cursorIdx, TextRange( posOffset, range.end() ) );
}

void TextDocument::moveTo( TextPosition offset ) {
	setSelection( offset );
}

void TextDocument::moveTo( int columnOffset ) {
	setSelection( positionOffset( getSelection().start(), columnOffset ) );
}

void TextDocument::moveTo( const size_t& cursorIdx, TextPosition offset ) {
	setSelection( cursorIdx, offset );
}

void TextDocument::moveTo( const size_t& cursorIdx, int columnOffset ) {
	setSelection( cursorIdx, positionOffset( getSelection().start(), columnOffset ) );
}

std::vector<bool> TextDocument::autoCloseBrackets( const String& text ) {
	static const std::vector<std::pair<String::StringBaseType, String::StringBaseType>>
		sAutoCloseBracketsPairs = { { '(', ')' }, { '{', '}' },	  { '[', ']' },
									{ '"', '"' }, { '\'', '\'' }, { '`', '`' } };

	if ( 1 != text.size() )
		return {};

	size_t pos = std::numeric_limits<size_t>::max();
	bool isClose = false;
	bool isSame = false;
	for ( size_t i = 0; i < sAutoCloseBracketsPairs.size(); i++ ) {
		if ( text[0] == sAutoCloseBracketsPairs[i].first ||
			 text[0] == sAutoCloseBracketsPairs[i].second ) {
			pos = i;
			isClose = text[0] == sAutoCloseBracketsPairs[i].second;
			isSame = sAutoCloseBracketsPairs[i].first == sAutoCloseBracketsPairs[i].second;
			break;
		}
	}

	if ( pos == std::numeric_limits<size_t>::max() )
		return {};

	std::vector<bool> inserted;
	inserted.reserve( mSelection.size() );
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		auto& sel = mSelection[i];
		if ( sel.hasSelection() ) {
			replaceSelection( i, sAutoCloseBracketsPairs[pos].first + getSelectedText( i ) +
									 sAutoCloseBracketsPairs[pos].second );
			inserted.push_back( true );
		} else if ( mAutoCloseBrackets ) {
			// Confirm it's enabled
			auto closeChar = sAutoCloseBracketsPairs[pos].second;
			if ( std::find_if( mAutoCloseBracketsPairs.begin(), mAutoCloseBracketsPairs.end(),
							   [closeChar]( auto bracket ) {
								   return bracket.second == closeChar;
							   } ) == mAutoCloseBracketsPairs.end() )
				continue;
			bool mustClose = true;

			if ( sel.start().column() < (Int64)line( sel.start().line() ).size() ) {
				auto ch = getChar( sel.start() );

				if ( isClose && ch == closeChar &&
					 ( !isSame || ( sel.start().column() - 1 >= 0 &&
									getPrevChar( sel.start() ) == text[0] ) ) ) {
					deleteTo( i, 1 );
					inserted.push_back( false );
					continue;
				}

				if ( isClose && !isSame ) {
					mustClose = false;
				} else if ( !isClose && !isNonWord( ch ) ) {
					mustClose = false;
				}
			}

			if ( mustClose && isSame ) {
				Int64 left = sel.start().column() - 1;
				Int64 right = sel.start().column();
				const String& lineText = line( sel.start().line() ).getText();
				Int64 len = lineText.size();
				Int64 limitLeft = eemax<Int64>( 0ll, sel.start().column() - 512 );
				Int64 limitRight = eemin<Int64>( len, sel.start().column() + 512 );
				int unclosedQuotes = 0;
				while ( left >= limitLeft || right < limitRight ) {
					bool matchLeft = left >= limitLeft && lineText[left] == text[0];
					bool matchRight = right < limitRight && lineText[right] == text[0];
					if ( matchLeft && matchRight ) {
						left--;
						right++;
					} else if ( matchLeft ) {
						unclosedQuotes++;
						left--;
					} else if ( matchRight ) {
						unclosedQuotes++;
						right++;
					} else {
						if ( left >= limitLeft )
							left--;
						if ( right < limitRight )
							right++;
					}
				}
				if ( unclosedQuotes % 2 != 0 )
					mustClose = false;
			}

			if ( mustClose && !isSame && !isClose ) {
				int balance = 0;
				int unmatchedRight = 0;
				const String& lineText = line( sel.start().line() ).getText();
				Int64 len = lineText.size();
				Int64 limitLeft = eemax<Int64>( 0, sel.start().column() - 512 );
				Int64 limitRight = eemin<Int64>( len, sel.start().column() + 512 );
				for ( Int64 k = limitLeft; k < limitRight; ++k ) {
					if ( lineText[k] == text[0] ) {
						balance++;
					} else if ( lineText[k] == closeChar ) {
						if ( balance > 0 ) {
							balance--;
						} else if ( k >= sel.start().column() ) {
							unmatchedRight++;
						}
					}
				}
				if ( unmatchedRight > 0 )
					mustClose = false;
			}

			if ( mustClose ) {
				setSelection(
					i, positionOffset( insert( i, sel.start(), text + String( closeChar ) ), -1 ) );
				inserted.push_back( true );
			} else {
				inserted.push_back( false );
			}
		}
	}

	return inserted;
}

void TextDocument::textInput( const String& text, bool mightBeInteresting ) {
	BoolScopedOp op( mDoingTextInput, true );
	BoolScopedOp op2( mInsertingText, true );

	if ( 1 == text.size() && mAutoCloseBrackets ) {
		auto inserted = autoCloseBrackets( text );

		if ( !inserted.empty() ) {
			for ( size_t i = 0; i < mSelection.size(); ++i ) {
				if ( inserted[i] || i >= inserted.size() )
					continue;

				if ( mSelection[i].hasSelection() )
					deleteTo( i, 0 );
				setSelection( i, insert( i, getSelectionIndex( i ).start(), text ) );
			}

			return;
		}
	}

	auto crPOS = text.find_first_of( '\r' );
	if ( crPOS != String::InvalidPos ) {
		String textCpy( text );
		textCpy.replaceAll( "\r", "" );

		for ( size_t i = 0; i < mSelection.size(); ++i ) {
			if ( mSelection[i].hasSelection() )
				deleteTo( i, 0 );
			setSelection( i, insert( i, getSelectionIndex( i ).start(), textCpy ) );
		}
	} else {

		for ( size_t i = 0; i < mSelection.size(); ++i ) {
			if ( mSelection[i].hasSelection() )
				deleteTo( i, 0 );
			setSelection( i, insert( i, getSelectionIndex( i ).start(), text ) );
		}
	}

	if ( mightBeInteresting )
		mLastCursorChangeWasInteresting = true;
}

void TextDocument::pasteText( String&& text ) {
	if ( text.empty() )
		return;

	if ( text.find_first_of( '\r' ) != String::InvalidPos )
		String::replaceAll( text, "\r", "" );

	if ( !text.empty() &&
		 std::count( text.begin(), text.end(), '\n' ) ==
			 static_cast<Int64>( mSelection.size() ) - 1 &&
		 text.back() != '\n' ) {
		std::vector<String> textLines = text.split( '\n', true, false );
		if ( textLines.size() == mSelection.size() ) {
			BoolScopedOp op( mDoingTextInput, true );
			BoolScopedOp op2( mInsertingText, true );
			for ( size_t i = 0; i < mSelection.size(); ++i ) {
				if ( mSelection[i].hasSelection() )
					deleteTo( i, 0 );
				setSelection( i, insert( i, getSelectionIndex( i ).start(), textLines[i] ) );
			}
		} else {
			textInput( text );
		}
	} else {
		textInput( text );
	}

	mLastCursorChangeWasInteresting = true;
}

void TextDocument::imeTextEditing( const String& text ) {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		if ( mSelection[i].hasSelection() )
			deleteTo( i, 0 );
		TextPosition tp( insert( i, getSelectionIndex( i ).start(), text ) );
		setSelection( i, { positionOffset( tp, -text.size() ), tp } );
	}
}

void TextDocument::registerClient( Client* client ) {
	Lock l( mClientsMutex );
	mClients.insert( client );
	if ( mActiveClient == nullptr )
		setActiveClient( client );
}

void TextDocument::unregisterClient( Client* client ) {
	Lock l( mClientsMutex );
	mClients.erase( client );
	if ( mActiveClient == client )
		setActiveClient( nullptr );
}

std::size_t TextDocument::clientOfTypeCount( TextDocument::Client::Type type ) {
	Lock l( mClientsMutex );
	std::size_t count = 0;
	for ( const auto& client : mClients )
		if ( client->getTextDocumentClientType() == type )
			count++;
	return count;
}

void TextDocument::moveToPreviousChar() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		if ( mSelection[i].hasSelection() ) {
			setSelection( i, mSelection[i].normalize().start() );
		} else {
			setSelection( i, positionOffset( mSelection[i].start(), -1 ) );
		}
	}
	mergeSelection();
}

void TextDocument::moveToNextChar() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		if ( mSelection[i].hasSelection() ) {
			setSelection( i, mSelection[i].normalize().end() );
		} else {
			setSelection( i, positionOffset( mSelection[i].start(), 1 ) );
		}
	}
	mergeSelection();
}

void TextDocument::moveToPreviousWord() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		if ( mSelection[i].hasSelection() ) {
			setSelection( i, mSelection[i].normalize().start() );
		} else {
			setSelection( i, previousWordBoundary( mSelection[i].start() ) );
		}
	}
	mergeSelection();
}

void TextDocument::moveToNextWord() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		if ( mSelection[i].hasSelection() ) {
			setSelection( i, mSelection[i].normalize().end() );
		} else {
			setSelection( i, nextWordBoundary( mSelection[i].start() ) );
		}
	}
	mergeSelection();
}

void TextDocument::moveToPreviousLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextPosition pos = mSelection[i].start();
		pos.setLine( pos.line() - 1 );
		setSelection( i, pos, pos );
	}
	mergeSelection();
}

void TextDocument::moveToNextLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextPosition pos = mSelection[i].start();
		pos.setLine( pos.line() + 1 );
		setSelection( i, pos, pos );
	}
	mergeSelection();
}

void TextDocument::moveToPreviousPage( Int64 pageSize ) {
	TextPosition pos = getSelection().start();
	pos.setLine( pos.line() - pageSize );
	setSelection( pos );
}

void TextDocument::moveToNextPage( Int64 pageSize ) {
	TextPosition pos = getSelection().start();
	pos.setLine( pos.line() + pageSize );
	setSelection( pos );
}

void TextDocument::moveToStartOfDoc() {
	resetSelection();
	setSelection( startOfDoc() );
}

void TextDocument::moveToEndOfDoc() {
	resetSelection();
	setSelection( endOfDoc() );
}

void TextDocument::moveToStartOfContent() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextPosition start = getSelectionIndex( i ).start();
		TextPosition indented = startOfContent( endOfLine( start ) );
		setSelection( i, indented.column() == start.column() ? TextPosition( start.line(), 0 )
															 : indented );
	}
	mergeSelection();
}

void TextDocument::selectToStartOfContent() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextPosition start = getSelectionIndex( i ).start();
		TextPosition indented = startOfContent( getSelectionIndex( i ).start() );
		setSelection(
			i, { indented.column() == start.column() ? TextPosition( start.line(), 0 ) : indented,
				 getSelectionIndex( i ).end() } );
	}
	mergeSelection();
}

void TextDocument::moveToStartOfLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		setSelection( i, startOfLine( getSelectionIndex( i ).start() ) );
	mergeSelection();
}

void TextDocument::moveToEndOfLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		setSelection( i, endOfLine( getSelectionIndex( i ).start() ) );
	mergeSelection();
}

void TextDocument::deleteToPreviousChar() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		deleteTo( i, -1 );
	mergeSelection();
}

void TextDocument::deleteToNextChar() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		deleteTo( i, 1 );
	mergeSelection();
}

void TextDocument::deleteToStartOfLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		deleteTo( i, startOfLine( getSelectionIndex( i ).start() ) );
	mergeSelection();
}

void TextDocument::deleteToEndOfLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		deleteTo( i, endOfLine( getSelectionIndex( i ).start() ) );
	mergeSelection();
}

void TextDocument::deleteToPreviousWord() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		deleteTo( i, previousWordBoundary( getSelectionIndex( i ).start() ) );
	mergeSelection();
}

void TextDocument::deleteToNextWord() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		deleteTo( i, nextWordBoundary( getSelectionIndex( i ).start() ) );
	mergeSelection();
}

void TextDocument::deleteWord() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		moveTo( i, previousWordBoundary( getSelectionIndex( i ).start() ) );
		deleteTo( i, nextWordBoundary( getSelectionIndex( i ).start() ) );
	}
	mergeSelection();
}

void TextDocument::deleteCurrentLine() {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		if ( mSelection[i].hasSelection() ) {
			deleteSelection( i );
			continue;
		}
		auto start = startOfLine( getSelectionIndex( i ).start() );
		auto end = positionOffset( endOfLine( getSelectionIndex( i ).start() ), 1 );
		remove( i, { start, end } );
		setSelection( i, start );
	}
}

void TextDocument::selectToPreviousChar() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		selectTo( i, -1 );
	mergeSelection();
}

void TextDocument::selectToNextChar() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		selectTo( i, 1 );
	mergeSelection();
}

void TextDocument::selectToPreviousWord() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		setSelection( i, { previousWordBoundary( getSelectionIndex( i ).start() ),
						   getSelectionIndex( i ).end() } );
	}
	mergeSelection();
}

void TextDocument::selectToNextWord() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		setSelection( i, { nextWordBoundary( getSelectionIndex( i ).start() ),
						   getSelectionIndex( i ).end() } );
	}
	mergeSelection();
}

TextRange TextDocument::getWordRangeInPosition( const TextPosition& pos, bool basedOnHighlighter ) {
	if ( mHighlighter && basedOnHighlighter ) {
		auto type( mHighlighter->getTokenPositionAt( pos ) );
		return { { pos.line(), type.pos }, { pos.line(), type.pos + (Int64)type.len } };
	}

	return { nextWordBoundary( pos, false ), previousWordBoundary( pos, false ) };
}

TextRange TextDocument::getWordRangeInPosition( bool basedOnHighlighter ) {
	return getWordRangeInPosition( getSelection().start(), basedOnHighlighter );
}

String TextDocument::getWordInPosition( const TextPosition& pos, bool basedOnHighlighter ) {
	return getText( getWordRangeInPosition( pos, basedOnHighlighter ) );
}

String TextDocument::getWordInPosition( bool basedOnHighlighter ) {
	return getWordInPosition( getSelection().start(), basedOnHighlighter );
}

bool TextDocument::mightBeBinary() const {
	return mMightBeBinary;
}

void TextDocument::setMightBeBinary( bool mightBeBinary ) {
	mMightBeBinary = mightBeBinary;
}

TextRange TextDocument::getActiveClientVisibleRange() const {
	if ( mActiveClient )
		return mActiveClient->getVisibleRange();
	return {};
}

HExtLanguageType TextDocument::hExtLanguageType() const {
	return mHExtLanguageType;
}

void TextDocument::setHExtLanguageType( HExtLanguageType hExtLanguageType ) {
	mHExtLanguageType = hExtLanguageType;
}

const Uint64& TextDocument::getModificationId() const {
	return mModificationId;
}

void TextDocument::selectWord( bool withMulticursor ) {
	if ( !hasSelection() ) {
		setSelection( { nextWordBoundary( getSelection().start(), false,
										  std::numeric_limits<std::size_t>::max() ),
						previousWordBoundary( getSelection().start(), false,
											  std::numeric_limits<std::size_t>::max() ) } );
	} else if ( withMulticursor ) {
		String text( getSelectedText() );
		auto res( find( text, getBottomMostCursor().normalized().end() ) );
		if ( res.isValid() && !mSelection.exists( res.result.reversed() ) ) {
			addSelection( res.result.reversed() );
		} else {
			res = findLast( text, getTopMostCursor().normalized().start(), true, false,
							FindReplaceType::Normal,
							{ startOfDoc(), getTopMostCursor().normalized().start() } );
			if ( res.isValid() && !mSelection.exists( res.result ) ) {
				addSelection( res.result );
			}
		}
	}
}

void TextDocument::selectAllWords() {
	if ( !hasSelection() )
		selectWord( false );
	String text( getSelectedText() );
	auto res( findAll( text, true, false, FindReplaceType::Normal,
					   { getBottomMostCursor().normalized().end(), endOfDoc() } ) );
	if ( !res.empty() ) {
		for ( auto& selection : res )
			selection.result.reverse();
		addSelections( res.ranges() );
	}
}

void TextDocument::selectLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		auto sel = getSelectionIndex( i );
		if ( sel.start().line() + 1 < (Int64)linesCount() ) {
			setSelection( i, { { sel.start().line() + 1, 0 }, { sel.start().line(), 0 } } );
		} else {
			setSelection( i, { { sel.start().line(), (Int64)line( sel.start().line() ).size() },
							   { sel.start().line(), 0 } } );
		}
	}
	mergeSelection();
}

void TextDocument::selectSingleLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		auto sel = getSelectionIndex( i );
		setSelection( i, { { sel.start().line(), 0 },
						   { sel.start().line(),
							 eemax( (Int64)line( sel.start().line() ).size() - 1, (Int64)0 ) } } );
	}
	mergeSelection();
}

void TextDocument::selectToPreviousLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextPosition pos = getSelectionIndex( i ).start();
		pos.setLine( pos.line() - 1 );
		setSelection( i, TextRange( pos, getSelectionIndex( i ).end() ) );
	}
	mergeSelection();
}

void TextDocument::selectToNextLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextPosition pos = getSelectionIndex( i ).start();
		pos.setLine( pos.line() + 1 );
		setSelection( i, TextRange( pos, getSelectionIndex( i ).end() ) );
	}
	mergeSelection();
}

void TextDocument::selectToStartOfLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		selectTo( i, startOfLine( getSelectionIndex( i ).start() ) );
	mergeSelection();
}

void TextDocument::selectToEndOfLine() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		selectTo( i, endOfLine( getSelectionIndex( i ).start() ) );
	mergeSelection();
}

void TextDocument::selectToStartOfDoc() {
	selectTo( startOfDoc() );
}

void TextDocument::selectToEndOfDoc() {
	selectTo( endOfDoc() );
}

void TextDocument::selectToPreviousPage( Int64 pageSize ) {
	TextPosition pos = getSelection().start();
	pos.setLine( pos.line() - pageSize );
	selectTo( pos );
}

void TextDocument::selectToNextPage( Int64 pageSize ) {
	TextPosition pos = getSelection().start();
	pos.setLine( pos.line() + pageSize );
	selectTo( pos );
}

void TextDocument::selectAll() {
	setSelection( endOfDoc(), startOfDoc() );
}

void TextDocument::newLine() {
	BoolScopedOp op( mDoingTextInput, true );
	BoolScopedOp op2( mInsertingText, true );
	AtomicBoolScopedOp op3( mRunningTransaction, true );
	mUndoStack.clearRedoStack();
	Time time = mTimer.getElapsedTime();

	for ( int i = (int)mSelection.size() - 1; i >= 0; --i ) {
		TextPosition start = getSelectionIndex( i ).start();
		String indentStr;
		if ( mAutoIndent != AutoIndentConfig::None ) {
			TextPosition indentPos = startOfContent( start );
			if ( indentPos.column() != 0 )
				indentStr = line( start.line() ).getText().substr( 0, indentPos.column() );
		}

		String input( "\n" );
		input.append( indentStr );

		bool isPair = false;
		if ( mAutoIndent == AutoIndentConfig::Smart && start > startOfDoc() &&
			 start < endOfDoc() ) {
			String::StringBaseType curChar = getChar( start );
			String::StringBaseType prevChar = getPrevChar( start );
			for ( const auto& pair : mAutoCloseBracketsPairs ) {
				if ( prevChar == pair.first && curChar == pair.second &&
					 pair.first != pair.second ) {
					isPair = true;
					break;
				}
			}
		}

		if ( mSelection[i].hasSelection() )
			deleteTo( i, 0 );

		if ( isPair ) {
			String extraIndent = input + getIndentString();
			String closingLine = "\n" + indentStr;

			insert( i, getSelectionIndex( i ).start(), extraIndent + closingLine,
					mUndoStack.getUndoStackContainer(), time );
			setSelection( i, positionOffset( getSelectionIndex( i ).start(), extraIndent.size() ) );
		} else {
			setSelection( i, insert( i, getSelectionIndex( i ).start(), input,
									 mUndoStack.getUndoStackContainer(), time ) );
		}
	}
	mLastCursorChangeWasInteresting = true;
}

void TextDocument::newLineAbove() {
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		String input( "\n" );
		TextPosition start = getSelectionIndex( i ).start();
		if ( mAutoIndent != AutoIndentConfig::None ) {
			TextPosition indent = startOfContent( getSelectionIndex( i ).start() );
			if ( indent.column() != 0 )
				input.insert( 0, line( start.line() ).getText().substr( 0, indent.column() ) );
		}
		insert( i, { start.line(), 0 }, input );
		setSelection( i, { start.line(), (Int64)input.size() } );
	}
}

void TextDocument::insertAtStartOfSelectedLines( const String& text, bool skipEmpty,
												 Int64 startFrom, std::size_t cursorIndex ) {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );
	TextPosition prevStart = getSelection().start();
	TextRange range = getSelectionIndex( cursorIndex, true );
	bool swap = prevStart != range.start();
	for ( auto i = range.start().line(); i <= range.end().line(); i++ ) {
		const String& line = this->line( i ).getText();
		if ( ( !skipEmpty || line.length() != 1 ) && startFrom >= 0 &&
			 startFrom <= static_cast<Int64>( line.length() ) ) {
			insert( 0, { i, startFrom }, text );
		}
	}
	setSelection( cursorIndex,
				  TextPosition( range.start().line(), range.start().column() + text.size() ),
				  TextPosition( range.end().line(), range.end().column() + text.size() ), swap );
}

void TextDocument::removeFromStartOfSelectedLines( const String& text, bool skipEmpty,
												   bool removeExtraSpaces, Int64 startFrom ) {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );
	TextPosition prevStart = getSelection().start();
	TextRange range = getSelection( true );
	bool swap = prevStart != range.start();
	Int64 startRemoved = 0;
	Int64 endRemoved = 0;
	String indentSpaces( removeExtraSpaces ? std::string( mIndentWidth, ' ' ) : "" );
	for ( auto i = range.start().line(); i <= range.end().line(); i++ ) {
		const String& line = this->line( i ).getText();
		if ( !skipEmpty || line.length() > 1 ) {
			if ( startFrom < 0 || startFrom > static_cast<Int64>( line.length() ) )
				continue;
			if ( line.substr( startFrom, text.length() ) == text ) {
				remove( 0, { { i, startFrom },
							 { i, static_cast<Int64>( startFrom + text.length() ) } } );
				if ( i == range.start().line() ) {
					startRemoved = text.size();
				} else if ( i == range.end().line() ) {
					endRemoved = text.size();
				}
			} else if ( removeExtraSpaces ) {
				if ( line.size() >= indentSpaces.size() &&
					 line.substr( 0, indentSpaces.size() ) == indentSpaces ) {
					remove( 0, { { i, 0 }, { i, static_cast<Int64>( indentSpaces.length() ) } } );
					if ( i == range.start().line() ) {
						startRemoved = indentSpaces.size();
					} else if ( i == range.end().line() ) {
						endRemoved = indentSpaces.size();
					}
				} else {
					size_t pos = line.find_first_not_of( ' ' );
					if ( pos != String::InvalidPos ) {
						remove( 0, { { i, 0 }, { i, static_cast<Int64>( pos ) } } );
						if ( i == range.start().line() ) {
							startRemoved = pos;
						} else if ( i == range.end().line() ) {
							endRemoved = pos;
						}
					}
				}
			}
		}
	}
	setSelection( TextPosition( range.start().line(), range.start().column() - startRemoved ),
				  TextPosition( range.end().line(), range.end().column() - endRemoved ), swap );
}

void TextDocument::indent() {
	if ( mTabOutEnabled && mSelection.size() == 1 && !hasSelection() &&
		 mTabOutChars.find( getCurrentChar() ) != String::InvalidPos ) {
		moveToNextChar();
		return;
	}

	if ( hasSelection() ) {
		insertAtStartOfSelectedLines( getIndentString(), false );
	} else {
		textInput( getIndentString() );
	}
}

void TextDocument::unindent() {
	removeFromStartOfSelectedLines( getIndentString(), false, true );
}

void TextDocument::moveLinesUp() {
	BoolScopedOp op( mDoingTextInput, true );
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextRange range = getSelectionIndex( i ).normalized();
		bool swap = getSelectionIndex( i ).normalized() != getSelection();
		appendLineIfLastLine( i, range.end().line() );
		if ( range.start().line() > 0 ) {
			auto& text = line( range.start().line() - 1 );
			insert( i, { range.end().line() + 1, 0 }, text.getText() );
			remove( i, { { range.start().line() - 1, 0 }, { range.start().line(), 0 } } );
			setSelection( i, { range.start().line() - 1, range.start().column() },
						  { range.end().line() - 1, range.end().column() }, swap );
		}
	}
}

void TextDocument::moveLinesDown() {
	BoolScopedOp op( mDoingTextInput, true );
	for ( size_t i = 0; i < mSelection.size(); ++i ) {
		TextRange range = getSelectionIndex( i ).normalized();
		bool swap = getSelectionIndex( i ).normalized() != getSelection();
		appendLineIfLastLine( i, range.end().line() + 1 );
		if ( range.end().line() < (Int64)linesCount() - 1 ) {
			auto text = line( range.end().line() + 1 );
			remove( i, { { range.end().line() + 1, 0 }, { range.end().line() + 2, 0 } } );
			insert( i, { range.start().line(), 0 }, text.getText() );
			setSelection( i, { range.start().line() + 1, range.start().column() },
						  { range.end().line() + 1, range.end().column() }, swap );
		}
	}
}

bool TextDocument::hasUndo() const {
	return mUndoStack.hasUndo();
}

bool TextDocument::hasRedo() const {
	return mUndoStack.hasRedo();
}

void TextDocument::appendLineIfLastLine( const size_t& cursorIdx, Int64 line ) {
	if ( line >= (Int64)linesCount() - 1 ) {
		insert( cursorIdx, endOfDoc(), "\n" );
	}
}

String TextDocument::getIndentString() {
	if ( IndentType::IndentSpaces == mIndentType )
		return String( std::string( mIndentWidth, ' ' ) );
	return String( "\t" );
}

const Uint32& TextDocument::getIndentWidth() const {
	return mIndentWidth;
}

void TextDocument::setIndentWidth( const Uint32& tabWidth ) {
	mIndentWidth = tabWidth;
}

void TextDocument::deleteTo( const size_t& cursorIdx, TextPosition position ) {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );
	TextPosition cursorPos = getSelectionIndex( cursorIdx ).normalized().start();
	if ( getSelectionIndex( cursorIdx ).hasSelection() ) {
		remove( cursorIdx, getSelectionIndex( cursorIdx ) );
	} else {
		TextRange range( cursorPos, position );
		remove( cursorIdx, range );
		range = range.normalized();
		cursorPos = range.start();
	}
	setSelection( cursorIdx, cursorPos );
}

void TextDocument::print() const {
	for ( size_t i = 0; i < linesCount(); i++ )
		printf( "%s", getLineTextUtf8( i ).c_str() );
}

TextRange TextDocument::sanitizeRange( const TextRange& range ) const {
	if ( !range.isValid() )
		return range;
	return { sanitizePosition( range.start() ), sanitizePosition( range.end() ) };
}

TextRanges TextDocument::sanitizeRange( const TextRanges& ranges ) const {
	TextRanges sanitizedRanges;
	for ( const auto& range : ranges ) {
		if ( !range.isValid() )
			return sanitizedRanges;
		sanitizedRanges.push_back(
			{ sanitizePosition( range.start() ), sanitizePosition( range.end() ) } );
	}
	return sanitizedRanges;
}

bool TextDocument::isValidPosition( const TextPosition& position ) const {
	return !( position.line() < 0 || position.line() > (Int64)linesCount() - 1 ||
			  position.column() < 0 ||
			  position.column() > (Int64)getLineLength( position.line() ) - 1 );
}

bool TextDocument::isValidRange( const TextRange& range ) const {
	return isValidPosition( range.start() ) && isValidPosition( range.end() );
}

bool TextDocument::getAutoCloseBrackets() const {
	return mAutoCloseBrackets;
}

void TextDocument::setAutoCloseBrackets( bool autoCloseBrackets ) {
	mAutoCloseBrackets = autoCloseBrackets;
}

const std::vector<std::pair<String::StringBaseType, String::StringBaseType>>&
TextDocument::getAutoCloseBracketsPairs() const {
	return mAutoCloseBracketsPairs;
}

void TextDocument::setAutoCloseBracketsPairs(
	const std::vector<std::pair<String::StringBaseType, String::StringBaseType>>&
		autoCloseBracketsPairs ) {
	mAutoCloseBracketsPairs = autoCloseBracketsPairs;
}

bool TextDocument::getTabOutEnabled() const {
	return mTabOutEnabled;
}

void TextDocument::setTabOutEnabled( bool enabled ) {
	mTabOutEnabled = enabled;
}

const String& TextDocument::getTabOutChars() const {
	return mTabOutChars;
}

void TextDocument::setTabOutChars( const String& chars ) {
	mTabOutChars = chars;
}

bool TextDocument::isDirtyOnFileSystem() const {
	return mDirtyOnFileSystem;
}

void TextDocument::setDirtyOnFileSystem( bool dirtyOnFileSystem ) {
	mDirtyOnFileSystem = dirtyOnFileSystem;
	if ( mDirtyOnFileSystem )
		notifyDirtyOnFileSystem();
}

bool TextDocument::isSaving() const {
	return mSaving;
}

TextPosition TextDocument::sanitizePosition( const TextPosition& position ) const {
	auto lineCount = linesCount();
	Int64 line = eeclamp<Int64>( position.line(), 0UL, lineCount ? lineCount - 1 : 0 );
	Int64 col =
		eeclamp<Int64>( position.column(), 0UL, eemax<Int64>( 0, getLineLength( line ) - 1 ) );
	return { line, col };
}

const TextDocument::IndentType& TextDocument::getIndentType() const {
	return mIndentType;
}

void TextDocument::setIndentType( const IndentType& indentType ) {
	mIndentType = indentType;
}

const TextDocument::AutoIndentConfig& TextDocument::getAutoIndent() const {
	return mAutoIndent;
}

void TextDocument::setAutoIndent( const AutoIndentConfig& autoIndent ) {
	mAutoIndent = autoIndent;
}

void TextDocument::undo() {
	setRunningTransaction( true );
	bool stackWasFull = mUndoStack.getMaxStackSize() == mUndoStack.getUndoStackContainer().size();
	mUndoStack.undo();
	setRunningTransaction( false );
	notifyUndoRedo( UndoRedo::Undo );
	if ( stackWasFull )
		setDirtyUntilSave();
}

void TextDocument::redo() {
	setRunningTransaction( true );
	mUndoStack.redo();
	setRunningTransaction( false );
	notifyUndoRedo( UndoRedo::Redo );
}

const SyntaxDefinition& TextDocument::getSyntaxDefinition() const {
	Lock l( mSyntaxDefinitionMutex );
	return mSyntaxDefinition ? *mSyntaxDefinition.get()
							 : SyntaxDefinitionManager::instance()->getPlainDefinition();
}

void TextDocument::setSyntaxDefinition( std::shared_ptr<SyntaxDefinition> definition ) {
	{
		Lock l( mSyntaxDefinitionMutex );
		mSyntaxDefinition = definition;
	}
	notifySyntaxDefinitionChange();
}

void TextDocument::setSyntaxDefinition( const SyntaxDefinition& definition ) {
	if ( mSyntaxDefinition->getLanguageIndex() != definition.getLanguageIndex() ) {
		{
			Lock l( mSyntaxDefinitionMutex );
			mSyntaxDefinition = SyntaxDefinitionManager::instance()->getLanguageDefinition(
				definition.getLanguageIndex() );
		}
		notifySyntaxDefinitionChange();
	}
}

Uint64 TextDocument::getCurrentChangeId() const {
	return mUndoStack.getCurrentChangeId();
}

const std::string& TextDocument::getDefaultFileName() const {
	return mDefaultFileName;
}

void TextDocument::setDefaultFileName( const std::string& defaultFileName ) {
	mFilePath = mDefaultFileName = defaultFileName;
}

const std::string& TextDocument::getFilePath() const {
	return mFilePath;
}

const URI& TextDocument::getURI() const {
	return mFileURI;
}

const FileInfo& TextDocument::getFileInfo() const {
	return mFileRealPath;
}

bool TextDocument::isDirty() const {
	return mCleanChangeId != getCurrentChangeId();
}

void TextDocument::execute( const std::string& command ) {
	auto cmdIt = mCommands.find( command );
	if ( cmdIt != mCommands.end() )
		return cmdIt->second();
	auto builtinIt = getBuiltinCommands().find( command );
	if ( builtinIt != getBuiltinCommands().end() && !isDefaultCommandRemoved( command ) )
		builtinIt->second( this );
}

void TextDocument::execute( const std::string& command, Client* client ) {
	auto cmdRefIt = mRefCommands.find( command );
	if ( cmdRefIt != mRefCommands.end() )
		return cmdRefIt->second( client );
	if ( mSharedRefCommands ) {
		auto sharedCmdIt = mSharedRefCommands->find( command );
		if ( sharedCmdIt != mSharedRefCommands->end() )
			return sharedCmdIt->second( client );
	}
	auto cmdIt = mCommands.find( command );
	if ( cmdIt != mCommands.end() )
		return cmdIt->second();
	auto builtinIt = getBuiltinCommands().find( command );
	if ( builtinIt != getBuiltinCommands().end() && !isDefaultCommandRemoved( command ) )
		builtinIt->second( this );
}

void TextDocument::setCommands( const UnorderedMap<std::string, DocumentCommand>& cmds ) {
	mCommands.insert( cmds.begin(), cmds.end() );
	if ( mRemovedDefaultCommands ) {
		for ( const auto& cmd : cmds )
			mRemovedDefaultCommands->erase( cmd.first );
	}
}

void TextDocument::setCommand( const std::string& command,
							   const TextDocument::DocumentCommand& func ) {
	mCommands[command] = func;
	if ( mRemovedDefaultCommands )
		mRemovedDefaultCommands->erase( command );
}

void TextDocument::setCommand( const std::string& command,
							   const TextDocument::DocumentRefCommand& func ) {
	mRefCommands[command] = func;
}

void TextDocument::setSharedRefCommands(
	std::shared_ptr<const TextDocument::DocumentRefCommands> commands ) {
	mSharedRefCommands = std::move( commands );
}

bool TextDocument::hasCommand( const std::string& command ) {
	return mCommands.find( command ) != mCommands.end() ||
		   mRefCommands.find( command ) != mRefCommands.end() ||
		   ( mSharedRefCommands &&
			 mSharedRefCommands->find( command ) != mSharedRefCommands->end() ) ||
		   ( getBuiltinCommands().find( command ) != getBuiltinCommands().end() &&
			 !isDefaultCommandRemoved( command ) );
}

bool TextDocument::removeCommand( const std::string& command ) {
	if ( mCommands.erase( command ) > 0 ) {
		if ( getBuiltinCommands().find( command ) != getBuiltinCommands().end() ) {
			if ( !mRemovedDefaultCommands )
				mRemovedDefaultCommands = std::make_unique<UnorderedSet<std::string>>();
			mRemovedDefaultCommands->insert( command );
		}
		return true;
	}
	if ( mRefCommands.erase( command ) > 0 )
		return true;
	if ( getBuiltinCommands().find( command ) != getBuiltinCommands().end() &&
		 !isDefaultCommandRemoved( command ) ) {
		if ( !mRemovedDefaultCommands )
			mRemovedDefaultCommands = std::make_unique<UnorderedSet<std::string>>();
		mRemovedDefaultCommands->insert( command );
		return true;
	}
	return false;
}

bool TextDocument::isDefaultCommandRemoved( const std::string& command ) const {
	return mRemovedDefaultCommands && mRemovedDefaultCommands->contains( command );
}

static constexpr auto MAX_CAPTURES = 12;

struct FindTypeResult {
	size_t start{ String::StringType::npos };
	size_t end{ String::StringType::npos };
	std::vector<PatternMatcher::Range> captures{};
};

static FindTypeResult findType( const String& str, const String& findStr,
								const TextDocument::FindReplaceType& type, int colOffset,
								bool caseSensitive ) {
	switch ( type ) {
		case TextDocument::FindReplaceType::RegEx: {
			RegEx words( findStr.toUtf8(),
						 static_cast<RegEx::Options>( RegEx::Options::Utf |
													  ( !caseSensitive ? RegEx::Options::Caseless
																	   : RegEx::Options::None ) ) );
			if ( !words.isValid() )
				return { String::StringType::npos, String::StringType::npos };
			RegEx::Range matches[MAX_CAPTURES];
			if ( words.matches( str, matches ) ) {
				FindTypeResult result{ static_cast<size_t>( matches[0].start ),
									   static_cast<size_t>( matches[0].end ) };
				if ( words.getNumMatches() > 1 ) {
					std::vector<TextPosition> captures;
					captures.reserve( words.getNumMatches() - 1 );
					for ( size_t i = 1; i < words.getNumMatches(); i++ ) {
						result.captures.emplace_back( PatternMatcher::Range{
							colOffset + matches[i].start, colOffset + matches[i].end } );
					}
				}
				return result;
			} else {
				return { String::StringType::npos, String::StringType::npos };
			}
		}
		case TextDocument::FindReplaceType::LuaPattern: {
			LuaPatternStorage words( findStr.toUtf8() );
			PatternMatcher::Range matches[MAX_CAPTURES];
			if ( words.matches( str, matches ) ) {
				FindTypeResult result{ static_cast<size_t>( matches[0].start ),
									   static_cast<size_t>( matches[0].end ) };
				if ( words.getNumMatches() > 1 ) {
					std::vector<TextPosition> captures;
					captures.reserve( words.getNumMatches() - 1 );
					for ( size_t i = 1; i < words.getNumMatches(); i++ ) {
						result.captures.emplace_back( PatternMatcher::Range{
							colOffset + matches[i].start, colOffset + matches[i].end } );
					}
				}
				return result;
			} else {
				return { String::StringType::npos, String::StringType::npos };
			}
		}
		case TextDocument::FindReplaceType::Normal:
		default: {
			size_t res = str.find( findStr );
			return { res, String::InvalidPos == res ? res : res + findStr.size() };
		}
	}
}

static FindTypeResult findLastType( const String& str, const String& findStr,
									const TextDocument::FindReplaceType& type,
									bool caseSensitive ) {
	switch ( type ) {
		case TextDocument::FindReplaceType::RegEx: {
			// TODO: Implement findLastType for RegEx
			RegEx words( findStr.toUtf8(),
						 static_cast<RegEx::Options>( RegEx::Options::Utf |
													  ( !caseSensitive ? RegEx::Options::Caseless
																	   : RegEx::Options::None ) ) );
			if ( !words.isValid() )
				return { String::StringType::npos, String::StringType::npos };
			RegEx::Range matches[MAX_CAPTURES];
			if ( words.matches( str, matches ) ) {
				FindTypeResult result{ static_cast<size_t>( matches[0].start ),
									   static_cast<size_t>( matches[0].end ) };
				if ( words.getNumMatches() > 1 ) {
					std::vector<TextPosition> captures;
					captures.reserve( words.getNumMatches() - 1 );
					for ( size_t i = 1; i < words.getNumMatches(); i++ ) {
						result.captures.emplace_back(
							PatternMatcher::Range{ matches[i].start, matches[i].end } );
					}
				}
				return result;
			} else {
				return { String::StringType::npos, String::StringType::npos };
			}
		}
		case TextDocument::FindReplaceType::LuaPattern: {
			// TODO: Implement findLastType for Lua patterns
			LuaPatternStorage words( findStr.toUtf8() );
			PatternMatcher::Range matches[MAX_CAPTURES];
			if ( words.matches( str, matches ) ) {
				FindTypeResult result{ static_cast<size_t>( matches[0].start ),
									   static_cast<size_t>( matches[0].end ) };
				if ( words.getNumMatches() > 1 ) {
					std::vector<TextPosition> captures;
					captures.reserve( words.getNumMatches() - 1 );
					for ( size_t i = 1; i < words.getNumMatches(); i++ ) {
						result.captures.emplace_back(
							PatternMatcher::Range{ matches[i].start, matches[i].end } );
					}
				}
				return result;
			} else {
				return { String::StringType::npos, String::StringType::npos };
			}
		}
		case TextDocument::FindReplaceType::Normal:
		default: {
			size_t res = str.rfind( findStr );
			return { res, String::InvalidPos == res ? res : res + findStr.size() };
		}
	}
}

TextDocument::SearchResult toSearchResult( TextDocument* doc, const Int64 line,
										   const FindTypeResult& res ) {
	TextDocument::SearchResult ret;
	TextRange pos(
		{ { line, static_cast<Int64>( res.start ) }, { line, static_cast<Int64>( res.end ) } } );
	if ( pos.end().column() == (Int64)doc->line( pos.end().line() ).size() )
		pos.setEnd( doc->positionOffset( pos.end(), 1 ) );
	ret.result = std::move( pos );
	ret.captures.reserve( res.captures.size() );
	for ( const auto& capture : res.captures ) {
		ret.captures.push_back(
			TextRange( TextPosition( line, capture.start ), TextPosition( line, capture.end ) ) );
	}
	return ret;
}

TextDocument::SearchResult TextDocument::findText( String text, TextPosition from,
												   bool caseSensitive, bool wholeWord,
												   FindReplaceType type, TextRange restrictRange ) {
	if ( text.empty() )
		return TextDocument::SearchResult{};
	from = sanitizePosition( from );

	TextPosition to = endOfDoc();
	if ( restrictRange.isValid() ) {
		restrictRange = sanitizeRange( restrictRange.normalized() );
		to = restrictRange.end();
		if ( from < restrictRange.start() || from > restrictRange.end() )
			return TextDocument::SearchResult{};
	}

	bool realCaseSensitive = caseSensitive;
	if ( ( type == FindReplaceType::LuaPattern || type == FindReplaceType::RegEx ) &&
		 caseSensitive == false ) {
		caseSensitive =
			true; // Ignore case insensitive request since this is managed at pattern level
	}

	if ( !caseSensitive )
		text.toLower();

	for ( Int64 i = from.line(); i <= to.line(); i++ ) {
		FindTypeResult col;
		if ( i == from.line() ) {
			col = caseSensitive
					  ? findType( line( i ).getText().substr( from.column(),
															  from.line() == to.line()
																  ? to.column() - from.column()
																  : String::InvalidPos ),
								  text, type, from.column(), realCaseSensitive )
					  : findType( String::toLower( line( i ).getText() )
									  .substr( from.column(), from.line() == to.line()
																  ? to.column() - from.column()
																  : String::InvalidPos ),
								  text, type, from.column(), realCaseSensitive );
			if ( String::StringType::npos != col.start ) {
				col.start += from.column();
				col.end += from.column();
			}
		} else if ( i == to.line() && to != endOfDoc() ) {
			col = caseSensitive
					  ? findType( line( i ).getText().substr( 0, to.column() ), text, type, 0,
								  realCaseSensitive )
					  : findType( String::toLower( line( i ).getText() ).substr( 0, to.column() ),
								  text, type, 0, realCaseSensitive );
		} else {
			col = caseSensitive ? findType( line( i ).getText(), text, type, 0, realCaseSensitive )
								: findType( String::toLower( line( i ).getText() ), text, type, 0,
											realCaseSensitive );
		}
		if ( String::StringType::npos != col.start &&
			 ( !wholeWord || String::isWholeWord( line( i ).getText(), text, col.start ) ) ) {
			return toSearchResult( this, i, col );
		}
	}
	return TextDocument::SearchResult{};
}

TextDocument::SearchResult TextDocument::findTextLast( String text, TextPosition from,
													   bool caseSensitive, bool wholeWord,
													   FindReplaceType type,
													   TextRange restrictRange ) {
	if ( text.empty() )
		return TextDocument::SearchResult{};
	from = sanitizePosition( from );

	TextPosition to = startOfDoc();
	if ( restrictRange.isValid() ) {
		restrictRange = sanitizeRange( restrictRange.normalized() );
		to = restrictRange.start();
		if ( from < restrictRange.start() || from > restrictRange.end() )
			return TextDocument::SearchResult{};
	}

	bool realCaseSensitive = caseSensitive;
	if ( ( type == FindReplaceType::LuaPattern || type == FindReplaceType::RegEx ) &&
		 caseSensitive == false ) {
		caseSensitive =
			true; // Ignore case insensitive request since this is managed at pattern level
	}

	if ( !caseSensitive )
		text.toLower();

	for ( Int64 i = from.line(); i >= to.line(); i-- ) {
		FindTypeResult res;
		if ( i == from.line() ) {
			res = caseSensitive
					  ? findLastType( line( i ).getText().substr(
										  from.line() == to.line() ? to.column() : 0,
										  from.line() == to.line() ? ( from.column() - to.column() )
																   : from.column() ),
									  text, type, realCaseSensitive )
					  : findLastType( String::toLower( line( i ).getText().substr(
										  from.line() == to.line() ? to.column() : 0,
										  from.line() == to.line() ? ( from.column() - to.column() )
																   : from.column() ) ),
									  text, type, realCaseSensitive );
		} else if ( i == to.line() ) {
			res = caseSensitive
					  ? findLastType( line( i ).getText().substr( to.column() ), text, type,
									  realCaseSensitive )
					  : findLastType( String::toLower( line( i ).getText().substr( to.column() ) ),
									  text, type, realCaseSensitive );
			if ( String::StringType::npos != res.start ) {
				res.start += to.column();
				res.end += to.column();
			}
		} else {
			res = caseSensitive ? findLastType( line( i ).getText(), text, type, realCaseSensitive )
								: findLastType( String::toLower( line( i ).getText() ), text, type,
												realCaseSensitive );
		}
		if ( String::StringType::npos != res.start &&
			 ( !wholeWord || String::isWholeWord( line( i ).getText(), text, res.start ) ) ) {
			return toSearchResult( this, i, res );
		}
	}
	return TextDocument::SearchResult{};
}

TextDocument::SearchResult TextDocument::find( const String& text, TextPosition from,
											   bool caseSensitive, bool wholeWord,
											   FindReplaceType type, TextRange restrictRange ) {
	std::vector<String> textLines = type == FindReplaceType::Normal ? text.split( '\n', true, true )
																	: std::vector<String>{ text };

	if ( textLines.empty() || textLines.size() > linesCount() )
		return {};

	from = sanitizePosition( from );

	TextPosition to = endOfDoc();
	if ( restrictRange.isValid() ) {
		restrictRange = sanitizeRange( restrictRange.normalized() );
		to = restrictRange.end();
		if ( from < restrictRange.start() || from >= restrictRange.end() )
			return {};
	}

	if ( from == to )
		return {};

	if ( textLines.size() == 1 )
		return findText( text, from, caseSensitive, wholeWord, type, restrictRange );

	auto range = findText( textLines[0], from, caseSensitive, false, type, restrictRange );

	if ( !range.isValid() )
		return {};

	TextPosition initPos( range.result.end().line(), 0 );

	for ( size_t i = 1; i < textLines.size() - 1; i++ ) {
		if ( initPos < from || initPos > to )
			return find( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );

		String currentLine( getLineText( initPos.line() ) );

		if ( TextPosition( initPos.line(), (Int64)currentLine.size() - 1 ) > to )
			return find( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );

		if ( !caseSensitive ) {
			currentLine.toLower();
			textLines[i].toLower();
		}

		if ( currentLine == textLines[i] ) {
			initPos = TextPosition( initPos.line() + 1, 0 );

			if ( initPos >= restrictRange.end() )
				return {};
		} else {
			return find( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );
		}
	}

	if ( initPos < from || initPos > to )
		return find( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );

	const auto lastLine = getLineText( initPos.line() );
	const String& curSearch = textLines[textLines.size() - 1];

	if ( TextPosition( initPos.line(), (Int64)curSearch.size() - 1 ) > to )
		return find( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );

	if ( lastLine.size() < curSearch.size() )
		return find( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );

	if ( ( caseSensitive && String::startsWith( lastLine, curSearch ) ) ||
		 ( !caseSensitive &&
		   String::startsWith( String( lastLine ).toLower(), String( curSearch ).toLower() ) ) ) {
		TextRange foundRange( range.result.start(),
							  TextPosition( initPos.line(), curSearch.size() ) );
		if ( foundRange.end().column() == (Int64)getLineLength( foundRange.end().line() ) )
			foundRange.setEnd( positionOffset( foundRange.end(), 1 ) );
		range.result = foundRange;
		return range;
	} else {
		return find( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );
	}

	return {};
}

TextDocument::SearchResult TextDocument::findLast( const String& text, TextPosition from,
												   bool caseSensitive, bool wholeWord,
												   FindReplaceType type, TextRange restrictRange ) {
	std::vector<String> textLines = text.split( '\n', true, true );

	if ( textLines.empty() || textLines.size() > linesCount() )
		return {};

	from = sanitizePosition( from );

	TextPosition to = startOfDoc();
	if ( restrictRange.isValid() ) {
		restrictRange = sanitizeRange( restrictRange.normalized() );
		to = restrictRange.start();
		if ( from < restrictRange.start() || from > restrictRange.end() )
			return {};
	}

	if ( from == to )
		return {};

	if ( textLines.size() == 1 )
		return findTextLast( text, from, caseSensitive, wholeWord, type, restrictRange );

	auto range = findTextLast( textLines[0], from, caseSensitive, false, type, restrictRange );

	if ( !range.isValid() )
		return {};

	TextPosition initPos( range.result.end().line(), 0 );

	for ( size_t i = 1; i < textLines.size() - 1; i++ ) {
		if ( initPos < from || initPos > to )
			return findLast( text, range.result.end(), caseSensitive, wholeWord, type,
							 restrictRange );

		String currentLine( mLines[initPos.line()].getText() );

		if ( TextPosition( initPos.line(), (Int64)currentLine.size() - 1 ) > to )
			return findLast( text, range.result.end(), caseSensitive, wholeWord, type,
							 restrictRange );

		if ( !caseSensitive ) {
			currentLine.toLower();
			textLines[i].toLower();
		}

		if ( currentLine == textLines[i] ) {
			initPos = TextPosition( i + 1, 0 );
		} else {
			return findLast( text, range.result.end(), caseSensitive, wholeWord, type,
							 restrictRange );
		}
	}

	if ( initPos < from || initPos > to )
		return findLast( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );

	const auto lastLine = getLineText( initPos.line() );
	const String& curSearch = textLines[textLines.size() - 1];

	if ( TextPosition( initPos.line(), (Int64)curSearch.size() - 1 ) > to )
		return findLast( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );

	if ( lastLine.size() < curSearch.size() )
		return findLast( text, range.result.end(), caseSensitive, wholeWord, type, restrictRange );

	if ( ( caseSensitive && String::startsWith( lastLine, curSearch ) ) ||
		 ( !caseSensitive &&
		   String::startsWith( String( lastLine ).toLower(), String( curSearch ).toLower() ) ) ) {
		return range;
	}

	return {};
}

void TextDocument::stopActiveFindAll() {
	Lock l( mStopFlagsMutex );
	for ( const auto& stopFlag : mStopFlags )
		stopFlag.second->store( true, std::memory_order_relaxed );
}

bool TextDocument::isDoingTextInput() const {
	return mDoingTextInput;
}

bool TextDocument::isInsertingText() const {
	return mInsertingText;
}

TextDocument::SearchResults TextDocument::findAll( const String& text, bool caseSensitive,
												   bool wholeWord, FindReplaceType type,
												   TextRange restrictRange, size_t maxResults ) {
	SearchResults all;
	TextDocument::SearchResult found;
	TextPosition from = startOfDoc();
	auto stopFlagUP = std::make_unique<std::atomic_bool>( false );
	std::atomic_bool* stopFlag = stopFlagUP.get();
	{
		Lock l( mStopFlagsMutex );
		mStopFlags.insert( { stopFlag, std::move( stopFlagUP ) } );
	}

	if ( restrictRange.isValid() )
		from = restrictRange.normalized().start();
	do {
		found = find( text, from, caseSensitive, wholeWord, type, restrictRange );
		if ( found.isValid() ) {
			if ( !all.empty() && all.back().operator==( found ) )
				break;
			from = found.result.end();
			all.push_back( found );
			if ( ( maxResults != 0 && all.size() >= maxResults ) ||
				 stopFlag->load( std::memory_order_relaxed ) )
				break;
		}
	} while ( found.isValid() );
	if ( !all.empty() )
		all.setSorted();

	{
		Lock l( mStopFlagsMutex );
		mStopFlags.erase( stopFlag );
	}
	return all;
}

int TextDocument::replaceAll( const String& text, const String& replace, const bool& caseSensitive,
							  const bool& wholeWord, FindReplaceType type,
							  TextRange restrictRange ) {
	if ( text.empty() )
		return 0;
	bool wasRunningTransaction = isRunningTransaction();
	if ( !wasRunningTransaction )
		setRunningTransaction( true );
	int count = 0;
	TextDocument::SearchResult found;
	TextPosition startedPosition = getSelection().start();
	TextPosition from = startOfDoc();
	if ( restrictRange.isValid() )
		from = restrictRange.normalized().start();

	size_t numCaptures = 0;
	PatternMatcher::Range matchList[MAX_CAPTURES];

	if ( type == FindReplaceType::LuaPattern || type == FindReplaceType::RegEx ) {
		std::string replaceUtf8( replace.toUtf8() );
		LuaPattern ptrn( "$%d+"sv );
		while ( numCaptures < MAX_CAPTURES &&
				ptrn.matches( replaceUtf8, &matchList[numCaptures],
							  numCaptures > 0 ? matchList[numCaptures - 1].end : 0 ) ) {
			numCaptures++;
		}
	}

	do {
		found = find( text, from, caseSensitive, wholeWord, type, restrictRange );
		if ( found.isValid() ) {
			if ( numCaptures && numCaptures <= found.captures.size() ) {
				String finalReplace( replace );
				std::string l( getLineTextUtf8( found.captures[0].start().line() ) );
				for ( size_t i = 0; i < numCaptures; i++ ) {
					String matchSubStr( replace.substr(
						matchList[i].start, matchList[i].end - matchList[i].start ) ); // $1 $2 ...
					std::string matchNum( matchSubStr.substr( 1 ) );				   // 1 2 ...
					int num;
					if ( String::fromString( num, matchNum ) && num > 0 &&
						 num - 1 < static_cast<int>( found.captures.size() ) ) {
						auto start = found.captures[num - 1].start().column();
						auto end = found.captures[num - 1].end().column();
						finalReplace.replaceAll(
							matchSubStr, String::fromUtf8( l.substr( start, end - start ) ) );
					}
				}
				setSelection( found.result );
				from = replaceSelection( finalReplace );
			} else {
				setSelection( found.result );
				from = replaceSelection( replace );
			}
			count++;
		}
	} while ( found.isValid() && endOfDoc() != found.result.end() );
	if ( !wasRunningTransaction )
		setRunningTransaction( false );
	setSelection( startedPosition );
	return count;
}

TextPosition TextDocument::replaceSelection( const String& replace ) {
	return replaceSelection( 0, replace );
}

TextPosition TextDocument::replaceSelection( const size_t& cursorIdx, const String& replace ) {
	eeASSERT( cursorIdx < mSelection.size() );
	if ( getSelectionIndex( cursorIdx ).hasSelection() ) {
		deleteTo( cursorIdx, 0 );
		setSelection( cursorIdx,
					  insert( cursorIdx, getSelectionIndex( cursorIdx ).start(), replace ) );
	}
	return getSelectionIndex( cursorIdx ).normalized().end();
}

void TextDocument::cursorUndo() {
	if ( mSelection.size() <= 1 )
		return;
	mSelection.erase( mSelection.begin() + mLastSelection );
	mLastSelection = mSelection.size() - 1;
	notifySelectionChanged();
	notifyCursorChanged();
}

void TextDocument::selectAllMatches() {
	if ( !hasSelection() )
		return;
	auto sel = getSelection();
	auto ranges = findAll( getSelectedText(), true, false );
	for ( const auto& range : ranges ) {
		if ( sel == range.result || sel.normalized() == range.result )
			continue;
		addSelection( range.result.reversed() );
	}
}

TextPosition TextDocument::replace( String search, const String& replace, TextPosition from,
									const bool& caseSensitive, const bool& wholeWord,
									FindReplaceType type, TextRange restrictRange ) {
	auto found( findText( search, from, caseSensitive, wholeWord, type, restrictRange ) );
	size_t numCaptures = 0;
	PatternMatcher::Range matchList[MAX_CAPTURES];

	if ( type == FindReplaceType::LuaPattern || type == FindReplaceType::RegEx ) {
		std::string replaceUtf8( replace.toUtf8() );
		LuaPattern ptrn( "$%d+"sv );
		while ( numCaptures < MAX_CAPTURES &&
				ptrn.matches( replaceUtf8, &matchList[numCaptures],
							  numCaptures > 0 ? matchList[numCaptures - 1].end : 0 ) ) {
			numCaptures++;
		}
	}

	if ( found.isValid() ) {
		if ( numCaptures && numCaptures == found.captures.size() ) {
			String finalReplace( replace );
			std::string l( getLineTextUtf8( found.captures[0].start().line() ) );
			for ( size_t i = 0; i < numCaptures; i++ ) {
				String matchSubStr( replace.substr(
					matchList[i].start, matchList[i].end - matchList[i].start ) ); // $1 $2 ...
				std::string matchNum( matchSubStr.substr( 1 ) );				   // 1 2 ...
				int num;
				if ( String::fromString( num, matchNum ) && num > 0 &&
					 num - 1 < static_cast<int>( found.captures.size() ) ) {
					auto start =
						restrictRange.start().column() + found.captures[num - 1].start().column();
					auto end =
						restrictRange.start().column() + found.captures[num - 1].end().column();
					if ( start < static_cast<Int64>( l.size() ) &&
						 end < static_cast<Int64>( l.size() ) ) {
						finalReplace.replaceAll(
							matchSubStr, String::fromUtf8( l.substr( start, end - start ) ) );
					}
				}
			}
			setSelection( found.result );
			replaceSelection( finalReplace );
		} else {
			setSelection( found.result );
			replaceSelection( replace );
		}
		return found.result.end();
	}
	return TextPosition();
}

const Uint32& TextDocument::getPageSize() const {
	return mPageSize;
}

void TextDocument::setPageSize( const Uint32& pageSize ) {
	mPageSize = pageSize;
}

void TextDocument::cleanChangeId() {
	mCleanChangeId = getCurrentChangeId();
}

void TextDocument::resetUndoRedo() {
	mUndoStack.clear();
	cleanChangeId();
	notifyCursorChanged();
	notifySelectionChanged();
}

TextFormat::Encoding TextDocument::getEncoding() const {
	return mEncoding;
}

void TextDocument::setEncoding( TextFormat::Encoding encoding ) {
	mEncoding = encoding;
}

const FoldRangeService& TextDocument::getFoldRangeService() const {
	return mFoldRangeService;
}

FoldRangeService& TextDocument::getFoldRangeService() {
	return mFoldRangeService;
}

std::vector<TextDocumentLine> TextDocument::getLines() const {
	return mLines;
}

void TextDocument::setLines( std::vector<TextDocumentLine>&& lines ) {
	mLines = std::move( lines );
	mModificationId++;
}

std::string TextDocument::serializeUndoRedo( bool inverted ) {
	return mUndoStack.toJSON( inverted );
}

void TextDocument::unserializeUndoRedo( const std::string& jsonString ) {
	return mUndoStack.fromJSON( jsonString );
}

void TextDocument::changeFilePath( const std::string& filePath ) {
	changeFilePath( filePath, true );
}

void TextDocument::setDirtyUntilSave() {
	mCleanChangeId = std::numeric_limits<Uint64>::max();
	notifySelectionChanged();
}

static size_t guessFileSize( const TextDocument* doc ) {
	Int64 maxLines = std::min( (Int64)401, (Int64)doc->linesCount() );
	Int64 totalSize = 0;
	for ( Int64 i = 0; i < maxLines; i++ )
		totalSize += doc->getLineLength( i );
	return totalSize;
}

bool TextDocument::isHuge() const {
	return linesCount() > 50000 || guessFileSize( this ) > EE_1MB * 10;
}

void TextDocument::changeFilePath( const std::string& filePath, bool notify ) {
	mFilePath = filePath;
	mFileURI = URI( "file://" + mFilePath );
	mFileRealPath = FileInfo::isLink( mFilePath ) ? FileInfo( FileInfo( mFilePath ).linksTo() )
												  : FileInfo( mFilePath );
	if ( notify )
		notifyDocumentMoved();
}

static inline void changeDepth( SyntaxHighlighter* highlighter, int& depth, const TextPosition& pos,
								int dir ) {
	if ( highlighter ) {
		auto type = highlighter->getTokenTypeAt( pos );
		if ( type != "comment"_sst && type != "string"_sst )
			depth += dir;
	} else {
		depth += dir;
	}
}

TextPosition TextDocument::getMatchingBracket( TextPosition sp,
											   const String::StringBaseType& openBracket,
											   const String::StringBaseType& closeBracket,
											   MatchDirection dir, bool allowDepth, Time timeout ) {
	SyntaxHighlighter* highlighter = getHighlighter();
	int depth = 0;
	Clock c;
	while ( sp.isValid() && ( timeout == Time::Zero || c.getElapsedTime() < timeout ) ) {
		auto byte = getCharFromUnsanitizedPosition( sp );
		if ( byte == openBracket ) {
			changeDepth( highlighter, depth, sp, 1 );
			if ( depth == 0 )
				return sp;
			if ( !allowDepth && depth > 1 )
				return {};
		} else if ( byte == closeBracket ) {
			changeDepth( highlighter, depth, sp, -1 );
			if ( depth == 0 )
				return sp;
			if ( !allowDepth && depth > 1 )
				return {};
		}

		auto prevPos = sp;
		sp = positionOffset( sp, dir == MatchDirection::Forward ? 1 : -1, false );
		if ( sp == prevPos )
			return {};
	}
	return {};
}

TextRange TextDocument::getMatchingBracket( TextPosition start, const String& openBracket,
											const String& closeBracket, MatchDirection dir,
											bool matchingXMLTags ) {
	if ( !start.isValid() )
		return {};
	SyntaxHighlighter* highlighter = getHighlighter();
	if ( dir == MatchDirection::Forward ) {
		{
			TextPosition end( positionOffset( start, openBracket.size() ) );
			// Skip the open string if the start position is from there. Always start with depth 1
			if ( end.isValid() ) {
				String text = getText( { start, end } );
				if ( text == openBracket )
					start = end;
			}
		}

		// Ensure there's a close bracket
		auto foundClose = find( closeBracket, start );
		if ( !foundClose.isValid() )
			return {}; // Not found, exit

		TextRange foundOpen = { start, start };
		int depth = 1;

		do {
			// Find all the open brackets between the first open bracket and the first close bracket
			do {
				if ( matchingXMLTags ) {
					// Ignore closed XML tags
					do {
						foundOpen = find( openBracket, start, true, false,
										  TextDocument::FindReplaceType::Normal,
										  { start, foundClose.result.start() } )
										.result;

						if ( foundOpen.isValid() ) {
							TextPosition closePosition =
								getMatchingBracket( foundOpen.start(), openBracket[0], '>',
													MatchDirection::Forward, false );
							if ( closePosition.isValid() ) {
								if ( getChar( positionOffset( closePosition, -1 ) ) != '/' ) {
									break;
								} else {
									start = closePosition;
								}
							} else {
								break;
							}
						}
					} while ( foundOpen.isValid() );
				} else {
					foundOpen = find( openBracket, start, true, false,
									  TextDocument::FindReplaceType::Normal,
									  { start, foundClose.result.start() } )
									.result;
				}

				if ( foundOpen.isValid() ) {
					start = foundOpen.end();
					changeDepth( highlighter, depth, start, 1 );
				} else {
					start = foundClose.result.end();
					changeDepth( highlighter, depth, start, -1 );
				}
			} while ( foundOpen.isValid() );

			if ( depth > 0 ) {
				// Find the next close bracket from the last close bracket
				foundClose = find( closeBracket, start );
				if ( !foundClose.isValid() )
					break;
			}
		} while ( depth > 0 );

		return foundClose.result;
	} else {
		{
			TextPosition end( positionOffset( start, -closeBracket.size() ) );
			// Skip the close string if the start position is from there. Always start with depth 1
			if ( end.isValid() ) {
				String text = getText( { end, start } );
				if ( text == closeBracket )
					start = end;
			}
		}

		// Ensure there's an open bracket
		TextRange foundOpen;
		if ( matchingXMLTags ) {
			do {
				foundOpen = findLast( openBracket, start ).result;
				if ( foundOpen.isValid() ) {
					TextPosition closePosition =
						getMatchingBracket( foundOpen.normalized().start(), openBracket[0], '>',
											MatchDirection::Forward, false );
					if ( closePosition.isValid() ) {
						if ( getChar( positionOffset( closePosition, -1 ) ) != '/' ) {
							break;
						} else {
							start = foundOpen.normalized().start();
						}
					} else {
						break;
					}
				}
			} while ( foundOpen.isValid() );
		} else {
			foundOpen = findLast( openBracket, start ).result;
		}
		if ( !foundOpen.isValid() )
			return {}; // Not found, exit

		TextRange foundClose = { start, start };
		int depth = 1;

		do {
			// Find all the close brackets between the first close bracket and the first open
			// bracket
			TextRange lastFoundClose;
			do {
				lastFoundClose = foundClose;
				foundClose =
					findLast( closeBracket, start, true, false,
							  TextDocument::FindReplaceType::Normal, { start, foundOpen.start() } )
						.result;
				if ( foundClose.isValid() ) {
					start = foundClose.start();
					changeDepth( highlighter, depth, start, 1 );
				} else {
					start = foundOpen.start();
					changeDepth( highlighter, depth, start, -1 );
				}
			} while ( foundClose.isValid() && lastFoundClose != foundClose );

			if ( depth > 0 ) {
				// Find the next open bracket from the last open bracket
				auto prevFoundOpen = foundOpen;
				if ( matchingXMLTags ) {
					do {
						foundOpen = findLast( openBracket, start ).result;
						if ( foundOpen.isValid() ) {
							TextPosition closePosition =
								getMatchingBracket( foundOpen.normalized().start(), openBracket[0],
													'>', MatchDirection::Forward, false );
							if ( closePosition.isValid() ) {
								if ( getChar( positionOffset( closePosition, -1 ) ) != '/' ) {
									break;
								} else {
									start = foundOpen.normalized().start();
								}
							} else {
								break;
							}
						}
					} while ( foundOpen.isValid() );
				} else {
					foundOpen = findLast( openBracket, start ).result;
				}

				if ( !foundOpen.isValid() || prevFoundOpen == foundOpen )
					break;
			}
		} while ( depth > 0 );

		return foundOpen;
	}
}

SyntaxHighlighter* TextDocument::getHighlighter() const {
	return mHighlighter.get();
}

const String& TextDocument::getNonWordChars() const {
	return mNonWordChars;
}

void TextDocument::toggleLineComments() {
	std::string comment = mSyntaxDefinition ? mSyntaxDefinition->getComment() : "";
	if ( comment.empty() )
		return;
	const std::string commentText = comment + " ";
	Int64 commentLength = static_cast<Int64>( commentText.size() );

	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );

	for ( size_t cursorIdx = 0; cursorIdx < mSelection.size(); cursorIdx++ ) {
		TextRange selection = getSelectionIndex( cursorIdx, true );
		bool uncomment = false;

		std::size_t startSpaces = std::string::npos;
		for ( Int64 i = selection.start().line(); i <= selection.end().line(); i++ ) {
			const auto text = getLineText( i );
			auto firstNonSpace = text.find_first_not_of( " \t\n" );
			if ( firstNonSpace != std::string::npos && text[firstNonSpace] != '\n' ) {
				startSpaces = eemin( startSpaces, firstNonSpace );
				if ( text.find( commentText, firstNonSpace ) != std::string::npos ) {
					uncomment = true;
					break;
				}
			}
		}

		if ( startSpaces == std::string::npos )
			startSpaces = 0;

		if ( uncomment ) {
			TextPosition prevStart = getSelectionIndex( cursorIdx ).start();
			TextRange range = getSelectionIndex( cursorIdx, true );
			bool swap = prevStart != range.start();
			for ( Int64 lineIdx = selection.start().line(); lineIdx <= selection.end().line();
				  lineIdx++ ) {
				const auto text = getLineText( lineIdx );
				auto pos = text.find( commentText, startSpaces );
				if ( pos != std::string::npos ) {
					remove( cursorIdx, { { lineIdx, static_cast<Int64>( pos ) },
										 { lineIdx, static_cast<Int64>( pos + commentLength ) } } );
				}
			}
			setSelection(
				cursorIdx,
				TextPosition( range.start().line(), range.start().column() - commentLength ),
				TextPosition( range.end().line(), range.end().column() - commentLength ), swap );
		} else {
			insertAtStartOfSelectedLines( commentText, true, startSpaces, cursorIdx );
		}
	}
}

void TextDocument::toggleBlockComments() {
	const auto& blockComment =
		mSyntaxDefinition ? mSyntaxDefinition->getBlockComment() : SyntaxDefinition::BlockComment{};
	if ( blockComment.open.empty() || blockComment.close.empty() )
		return;

	bool wasRunningTransaction = isRunningTransaction();
	if ( !wasRunningTransaction )
		setRunningTransaction( true );
	BoolScopedOp op( mDoingTextInput, true );

	const String openStr = blockComment.open;
	const String closeStr = blockComment.close;
	const Int64 openLen = static_cast<Int64>( openStr.length() );
	const Int64 closeLen = static_cast<Int64>( closeStr.length() );
	const String openStrPadded = openStr + " ";
	const String closeStrPadded = " " + closeStr;
	const Int64 openLenPadded = static_cast<Int64>( openStrPadded.length() );
	const Int64 closeLenPadded = static_cast<Int64>( closeStrPadded.length() );

	auto sel = mSelection;
	sel.sort();

	// Process selections in reverse order to avoid coordinate invalidation from previous
	// modifications
	for ( Int64 i = mSelection.size() - 1; i >= 0; --i ) {
		TextRange oriRange = getSelectionIndex( i );
		TextRange range = getSelectionIndex( i, true );
		bool needsSwap = oriRange != range;
		bool sameLine = range.start().line() == range.end().line();

		if ( !range.hasSelection() ) {
			setSelection( i, insert( i, range.start(), openStrPadded + closeStrPadded ) );
			setSelection( i, positionOffset( getSelectionIndex( i ).start(), -closeLenPadded ) );
			continue;
		}

		// Find open
		TextPosition openStart = range.start();
		while ( openStart < range.end() &&
				( getChar( openStart ) == ' ' || getChar( openStart ) == '\t' ) ) {
			openStart = nextChar( openStart );
		}
		bool openFound = openStart < range.end();
		bool openPadded = false;
		TextRange openRange;
		if ( openFound ) {
			if ( positionOffset( openStart, openLenPadded ) <= range.end() &&
				 getText( { openStart, positionOffset( openStart, openLenPadded ) } ) ==
					 openStrPadded ) {
				openPadded = true;
				openRange = { openStart, positionOffset( openStart, openLenPadded ) };
			} else if ( positionOffset( openStart, openLen ) <= range.end() &&
						getText( { openStart, positionOffset( openStart, openLen ) } ) ==
							openStr ) {
				openPadded = false;
				openRange = { openStart, positionOffset( openStart, openLen ) };
			} else {
				openFound = false;
			}
		}

		// Find close
		TextPosition closeEnd = range.end();
		while ( closeEnd > range.start() &&
				( getPrevChar( closeEnd ) == ' ' || getPrevChar( closeEnd ) == '\t' ) ) {
			closeEnd = previousChar( closeEnd );
		}
		bool closeFound = closeEnd > range.start();
		TextRange closeRange;
		bool closePadded = false;
		if ( closeFound ) {
			TextPosition closeStart = positionOffset( closeEnd, -closeLen );
			if ( closeStart >= range.start() && getText( { closeStart, closeEnd } ) == closeStr ) {
				TextPosition padPos = positionOffset( closeStart, -1 );
				if ( padPos >= range.start() && getChar( padPos ) == ' ' ) {
					closeRange = { padPos, closeEnd };
					closePadded = true;
				} else {
					closeRange = { closeStart, closeEnd };
				}
			} else {
				closeFound = false;
			}
		}

		// If both found and valid
		if ( openFound && closeFound && openRange.end() <= closeRange.start() ) {
			TextPosition closePos{ closeRange.start() };
			// Calculate the close position before removing the text (otherwise positionOffset won't
			// work)
			if ( sameLine ) {
				const Int64 openLenActual = openPadded ? openLenPadded : openLen;
				const Int64 closeLenActual = closePadded ? closeLenPadded : closeLen;
				closePos = positionOffset( closeRange.end(), -( closeLenActual + openLenActual ) );
			}
			// Uncomment
			remove( i, closeRange );
			remove( i, openRange );
			setSelection( i, needsSwap ? closePos : range.start(),
						  needsSwap ? range.start() : closePos );
			continue;
		}

		// Else add
		auto start = positionOffset( insert( i, range.start(), openStrPadded ), -openLenPadded );
		insert( i, sameLine ? positionOffset( range.end(), openLenPadded ) : range.end(),
				closeStrPadded );
		auto end = positionOffset( range.end(), closeLenPadded + ( sameLine ? openLenPadded : 0 ) );
		setSelection( i, needsSwap ? end : start, needsSwap ? start : end );
	}

	if ( !wasRunningTransaction )
		setRunningTransaction( false );
}

void TextDocument::setNonWordChars( const String& nonWordChars ) {
	mNonWordChars = nonWordChars;
}

void TextDocument::notifyTextChanged( const DocumentContentChange& change, const String* removed ) {
	Lock l( mClientsMutex );
	// Set under the clients lock, which serializes notifications. A client can edit the document
	// from its callback: restore the outer edit's removed text once that nested one returns.
	const String* outerRemoved = mNotifiedRemovedText;
	mNotifiedRemovedText = removed;
	for ( auto& client : mClients ) {
		client->onDocumentTextChanged( change );
	}
	mNotifiedRemovedText = outerRemoved;
}

const String& TextDocument::getNotifiedRemovedText() const {
	static const String empty;
	return mNotifiedRemovedText ? *mNotifiedRemovedText : empty;
}

void TextDocument::notifyCursorChanged( TextPosition selection ) {
	if ( !selection.isValid() )
		selection = getSelection().start();
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentCursorChange( selection );
	}
}

void TextDocument::notifyInterestingCursorChange( TextPosition selection ) {
	if ( !selection.isValid() )
		selection = getSelection().start();
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentInterestingCursorChange( selection );
	}
}

void TextDocument::notifyFoldRegionsUpdated( size_t oldCount, size_t newCount ) {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onFoldRegionsUpdated( oldCount, newCount );
	}
}

void TextDocument::notifySelectionChanged( TextRange selection ) {
	if ( !selection.isValid() )
		selection = getSelection();
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentSelectionChange( selection );
	}
}

void TextDocument::notifyDocumentLoaded() {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentLoaded( this );
	}
}

void TextDocument::notifyDocumentReloaded() {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentReloaded( this );
	}
}

void TextDocument::notifyDocumentReset() {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentReset( this );
	}
}

void TextDocument::notifyDocumentSaved() {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentSaved( this );
	}
}

void TextDocument::notifyDocumentClosed() {
	SmallVector<Client*> clientsCopy;
	{
		Lock l( mClientsMutex );
		for ( auto& client : mClients )
			clientsCopy.push_back( client );
	}
	for ( auto& client : clientsCopy ) {
		client->onDocumentClosed( this );
	}
}

void TextDocument::notifyLineCountChanged( const size_t& lastCount, const size_t& newCount ) {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentLineCountChange( lastCount, newCount );
	}
}

void TextDocument::notifyLineChanged( const Int64& lineIndex ) {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentLineChanged( lineIndex );
	}
}

void TextDocument::notifyLinesChanged( const Int64& firstLine, const Int64& lastLine ) {
	Lock l( mClientsMutex );
	for ( Int64 lineIndex = firstLine; lineIndex <= lastLine; ++lineIndex ) {
		for ( auto& client : mClients )
			client->onDocumentLineChanged( lineIndex );
	}
}

void TextDocument::notifyUndoRedo( const TextDocument::UndoRedo& eventType ) {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentUndoRedo( eventType );
	}
}

void TextDocument::notifyDirtyOnFileSystem() {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentDirtyOnFileSystem( this );
	}
}

void TextDocument::notifyDocumentMoved() {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentMoved( this );
	}
}

void TextDocument::notifySyntaxDefinitionChange() {
	if ( !mSyntaxDefinition )
		return;
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentSyntaxDefinitionChange( *mSyntaxDefinition.get() );
	}
}

void TextDocument::notifyDocumentLineMove( const Int64& fromLine, const Int64& toLine,
										   const Int64& numLines ) {
	Lock l( mClientsMutex );
	for ( auto& client : mClients ) {
		client->onDocumentLineMove( fromLine, toLine, numLines );
	}
}

void TextDocument::escape() {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );

	if ( hasSelection() ) {
		for ( size_t i = 0; i < mSelection.size(); ++i ) {
			if ( !mSelection[i].hasSelection() )
				continue;
			String escapedSelectedText( String::escape( getText( mSelection[i] ) ) );
			deleteTo( i, 0 );
			setSelection( i, insert( i, getSelectionIndex( i ).start(), escapedSelectedText ) );
		}
	} else {
		auto prevSels = getSelections();

		resetSelection();

		size_t lineCount = linesCount();
		for ( size_t i = 0; i < lineCount; i++ ) {
			Int64 lineIdx = static_cast<Int64>( i );
			String newText( String::escape( getLineTextWithoutNewLine( i ) ) );
			setSelection( 0, { { lineIdx, 0 }, { lineIdx, (Int64)line( i ).size() - 1 } } );
			deleteTo( 0, 0 );
			setSelection( 0, insert( 0, getSelectionIndex( 0 ).start(), newText ) );
		}

		setSelection( prevSels );
	}
}

void TextDocument::unescape() {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );

	if ( hasSelection() ) {
		for ( size_t i = 0; i < mSelection.size(); ++i ) {
			if ( !mSelection[i].hasSelection() )
				continue;
			String unescapedSelectedText( String::unescape( getText( mSelection[i] ) ) );
			deleteTo( i, 0 );
			setSelection( i, insert( i, getSelectionIndex( i ).start(), unescapedSelectedText ) );
		}
	} else {
		auto prevSels = getSelections();

		resetSelection();

		size_t lineCount = linesCount();
		for ( size_t i = 0; i < lineCount; i++ ) {
			Int64 lineIdx = static_cast<Int64>( i );
			String newText( String::unescape( getLineTextWithoutNewLine( i ) ) );
			setSelection( 0, { { lineIdx, 0 }, { lineIdx, (Int64)line( i ).size() - 1 } } );
			deleteTo( 0, 0 );
			setSelection( 0, insert( 0, getSelectionIndex( 0 ).start(), newText ) );
		}

		setSelection( prevSels );
	}
}

void TextDocument::toBase64() {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );

	if ( hasSelection() ) {
		for ( size_t i = 0; i < mSelection.size(); ++i ) {
			if ( !mSelection[i].hasSelection() )
				continue;
			std::string text( getText( mSelection[i] ).toUtf8() );
			std::string newText;
			Base64::encode( text, newText );

			deleteTo( i, 0 );
			setSelection(
				i, insert( i, getSelectionIndex( i ).start(), String::fromUtf8( newText ) ) );
		}
	} else {
		auto prevSels = getSelections();

		resetSelection();
		selectAll();
		const auto fullDoc = getText().toUtf8();
		std::string newDoc;
		Base64::encode( fullDoc, newDoc );
		textInput( String::fromUtf8( newDoc ) );

		setSelection( prevSels );
	}
}

void TextDocument::fromBase64() {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );

	if ( hasSelection() ) {
		for ( size_t i = 0; i < mSelection.size(); ++i ) {
			if ( !mSelection[i].hasSelection() )
				continue;

			std::string text( getText( mSelection[i] ).toUtf8() );
			std::string newText;
			Base64::decode( text, newText );

			deleteTo( i, 0 );
			setSelection(
				i, insert( i, getSelectionIndex( i ).start(), String::fromUtf8( newText ) ) );
		}
	} else {
		auto prevSels = getSelections();

		resetSelection();
		selectAll();
		const auto fullDoc = getText().toUtf8();
		std::string newDoc;
		Base64::decode( fullDoc, newDoc );
		textInput( String::fromUtf8( newDoc ) );

		setSelection( prevSels );
	}
}

void TextDocument::trimTrailingWhitespace() {
	BoolScopedOpOptional op( !mDoingTextInput, mDoingTextInput, true );
	for ( size_t i = 0; i < linesCount(); i++ ) {
		safeLineOp( i, [&]( TextDocumentLine& op ) {
			if ( op.size() > 1 && ( op[op.size() - 2] == ' ' || op[op.size() - 2] == '\t' ) ) {
				String text( op.getText() );
				text.pop_back(); // Remove '\n'
				while ( !text.empty() && ( text.back() == ' ' || text.back() == '\t' ) )
					text.pop_back();
				replaceLine( i, text );
			}
		} );
	}
}

void TextDocument::joinLines() {
	if ( linesCount() < 2 )
		return;

	BoolScopedOp op( mDoingTextInput, true );
	for ( size_t cursorIdx = mSelection.size() - 1; cursorIdx != (size_t)-1; --cursorIdx ) {
		auto range = getSelectionIndex( cursorIdx ).normalized();
		Int64 startLine = range.start().line();
		Int64 endLine = range.hasSelection() ? range.end().line() : startLine;
		Int64 joinTo = endLine + ( range.hasSelection() ? 0 : 1 );
		if ( joinTo >= (Int64)linesCount() || startLine >= joinTo )
			continue;

		String joined;
		for ( Int64 ln = startLine; ln <= joinTo; ln++ ) {
			String part = getLineTextWithoutNewLine( ln );
			if ( ln > startLine ) {
				size_t lpos = part.find_first_not_of( " \t" );
				part = lpos != String::InvalidPos ? part.substr( lpos ) : String();
			}
			if ( ln < joinTo ) {
				size_t rpos = part.find_last_not_of( " \t" );
				part = rpos != String::InvalidPos ? part.substr( 0, rpos + 1 ) : String();
			}
			if ( !joined.empty() )
				joined += String( " " );
			joined += part;
		}

		TextRange repRange( { startLine, 0 }, { joinTo, (Int64)( getLineLength( joinTo ) - 1 ) } );
		remove( cursorIdx, repRange );
		setSelection( cursorIdx, insert( cursorIdx, { startLine, 0 }, joined ) );
	}
	mergeSelection();
}

void TextDocument::duplicateLineOrSelection() {
	AtomicBoolScopedOp op( mRunningTransaction, true );

	// Must process from bottom to top to not invalidate positions of cursors above.
	for ( Int64 i = mSelection.size() - 1; i >= 0; --i ) {
		TextRange sel = getSelectionIndex( i );

		if ( sel.hasSelection() ) {
			TextRange normalizedSel = sel.normalized();
			String selectedText = getText( normalizedSel );
			if ( !selectedText.empty() ) {
				TextPosition insertionPoint = normalizedSel.end();
				TextPosition endOfInsertion = insert( i, insertionPoint, selectedText );

				// After duplicating selection, select the new duplicated text.
				// The selection direction should be preserved.
				if ( sel.isNormalized() ) {
					setSelection( i, { insertionPoint, endOfInsertion } );
				} else {
					setSelection( i, { endOfInsertion, insertionPoint } );
				}
			}
		} else {
			Int64 lineNum = sel.start().line();
			// Don't duplicate the last empty line.
			if ( lineNum >= (Int64)linesCount() - 1 && getLineLength( lineNum ) <= 1 ) {
				continue;
			}

			String lineText = getLineText( lineNum );
			TextPosition insertionPoint = { lineNum + 1, 0 };
			insert( i, insertionPoint, lineText );
			TextPosition newCursorPos = { lineNum + 1, sel.start().column() };
			setSelection( i, newCursorPos );
		}
	}

	mergeSelection();
}

TextPosition TextDocument::findPreviousEmptyLines( size_t selIdx ) {
	Int64 startLine = mSelection[selIdx].normalized().start().line() - 1;
	bool found = false;
	for ( ; startLine >= 0; --startLine ) {
		if ( getLineLength( startLine ) == 1 ) {
			found = true;
			break;
		}
	}
	return found ? TextPosition{ startLine, static_cast<Int64>( getLineLength( startLine ) ) }
				 : startOfDoc();
}

TextPosition TextDocument::findNextEmptyLines( size_t selIdx ) {
	Int64 startLine = mSelection[selIdx].normalized().end().line() + 1;
	bool found = false;
	for ( ; startLine < static_cast<Int64>( linesCount() ); ++startLine ) {
		if ( getLineLength( startLine ) == 1 ) {
			found = true;
			break;
		}
	}
	return found ? TextPosition{ startLine, 0 } : endOfDoc();
}

void TextDocument::moveToPreviousParagraph() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		setSelection( i, findPreviousEmptyLines( i ) );
}

void TextDocument::moveToNextParagraph() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		setSelection( i, findNextEmptyLines( i ) );
}

void TextDocument::selectCurrentParagraph() {
	for ( size_t i = 0; i < mSelection.size(); ++i )
		setSelection( i, { findPreviousEmptyLines( i ), findNextEmptyLines( i ) } );
}

void TextDocument::deleteCurrentParagraph() {
	selectCurrentParagraph();
	deleteToNextChar();
}

void TextDocument::convertIndentationToTabs() {
	AtomicBoolScopedOp op( mRunningTransaction, true );
	auto oldSel = getSelections();
	bool changed = false;
	String newDoc;

	for ( Int64 i = 0; i < static_cast<Int64>( linesCount() ); i++ ) {
		auto pos = startOfContent( { i, static_cast<Int64>( getLineLength( i ) ) } );

		if ( pos.column() > 0 ) {
			auto originalLine = getLineText( i );
			auto indentationPart = originalLine.substr( 0, pos.column() );

			// Check if there are any spaces to convert
			if ( indentationPart.find( U' ' ) == String::InvalidPos ) {
				newDoc += getLineText( i );
				continue;
			}

			String newIndentation;
			Uint32 spaceCounter = 0;

			// Iterate through the indentation part to process spaces and tabs
			for ( const auto& ch : indentationPart ) {
				if ( ch == U' ' ) {
					spaceCounter++;
					// If we have collected enough spaces for a tab, replace them
					if ( spaceCounter == mIndentWidth ) {
						newIndentation += U'\t';
						spaceCounter = 0; // Reset counter
					}
				} else if ( ch == U'\t' ) {
					// If we encounter a tab, we must first append any pending spaces
					if ( spaceCounter > 0 ) {
						newIndentation.append( spaceCounter, U' ' );
						spaceCounter = 0;
					}
					newIndentation += U'\t'; // Then, append the tab itself
				} else {
					// This case should ideally not be reached if startOfContent is accurate,
					// but as a safeguard, we append pending spaces and the character.
					if ( spaceCounter > 0 ) {
						newIndentation.append( spaceCounter, U' ' );
						spaceCounter = 0;
					}
					newIndentation += ch;
				}
			}

			// After the loop, append any remaining spaces that didn't form a full tab
			if ( spaceCounter > 0 ) {
				newIndentation.append( spaceCounter, U' ' );
			}

			// Reconstruct the full line
			auto restOfLine = originalLine.substr( pos.column() );
			String newLine = newIndentation + restOfLine;

			newDoc += std::move( newLine );
			changed = true;
		} else {
			newDoc += getLineText( i );
		}
	}

	if ( changed ) {
		if ( !newDoc.empty() && newDoc.back() == '\n' )
			newDoc.pop_back();

		selectAll();
		textInput( newDoc );
		setSelection( oldSel );
		notifySelectionChanged();
		notifyCursorChanged();
	}
}

void TextDocument::convertIndentationToSpaces() {
	AtomicBoolScopedOp op( mRunningTransaction, true );
	auto oldSel = getSelections();
	bool changed = false;
	String newDoc;

	const String spaceReplacement( mIndentWidth, U' ' );

	for ( Int64 i = 0; i < static_cast<Int64>( linesCount() ); i++ ) {
		// Get the position where the actual content (non-whitespace) of the line begins
		auto pos = startOfContent( { i, static_cast<Int64>( getLineLength( i ) ) } );

		if ( pos.column() > 0 ) {
			auto originalLine = getLineText( i );
			auto indentationPart = originalLine.substr( 0, pos.column() );

			// Check if there are any tabs to convert to avoid unnecessary work
			if ( indentationPart.find( U'\t' ) == String::InvalidPos ) {
				newDoc += getLineText( i );
				continue;
			}

			String newIndentation;
			// Build the new indentation by replacing tabs with spaces
			for ( const auto& ch : indentationPart ) {
				if ( ch == U'\t' ) {
					newIndentation += spaceReplacement;
				} else {
					newIndentation += ch; // Keep existing spaces
				}
			}

			// Reconstruct the full line with the new indentation
			auto restOfLine = originalLine.substr( pos.column() );
			String newLine = newIndentation + restOfLine;

			newDoc += std::move( newLine );
			changed = true;
		} else {
			newDoc += getLineText( i );
		}
	}

	if ( changed ) {
		if ( !newDoc.empty() && newDoc.back() == '\n' )
			newDoc.pop_back();

		selectAll();
		textInput( newDoc );
		setSelection( oldSel );
		notifySelectionChanged();
		notifyCursorChanged();
	}
}

void TextDocument::clearIndentation() {
	TextRanges oldSelections = mSelection;
	std::set<Int64> linesToClear;

	if ( !hasSelection() ) {
		linesToClear.insert( getSelection().start().line() );
	} else {
		for ( const auto& sel : mSelection ) {
			TextRange normalizedSel = sel.normalized();
			for ( Int64 lineNum = normalizedSel.start().line();
				  lineNum <= normalizedSel.end().line(); ++lineNum ) {
				linesToClear.insert( lineNum );
			}
		}
	}

	for ( Int64 lineNum : linesToClear ) {
		TextRange lineRange = getLineRange( lineNum );
		replace( "^%s+", "", lineRange.start(), true, false, FindReplaceType::LuaPattern,
				 lineRange );
	}

	if ( !linesToClear.empty() ) {
		setSelection( oldSelections );
		notifySelectionChanged();
		notifyCursorChanged();
	}
}

const UnorderedMap<std::string, TextDocument::BuiltinDocumentCommand>&
TextDocument::getBuiltinCommands() {
#define EE_TEXT_DOCUMENT_COMMAND( Name, Method )                    \
	{                                                               \
		Name, +[]( TextDocument* document ) { document->Method(); } \
	}
	static const UnorderedMap<std::string, BuiltinDocumentCommand> commands{
		EE_TEXT_DOCUMENT_COMMAND( "reset-document", reset ),
		EE_TEXT_DOCUMENT_COMMAND( "save-doc", save ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-to-previous-word", deleteToPreviousWord ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-to-previous-char", deleteToPreviousChar ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-to-next-word", deleteToNextWord ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-to-next-char", deleteToNextChar ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-current-line", deleteCurrentLine ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-to-start-of-line", deleteToStartOfLine ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-to-end-of-line", deleteToEndOfLine ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-selection", deleteSelection ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-word", deleteWord ),
		EE_TEXT_DOCUMENT_COMMAND( "delete-paragraph", deleteCurrentParagraph ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-previous-char", moveToPreviousChar ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-previous-word", moveToPreviousWord ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-next-char", moveToNextChar ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-next-word", moveToNextWord ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-previous-line", moveToPreviousLine ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-next-line", moveToNextLine ),
		{ "move-to-previous-page",
		  +[]( TextDocument* document ) { document->moveToPreviousPage( document->mPageSize ); } },
		{ "move-to-next-page",
		  +[]( TextDocument* document ) { document->moveToNextPage( document->mPageSize ); } },
		EE_TEXT_DOCUMENT_COMMAND( "move-to-start-of-doc", moveToStartOfDoc ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-end-of-doc", moveToEndOfDoc ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-start-of-line", moveToStartOfLine ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-end-of-line", moveToEndOfLine ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-start-of-content", moveToStartOfContent ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-previous-paragraph", moveToPreviousParagraph ),
		EE_TEXT_DOCUMENT_COMMAND( "move-to-next-paragraph", moveToNextParagraph ),
		EE_TEXT_DOCUMENT_COMMAND( "move-lines-up", moveLinesUp ),
		EE_TEXT_DOCUMENT_COMMAND( "move-lines-down", moveLinesDown ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-previous-char", selectToPreviousChar ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-previous-word", selectToPreviousWord ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-previous-line", selectToPreviousLine ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-next-char", selectToNextChar ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-next-word", selectToNextWord ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-next-line", selectToNextLine ),
		EE_TEXT_DOCUMENT_COMMAND( "select-word", selectWord ),
		EE_TEXT_DOCUMENT_COMMAND( "select-all-words", selectAllWords ),
		EE_TEXT_DOCUMENT_COMMAND( "select-line", selectLine ),
		EE_TEXT_DOCUMENT_COMMAND( "select-single-line", selectSingleLine ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-start-of-line", selectToStartOfLine ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-end-of-line", selectToEndOfLine ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-start-of-doc", selectToStartOfDoc ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-start-of-content", selectToStartOfContent ),
		EE_TEXT_DOCUMENT_COMMAND( "select-to-end-of-doc", selectToEndOfDoc ),
		{ "select-to-previous-page",
		  +[]( TextDocument* document ) {
			  document->selectToPreviousPage( document->mPageSize );
		  } },
		{ "select-to-next-page",
		  +[]( TextDocument* document ) { document->selectToNextPage( document->mPageSize ); } },
		EE_TEXT_DOCUMENT_COMMAND( "select-paragraph", selectCurrentParagraph ),
		EE_TEXT_DOCUMENT_COMMAND( "select-all", selectAll ),
		EE_TEXT_DOCUMENT_COMMAND( "new-line", newLine ),
		EE_TEXT_DOCUMENT_COMMAND( "new-line-above", newLineAbove ),
		EE_TEXT_DOCUMENT_COMMAND( "indent", indent ),
		EE_TEXT_DOCUMENT_COMMAND( "unindent", unindent ),
		EE_TEXT_DOCUMENT_COMMAND( "undo", undo ),
		EE_TEXT_DOCUMENT_COMMAND( "redo", redo ),
		EE_TEXT_DOCUMENT_COMMAND( "toggle-line-comments", toggleLineComments ),
		EE_TEXT_DOCUMENT_COMMAND( "toggle-block-comments", toggleBlockComments ),
		EE_TEXT_DOCUMENT_COMMAND( "selection-to-upper", toUpperSelection ),
		EE_TEXT_DOCUMENT_COMMAND( "selection-to-lower", toLowerSelection ),
		EE_TEXT_DOCUMENT_COMMAND( "reset-cursor", resetSelection ),
		EE_TEXT_DOCUMENT_COMMAND( "add-cursor-above", addCursorAbove ),
		EE_TEXT_DOCUMENT_COMMAND( "add-cursor-below", addCursorBelow ),
		EE_TEXT_DOCUMENT_COMMAND( "cursor-undo", cursorUndo ),
		EE_TEXT_DOCUMENT_COMMAND( "select-all-matches", selectAllMatches ),
		EE_TEXT_DOCUMENT_COMMAND( "escape", escape ),
		EE_TEXT_DOCUMENT_COMMAND( "unescape", unescape ),
		EE_TEXT_DOCUMENT_COMMAND( "to-base64", toBase64 ),
		EE_TEXT_DOCUMENT_COMMAND( "from-base64", fromBase64 ),
		EE_TEXT_DOCUMENT_COMMAND( "trim-trailing-whitespace", trimTrailingWhitespace ),
		EE_TEXT_DOCUMENT_COMMAND( "join-lines", joinLines ),
		EE_TEXT_DOCUMENT_COMMAND( "duplicate-line-or-selection", duplicateLineOrSelection ),
		EE_TEXT_DOCUMENT_COMMAND( "convert-indentation-to-tabs", convertIndentationToTabs ),
		EE_TEXT_DOCUMENT_COMMAND( "convert-indentation-to-spaces", convertIndentationToSpaces ),
		EE_TEXT_DOCUMENT_COMMAND( "clear-indentation", clearIndentation ),
	};
#undef EE_TEXT_DOCUMENT_COMMAND
	static const bool commandHashesInitialized = [] {
		for ( const auto& [command, _] : commands )
			TEXT_DOCUMENT_COMMANDS.insert( String::hash( command ) );
		return true;
	}();
	(void)commandHashesInitialized;
	return commands;
}

void TextDocument::initializeCommands() {
	(void)getBuiltinCommands();
}

size_t TextDocument::getTopMostCursorIndex() {
	if ( mSelection.size() == 1 )
		return 0;
	TextRange topMost( mSelection[0] );
	size_t topMostIndex = 0;
	for ( size_t i = 1; i < mSelection.size(); ++i ) {
		if ( mSelection[i] < topMost ) {
			topMost = mSelection[i];
			topMostIndex = i;
		}
	}
	return topMostIndex;
}

size_t TextDocument::getBottomMostCursorIndex() {
	if ( mSelection.size() == 1 )
		return 0;
	TextRange bottomMost( mSelection[0] );
	size_t bottomMostIndex = 0;
	for ( size_t i = 1; i < mSelection.size(); ++i ) {
		if ( mSelection[i] > bottomMost ) {
			bottomMost = mSelection[i];
			bottomMostIndex = i;
		}
	}
	return bottomMostIndex;
}

TextRange TextDocument::getTopMostCursor() {
	if ( mSelection.size() == 1 )
		return mSelection.front();
	TextRange topMost( mSelection[0] );
	for ( size_t i = 1; i < mSelection.size(); ++i ) {
		if ( mSelection[i] < topMost )
			topMost = mSelection[i];
	}
	return topMost;
}

TextRange TextDocument::getBottomMostCursor() {
	if ( mSelection.size() == 1 )
		return mSelection.front();
	TextRange bottomMost( mSelection[0] );
	for ( size_t i = 1; i < mSelection.size(); ++i ) {
		if ( mSelection[i] > bottomMost )
			bottomMost = mSelection[i];
	}
	return bottomMost;
}

void TextDocument::addCursorAbove() {
	auto curPos( getTopMostCursor().normalize().start() );
	if ( curPos.line() == 0 )
		return;
	curPos.setLine( curPos.line() - 1 );
	curPos = sanitizePosition( curPos );
	addSelection( { curPos, curPos } );
	notifyCursorChanged( curPos );
}

void TextDocument::addCursorBelow() {
	auto curPos( getBottomMostCursor().normalize().start() );
	if ( curPos.line() >= (Int64)linesCount() - 1 )
		return;
	curPos.setLine( curPos.line() + 1 );
	curPos = sanitizePosition( curPos );
	addSelection( { curPos, curPos } );
	notifyCursorChanged( curPos );
}

TextDocument::Client::~Client() {}

bool TextSearchParams::isEmpty() {
	return text.empty();
}

const EE::System::UUID& TextDocument::getUUID() const {
	return mUUID;
}

}}} // namespace EE::UI::Doc
