#ifndef EE_STRING_HPP
#define EE_STRING_HPP

#include <eepp/config.hpp>

#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <uchar.h>
#include <vector>

namespace EE {

template <typename T, size_t MinInlineCapacity> class SmallVector;

template <typename T> struct FormatArg {
	static const T& get( const T& arg ) { return arg; }
};

template <> struct FormatArg<std::string> {
	static const char* get( const std::string& arg ) { return arg.c_str(); }
};

template <> struct FormatArg<std::string_view> {
	static const char* get( const std::string_view& arg ) { return arg.data(); }
};

/*
** The class was modified to fit EEPP own needs. This is not the original implementation from SFML2.
** Functions and methods are the same that in std::string to facilitate portability.
** Also added a lot of utilities for string manipulation
**/

/** Utility string class that automatically handles conversions between types and encodings **/
class EE_API String {
  public:
	typedef char32_t StringBaseType;
	typedef std::basic_string<StringBaseType> StringType;
	typedef StringType::iterator Iterator;							 //! Iterator type
	typedef StringType::const_iterator ConstIterator;				 //! Constant iterator type
	typedef StringType::reverse_iterator ReverseIterator;			 //! Reverse Iterator type
	typedef StringType::const_reverse_iterator ConstReverseIterator; //! Constant iterator type
	typedef Uint32 HashType;
	typedef std::basic_string_view<StringBaseType> View;

	static const std::size_t InvalidPos; ///< Represents an invalid position in the string

	/** Boyer–Moore–Horspool fast string search. */
	class EE_API BMH {
	  public:
		typedef std::vector<size_t> OccTable;

		static const OccTable createOccTable( const unsigned char* needle, size_t needleLength,
											  bool caseInsensitive = false );

		/** @returns haystackLength if not found, otherwise the position */
		static size_t search( const unsigned char* haystack, size_t haystackLength,
							  const unsigned char* needle, const size_t needleLength,
							  const OccTable& occ, bool caseInsensitive = false );

		/** @returns -1 if not found otherwise the position */
		static Int64 find( const std::string& haystack, const std::string& needle,
						   const size_t& haystackOffset, const OccTable& occ,
						   bool caseInsensitive = false );

		/** @returns -1 if not found otherwise the position */
		static Int64 find( const std::string& haystack, const std::string& needle,
						   const size_t& haystackOffset = 0, bool caseInsensitive = false );

		/** @returns -1 if not found otherwise the position */
		static Int64 find( std::string_view haystack, std::string_view needle,
						   const size_t& haystackOffset, const OccTable& occ,
						   bool caseInsensitive = false );

		/** @returns -1 if not found otherwise the position */
		static Int64 find( std::string_view haystack, std::string_view needle,
						   const size_t& haystackOffset = 0, bool caseInsensitive = false );
	};

	/** @return string hash */
	static constexpr HashType hash( const char* str ) {
		//! djb2
		if ( NULL != str ) {
			Uint32 hash = 5381;
			Int32 c = 0;

			while ( ( c = *str++ ) )
				hash = ( ( hash << 5 ) + hash ) + c;

			return hash;
		}

		return 0;
	}

	static constexpr String::HashType hash( const char* str, Int64 len ) {
		String::HashType hash = 5381;
		while ( --len >= 0 )
			hash = ( ( hash << 5 ) + hash ) + *str++;
		return hash;
	}

	static constexpr String::HashType hashToLower( const char* str, Int64 len ) {
		String::HashType hash = 5381;
		while ( --len >= 0 ) {
			int c = *str++;
			hash = ( ( hash << 5 ) + hash ) + ( c >= 'A' && c <= 'Z' ? c + 32 : c );
		}
		return hash;
	}

	/** Escape string sequence */
	static String escape( const String& str );

	/** Escape byte string sequence */
	static std::string escape( std::string_view str );

	static std::string escape( const std::string& str ) {
		return escape( std::string_view{ str } );
	}

	static std::string escape( const char* str ) { return escape( std::string_view{ str } ); }

	/** Unescape string sequence */
	static String unescape( const String& str );

	/** Unescape byte string sequence */
	static std::string unescape( std::string_view str );

	static std::string unescape( const std::string& str ) {
		return unescape( std::string_view{ str } );
	}

	static std::string unescape( const char* str ) { return unescape( std::string_view{ str } ); }

	/** @return string hash */
	static String::HashType hash( const std::string& str );

	/** @return string hash */
	static String::HashType hash( const std::string_view& str );

	/** @return string hash. Note: String::hash( std::string( "text" ) ) is != to String::hash(
	 * String( "text" ) ) */
	static String::HashType hash( const String& str );

	/** @return string hash to lower. Assumes ASCII */
	static String::HashType hashToLower( const std::string& str );

	/** @return string hash to lower. Assumes ASCII */
	static String::HashType hashToLower( const std::string_view& str );

	/** @return string hash to lower. Assumes ASCII */
	static String::HashType hashToLower( const String::View& str );

	/** @return string hash to lower. Assumes ASCII */
	static String::HashType hashToLower( const String& str );

	/** @return If the value passed is a character */
	static bool isCharacter( const int& value );

	/** @return If the value passed is a number */
	static bool isNumber( const int& value, bool AllowDot = false, bool AllowScientific = false );

	/** @return If the string represents a number. */
	static bool isNumber( const std::string& value, bool AllowDot = false,
						  bool AllowScientific = false );

	/** @return If the string view represents a number. */
	static bool isNumber( std::string_view value, bool AllowDot = false,
						  bool AllowScientific = false );

	/** @return If the C string represents a number. Keeps literal calls unambiguous. */
	static bool isNumber( const char* value, bool AllowDot = false, bool AllowScientific = false );

	/** @return If the value passed is a letter */
	static bool isLetter( const int& value );

	/** @return If the value passed is a letter or a number */
	static bool isAlphaNum( const int& value );

	/** @return If the string is a representation of a hexa number */
	static bool isHexNotation( const std::string& value, const std::string& withPrefix = "" );

	/** @return If the needle substring, found starting at startPos is a whole-word. */
	static bool isWholeWord( const std::string& haystack, const std::string& needle,
							 const Int64& startPos );

	/** @return If the needle substring, found starting at startPos is a whole-word. */
	static bool isWholeWord( std::string_view haystack, std::string_view needle,
							 const Int64& startPos );

	/** @return If the needle substring, found starting at startPos is a whole-word. */
	static bool isWholeWord( const String& haystack, const String& needle, const Int64& startPos );

	/** Split a String and hold it on a vector */
	static std::vector<String> split( const String& str, const StringBaseType& delim = '\n',
									  const bool& pushEmptyString = false,
									  const bool& keepDelim = false );

	/** Split a string and hold it on a vector */
	static std::vector<std::string> split( const std::string& str, const Int8& delim = '\n',
										   const bool& pushEmptyString = false,
										   const bool& keepDelim = false );

	/** Split a string and hold it on a vector */
	static std::vector<std::string_view> split( const std::string_view& str,
												const Int8& delim = '\n',
												const bool& pushEmptyString = false );

	/** Split a string and hold it on a vector. This function is meant to be used for code
	 * splitting, detects functions, arrays, braces and quotes for the splitting. */
	static std::vector<std::string> split( const std::string& str, const std::string& delims,
										   const std::string& delimsPreserve = "",
										   const std::string& quote = "\"",
										   const bool& removeQuotes = false );

	/** Split a string and hold it on a vector. This function is meant to be used for code
	 * splitting, detects functions, arrays, braces and quotes for the splitting.
	 * It does not heap allocate. */
	static void splitCb( std::function<bool( std::string_view )>
							 fnCb /* returns true to continue, false to stop iterating */,
						 const std::string& str, const std::string& delims,
						 const std::string& delimsPreserve = "", const std::string& quote = "\"",
						 const bool& removeQuotes = false );

	/** Joins a string vector into a single string */
	static std::string join( const std::vector<std::string>& strArray, const Int8& joinchar = ' ',
							 const bool& appendLastJoinChar = false );

	/** Joins a small string vector into a single string */
	template <size_t MinInlineCapacity>
	static std::string join( const SmallVector<std::string, MinInlineCapacity>& strArray,
							 const Int8& joinchar = ' ', const bool& appendLastJoinChar = false ) {
		std::string str;
		for ( size_t i = 0; i < strArray.size(); ++i ) {
			str += strArray[i];
			if ( i + 1 != strArray.size() || appendLastJoinChar )
				str += joinchar;
		}
		return str;
	}

	/** Joins a string vector into a single string */
	static String join( const std::vector<String>& strArray, const Int8& joinchar = ' ',
						const bool& appendLastJoinChar = false );

	static std::string join( const std::vector<const char*>& strArray, const Int8& joinchar = ' ',
							 const bool& appendLastJoinChar = false );

	/** Removes the trailing prefix. */
	static std::string lTrim( const std::string& str, char character = ' ' );

	/** Removes the trailing suffix. */
	static std::string rTrim( const std::string& str, char character = ' ' );

	/** Removes all spaces ( or the specified character ) on the string */
	static std::string trim( const std::string& str, char character = ' ' );

	/** Removes the trailing prefix. */
	static std::string_view lTrim( const std::string_view& str, char character = ' ' );

	/** Removes the trailing suffix. */
	static std::string_view rTrim( const std::string_view& str, char character = ' ' );

	/** Removes all spaces ( or the specified character ) on the string */
	static std::string_view trim( const std::string_view& str, char character = ' ' );

	/** Removes the trailing prefix. */
	static String::View lTrim( const String::View& str, char character = ' ' );

	/** Removes the trailing suffix. */
	static String::View rTrim( const String::View& str, char character = ' ' );

	/** Removes all spaces ( or the specified character ) on the string */
	static String::View trim( const String::View& str, char character = ' ' );

	/** Removes all spaces ( or the specified character ) on the string */
	static void trimInPlace( std::string& str, char character = ' ' );

	/** Removes the trailing prefix. */
	static String lTrim( const String& str, char character = ' ' );

	/** Removes the trailing suffix. */
	static String rTrim( const String& str, char character = ' ' );

	/** Removes all spaces ( or the specified character ) on the string */
	static String trim( const String& str, char character = ' ' );

	/** Removes all spaces ( or the specified character ) on the string */
	static void trimInPlace( String& str, char character = ' ' );

	/** Removes the trailing prefix. */
	static std::string lTrim( const std::string& str, std::string_view characters );

	/** Removes the trailing suffix. */
	static std::string rTrim( const std::string& str, std::string_view characters );

	/** Removes all spaces ( or the specified character ) on the string */
	static std::string trim( const std::string& str, std::string_view characters );

	/** Removes the trailing prefix. */
	static std::string_view lTrim( const std::string_view& str, std::string_view characters );

	/** Removes the trailing suffix. */
	static std::string_view rTrim( const std::string_view& str, std::string_view characters );

	/** Removes all spaces ( or the specified character ) on the string */
	static std::string_view trim( const std::string_view& str, std::string_view characters );

	/** Removes the trailing prefix. */
	static String::View lTrim( const String::View& str, String::View characters );

	/** Removes the trailing suffix. */
	static String::View rTrim( const String::View& str, String::View characters );

	/** Removes all spaces ( or the specified character ) on the string */
	static String::View trim( const String::View& str, String::View characters );

	/** Removes all spaces ( or the specified character ) on the string */
	static void trimInPlace( std::string& str, std::string_view characters );

	/** Removes the trailing prefix. */
	static String lTrim( const String& str, std::string_view characters );

	/** Removes the trailing suffix. */
	static String rTrim( const String& str, std::string_view characters );

	/** Removes all spaces ( or the specified character ) on the string */
	static String trim( const String& str, std::string_view characters );

	/** Removes all spaces ( or the specified character ) on the string */
	static void trimInPlace( String& str, std::string_view characters );

	/** Convert the string into upper case string */
	static void toUpperInPlace( std::string& str );

	/** Convert a string to lower case */
	static std::string toUpper( std::string str );

	/** Convert the reference of a string into lower case string */
	static void toLowerInPlace( std::string& str );

	/** Capitalizes the reference of a string */
	static void capitalizeInPlace( std::string& str );

	/** Convert a string to lower case */
	static std::string toLower( std::string str );

	/** Catitalize a string */
	static std::string capitalize( std::string str );

	/** Convert a string to lower case */
	static String toUpper( const String& str );

	/** Convert a string to lower case */
	static String toLower( const String& str );

	/** Capitalizes a string */
	static String capitalize( const String& str );

	/** Convert the string to an std::vector<Uint8> */
	static std::vector<Uint8> stringToUint8( const std::string& str );

	/** Convert the std::vector<Uint8> to an string */
	static std::string Uint8ToString( const std::vector<Uint8>& v );

	/** Insert a char into String on pos (added this function to avoid a bug on String) */
	static void insertChar( String& str, const unsigned int& pos, const StringBaseType& tchar );

	/** Copy a string to another
	 * @param Dst Destination String
	 * @param Src Source String
	 * @param DstSize Destination Size
	 */
	static void strCopy( char* Dst, const char* Src, unsigned int DstSize );

	/** Compare two strings from its beginning.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool startsWith( const std::string& haystack, const std::string& needle );

	/** Compare two strings from its beginning.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool startsWith( const String& haystack, const String& needle );

	/** Compare two strings from its beginning.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool startsWith( String::View haystack, String::View needle );

	/** Compare two strings from its beginning.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool startsWith( const char* haystack, const char* needle );

	/** Compare two strings from its beginning.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool startsWith( std::string_view haystack, std::string_view needle );

	/** Compare two strings from its beginning. Case-insensitive check.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool istartsWith( const std::string& haystack, const std::string& needle );

	/** Compare two strings from its beginning. Case-insensitive check.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool istartsWith( const String& haystack, const String& needle );

	/** Compare two strings from its beginning. Case-insensitive check.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool istartsWith( String::View haystack, String::View needle );

	/** Compare two strings from its beginning. Case-insensitive check.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool istartsWith( const char* haystack, const char* needle );

	/** Compare two strings from its beginning. Case-insensitive check.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool istartsWith( std::string_view haystack, std::string_view needle );

	/** Compare two strings from its end.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool endsWith( const std::string& haystack, const std::string& needle );

	/** Compare two strings from its end.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool endsWith( const String& haystack, const String& needle );

	/** Compare two strings from its end.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 * @return true if string starts with the substring
	 */
	static bool endsWith( String::View haystack, String::View needle );

	/** @return True if a string contains a substring.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 */
	static bool contains( const std::string& haystack, const std::string& needle );

	/** @return True if a string contains a substring.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 */
	static bool contains( const String& haystack, const String& needle );

	/** @return True if a string contains a substring.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 */
	static bool contains( std::string_view haystack, std::string_view needle );

	/** @return True if a string contains a substring. Case-insensitive check.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 */
	static bool icontains( const std::string& haystack, const std::string& needle );

	/** @return True if a string contains a substring. Case-insensitive check.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 */
	static bool icontains( const String& haystack, const String& needle );

	/** @return True if a string contains a substring. Case-insensitive check.
	 * @param haystack The string to search in.
	 * @param needle The searched string.
	 */
	static bool icontains( std::string_view haystack, std::string_view needle );

	static int fuzzyMatchSimple( const std::string& pattern, const std::string& string,
								 bool allowUneven = false, bool permissive = false );

	static int fuzzyMatch( const std::string& pattern, const std::string& string );

	/** Replace all occurrences of the search string with the replacement string. */
	static void replaceAll( std::string& target, std::string_view that, std::string_view with );

	/** Replace all occurrences of the search string with the replacement string. */
	static void replaceAll( String& target, const String& that, const String& with );

	/** Replace the first occurrence of the search string with the replacement string. */
	static void replace( std::string& target, const std::string& that, const std::string& with );

	/** Replace the first occurrence of the search string with the replacement string. */
	static void replace( String& target, const String& that, const String& with );

	/** Removes the numbers at the end of the string */
	static std::string removeNumbersAtEnd( std::string txt );

	/** Removes trailing fractional zeros and the decimal point if no fraction remains.
	 * Integers and scientific notation are preserved. */
	static std::string_view numberClean( std::string_view strNumber );

	/** @copydoc numberClean(std::string_view) */
	static std::string numberClean( const std::string& strNumber );

	/** @copydoc numberClean(std::string_view) */
	static void numberCleanInPlace( std::string& strNumber );

	/** Searches the position of the corresponding close bracket in a string. */
	static std::size_t findCloseBracket( const std::string& string, std::size_t startOffset,
										 char openBracket, char closeBracket );

	/** Having a string of values separated by a delimiter, returns the corresponding index of the
	 * searched value */
	static int valueIndex( const std::string& val, const std::string& strings, int defValue = -1,
						   char delim = ';' );

	static bool iequals( std::string_view str1, std::string_view str2 );

	static bool iequals( String::View str1, String::View str2 );

	/** Compare byte strings without content-dependent early exit. Length is not secret. */
	static bool constantTimeEquals( std::string_view first, std::string_view second );

	/** Compares ignoring ASCII case, without allocating (as comparing String::toLower() copies
	 * would). @return Negative, zero or positive, like std::string::compare(). */
	static int icompare( std::string_view str1, std::string_view str2 );

	/** Compares byte strings with ASCII digit runs ordered by numeric value, without allocating
	 * or converting to bounded integers. Equal numbers compare equally regardless of leading
	 * zeros; caseSensitive=false ignores ASCII case. Other bytes compare unsigned.
	 * @return Negative, zero or positive, like std::string::compare(). */
	static int naturalCompare( std::string_view first, std::string_view second,
							   bool caseSensitive = true );

	/** Creates a random string using the dictionary characters. */
	static std::string randString(
		size_t len,
		std::string dictionary = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz" );

	/** Converts from any basic type to std::string */
	static std::string toString( const Int8& i );
	static std::string toString( const Int16& i );
	static std::string toString( const Int32& i );
	static std::string toString( const Int64& i );
	static std::string toString( const Uint8& i );
	static std::string toString( const Uint16& i );
	static std::string toString( const Uint32& i );
	static std::string toString( const Uint64& i );
	static std::string toString( const float& i );
	static std::string toString( const double& i );

	/** The shortest decimal text that parses back to the same double, independent of the
	 * global locale. Like std::to_chars' general format, very large and very small magnitudes
	 * use exponent notation, such as 1e+21 and 1e-07. Non-finite values give inf, -inf or nan.
	 */
	static std::string toShortestString( const double& value );

	static std::string fromFloat( const Float& value, const std::string& append = "",
								  const std::string& prepend = "", size_t digitsAfterComma = 2 );

	static std::string fromDouble( const double& value, const std::string& append = "",
								   const std::string& prepend = "", size_t digitsAfterComma = 2 );

	/** Converts from a string to type */
	static bool fromString( Int8& t, const std::string& s, int base = 10 );
	static bool fromString( Int16& t, const std::string& s, int base = 10 );
	static bool fromString( Int32& t, const std::string& s, int base = 10 );
	static bool fromString( Int64& t, const std::string& s, int base = 10 );
	static bool fromString( Uint8& t, const std::string& s, int base = 10 );
	static bool fromString( Uint16& t, const std::string& s, int base = 10 );
	static bool fromString( Uint32& t, const std::string& s, int base = 10 );
	static bool fromString( Uint64& t, const std::string& s, int base = 10 );
	static bool fromString( float& t, const std::string& s );
	static bool fromString( double& t, const std::string& s );

	/** Converts from a string view to type */
	static bool fromString( Int8& t, std::string_view s, int base = 10 );
	static bool fromString( Int16& t, std::string_view s, int base = 10 );
	static bool fromString( Int32& t, std::string_view s, int base = 10 );
	static bool fromString( Int64& t, std::string_view s, int base = 10 );
	static bool fromString( Uint8& t, std::string_view s, int base = 10 );
	static bool fromString( Uint16& t, std::string_view s, int base = 10 );
	static bool fromString( Uint32& t, std::string_view s, int base = 10 );
	static bool fromString( Uint64& t, std::string_view s, int base = 10 );
	static bool fromString( float& t, std::string_view s );
	static bool fromString( double& t, std::string_view s );

	/** Converts from a String to type */
	static bool fromString( Int8& t, const String& s, int base = 10 );
	static bool fromString( Int16& t, const String& s, int base = 10 );
	static bool fromString( Int32& t, const String& s, int base = 10 );
	static bool fromString( Int64& t, const String& s, int base = 10 );
	static bool fromString( Uint8& t, const String& s, int base = 10 );
	static bool fromString( Uint16& t, const String& s, int base = 10 );
	static bool fromString( Uint32& t, const String& s, int base = 10 );
	static bool fromString( Uint64& t, const String& s, int base = 10 );
	static bool fromString( float& t, const String& s );
	static bool fromString( double& t, const String& s );

	template <typename... Args>
	static std::string format( std::string_view format, Args&&... args ) {
		std::string result;
		formatTo( result, format, std::forward<Args>( args )... );
		return result;
	}

	template <typename... Args>
	static void formatTo( std::string& result, std::string_view format, Args&&... args ) {
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-security"
#elif defined( __GNUC__ )
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-security"
#endif

		int reqSize =
			std::snprintf( nullptr, 0, format.data(),
						   FormatArg<std::decay_t<Args>>::get( std::forward<Args>( args ) )... );

		if ( reqSize < 0 ) {
			result.clear();
			return;
		}

		std::size_t bufSize = static_cast<std::size_t>( reqSize ) + 1;
		result.resize( bufSize );

		int writtenChars =
			std::snprintf( &result[0], bufSize, format.data(),
						   FormatArg<std::decay_t<Args>>::get( std::forward<Args>( args ) )... );

		if ( writtenChars < 0 ) {
			result.clear();
			return;
		}

		if ( static_cast<std::size_t>( writtenChars ) < bufSize ) {
			result.resize( static_cast<std::size_t>( writtenChars ) );
		} else {
			result.resize( bufSize - 1 );
		}

#ifdef __clang__
#pragma clang diagnostic pop
#elif defined( __GNUC__ )
#pragma GCC diagnostic pop
#endif
	}

	/** Format a char buffer */
	static void formatBuffer( char* Buffer, int BufferSize, const char* format, ... );

	/** Format a UTF-32 buffer */
	static String::View formatBuffer( String::StringBaseType* Buffer, int BufferSize,
									  const char* format, ... );

	/** @brief Construct from an UTF-8 string to UTF-32 according
	** @param utf8String UTF-8 string to convert
	**/
	static String fromUtf8( const std::string& utf8String );

	/** @return The number of codepoints of the utf8 string. */
	static size_t utf8Length( const std::string& utf8String );

	/** @brief Construct from an UTF-8 string to UTF-32 according
	** @param utf8String UTF-8 string to convert
	**/
	static String fromUtf8( const std::string_view& utf8String );

	/** @return The number of codepoints of the utf8 string. */
	static size_t utf8Length( const std::string_view& utf8String );

	/** Converts a character position from an utf8 string to a code point position */
	static size_t utf8ToCodepointPosition( const std::string_view& utf8Text, size_t utf8Pos );

	/** @return The next character in a utf8 null terminated string */
	static Uint32 utf8Next( char*& utf8String );

	/** Converts an UTF-8 string view into an UTF-32 by using a currently allocated buffer (useful
	 * for stack allocated buffers)
	 * @return The number of elements written into the buffer (the string length)
	 **/
	static size_t toUtf32( std::string_view utf8str, String::StringBaseType* buffer,
						   size_t bufferSize );

	/** Validates UTF-8 and converts it into caller-provided UTF-32 storage without allocating.
	 * bufferSize is the capacity in codepoints. No terminator is appended and a BOM is preserved.
	 * @return The number of codepoints written, or zero for empty input, invalid UTF-8 or
	 * insufficient capacity. On failure the buffer contents are unspecified.
	 */
	static size_t tryToUtf32( std::string_view utf8str, String::StringBaseType* buffer,
							  size_t bufferSize );

	/** glob matches a string against a glob
	** @return True if matches
	*/
	static bool globMatch( std::string_view text, std::string_view glob,
						   bool caseInsensitive = false );

	/** glob matches a string against a set of globs
	** @return True if matches
	*/
	static bool globMatch( const std::string_view& text, const std::vector<std::string>& globs,
						   bool caseInsensitive = false );

	/** @brief Default constructor
	** This constructor creates an empty string.
	**/
	String();

	/** @brief Construct from a single ANSI character
	** @param ansiChar ANSI character to convert
	**/
	String( char ansiChar );

#ifndef EE_NO_WIDECHAR
	/** @brief Construct from single wide character
	** @param wideChar Wide character to convert
	**/
	String( wchar_t wideChar );
#endif

	/** @brief Construct from single UTF-32 character
	** @param utf32Char UTF-32 character to convert
	**/
	String( StringBaseType utf32Char );

	/** @brief Construct from single UTF-32 character repeated count times
	** @param utf32Char UTF-32 character to convert
	**/
	String( size_t count, StringBaseType utf32Char );

	/** @brief Construct from an from a null-terminated C-style UTF-8 string to UTF-32
	** @param uf8String UTF-8 string to convert
	**/
	String( const char* utf8String );

	/** @brief Construct from an from a sub-string C-style UTF-8 string to UTF-32
	** @param uf8String UTF-8 string to convert
	**/
	String( const char* utf8String, const size_t& utf8StringSize );

	/** @brief Construct from an UTF-8 string to UTF-32 according
	** @param utf8String UTF-8 string to convert
	**/
	String( const std::string& utf8String );

	/** @brief Construct from an UTF-8 string to UTF-32 according
	** @param utf8String UTF-8 string to convert
	**/
	String( const std::basic_string<char8_t>& utf8String );

	/** @brief Construct from an UTF-8 string to UTF-32 according
	** @param utf8String UTF-8 string to convert
	**/
	String( const std::string_view& utf8String );

#ifndef EE_NO_WIDECHAR
	/** @brief Construct from null-terminated C-style wide string
	** @param wideString Wide string to convert
	**/
	String( const wchar_t* wideString );

	/** @brief Construct from a wide string
	** @param wideString Wide string to convert
	**/
	String( const std::wstring& wideString );

	static String fromWide( const wchar_t* wideString );
#endif

	/** @brief Construct from a null-terminated C-style UTF-32 string
	** @param utf32String UTF-32 string to assign
	**/
	String( const StringBaseType* utf32String );

	/** @brief Construct from an UTF-32 string
	** @param utf32String UTF-32 string to assign
	**/
	String( const StringType& utf32String );

	/** @brief Copy constructor
	** @param str Instance to copy
	**/
	String( const String& str );

	/** @brief Move constructor
	** @param str Instance to move
	**/
	String( String&& str ) noexcept;

	/** @brief Copy constructor
	** @param str Instance to copy
	**/
	String( const String::View& str );

	static String fromUtf16( const char* utf16String, const size_t& utf16StringSize,
							 bool isBigEndian = false );

	static String fromLatin1( const char* string, const size_t& stringSize );

	/** @brief Implicit cast operator to std::string (ANSI string)
	** The current global locale is used for conversion. If you
	** want to explicitly specify a locale, see toAnsiString.
	** Characters that do not fit in the target encoding are
	** discarded from the returned string.
	** This operator is defined for convenience, and is equivalent
	** to calling toAnsiString().
	** @return Converted ANSI string
	** @see toAnsiString, operator String
	**/
	operator std::string() const;

#ifndef EE_NO_WIDECHAR
	/** @brief Convert the unicode string to a wide string
	** Characters that do not fit in the target encoding are
	** discarded from the returned string.
	** @return Converted wide string
	** @see toAnsiString, operator String
	**/
	std::wstring toWideString() const;
#endif

	/** Convert the string to a UTF-8 string */
	std::string toUtf8() const;

	/** Convert the string to UTF-8, reusing the output buffer capacity. */
	void toUtf8( std::string& output ) const;

	/** Whether this string equals the UTF-8 string, decoded as String( utf8String ) would decode
	 *  it, without allocating. skipBom drops a leading byte order mark, as the std::string and
	 *  std::string_view constructors do; the C string constructor keeps it. */
	bool equalsUtf8( std::string_view utf8String, bool skipBom = true ) const;

	/** Return the UTF-8 size of a UTF-32 string. Text hints can avoid rescanning known ASCII. */
	static std::size_t utf8EncodedLength( View string, Uint32 textHints = 0 );

	/** Append a UTF-32 string as UTF-8. Text hints can enable faster known-safe paths. */
	static void appendUtf8( View string, std::string& output, Uint32 textHints = 0 );

	/** Convert the string to a UTF-16 string */
	std::basic_string<char16_t> toUtf16() const;

	/** @return The hash code of the String */
	HashType getHash() const;

	/** @brief Overload of assignment operator
	** @param right Instance to assign
	** @return Reference to self
	**/
	String& operator=( const String& right );

	String& operator=( String&& right ) noexcept;

	String& operator=( const StringBaseType& right );

	/** @brief Overload of += operator to append an UTF-32 string
	** @param right String to append
	** @return Reference to self
	**/
	String& operator+=( const String& right );

	String& operator+=( const StringBaseType& right );

	/** @brief Overload of [] operator to access a character by its position
	** This function provides read-only access to characters.
	** Note: this function doesn't throw if \a index is out of range.
	** @param index Index of the character to get
	** @return Character at position \a index
	**/
	const StringBaseType& operator[]( std::size_t index ) const;

	/** @brief Overload of [] operator to access a character by its position
	** This function provides read and write access to characters.
	** Note: this function doesn't throw if \a index is out of range.
	** @param index Index of the character to get
	** @return Reference to the character at position \a index
	**/

	StringBaseType& operator[]( std::size_t index );

	/** @brief Get character in string
	** Performs a range check, throwing an exception of type out_of_range in case that pos is not an
	*actual position in the string.
	** @return The character at position pos in the string.
	*/
	const StringBaseType& at( std::size_t index ) const;

	/** @brief clear the string
	** This function removes all the characters from the string.
	** @see empty, erase
	**/
	void clear();

	/** @brief Get the size of the string
	** @return Number of characters in the string
	** @see empty
	**/
	std::size_t size() const;

	/** @see size() */
	std::size_t length() const;

	/** @brief Check whether the string is empty or not
	** @return True if the string is empty (i.e. contains no character)
	** @see clear, size
	**/
	bool empty() const;

	/** @brief Erase one or more characters from the string
	** This function removes a sequence of \a count characters
	** starting from \a position.
	** @param position Position of the first character to erase
	** @param count    Number of characters to erase
	**/
	void erase( std::size_t position, std::size_t count = 1 );

	/** @brief Insert one or more characters into the string
	** This function inserts the characters of \a str
	** into the string, starting from \a position.
	** @param position Position of insertion
	** @param str      Characters to insert
	**/
	String& insert( std::size_t position, const String& str );

	String& insert( size_t pos1, const char* s, size_t n );

	String& insert( std::size_t pos1, const String& str, std::size_t pos2, std::size_t n );

	String& insert( std::size_t pos1, const char* s );

	String& insert( std::size_t pos1, size_t n, const String::StringBaseType& c );

	Iterator insert( Iterator p, const String::StringBaseType& c );

	void insert( Iterator p, std::size_t n, const StringBaseType& c );

	template <class InputIterator>
	void insert( Iterator p, InputIterator first, InputIterator last ) {
		mString.insert( p, first, last );
	}

	/** @brief Find a sequence of one or more characters in the string
	** This function searches for the characters of \a str
	** into the string, starting from \a start.
	** @param str   Characters to find
	** @param start Where to begin searching
	** @return Position of \a str in the string, or String::InvalidPos if not found
	**/
	std::size_t find( const String& str, std::size_t start = 0 ) const;

	std::size_t find( const char* s, std::size_t pos, std::size_t n ) const;

	std::size_t find( const char* s, std::size_t pos = 0 ) const;

	std::size_t find( const String::StringBaseType& c, std::size_t pos = 0 ) const;

	/** @brief Get a pointer to the C-style array of characters
	** This functions provides a read-only access to a
	** null-terminated C-style representation of the string.
	** The returned pointer is temporary and is meant only for
	** immediate use, thus it is not recommended to store it.
	** @return Read-only pointer to the array of characters
	**/
	const StringBaseType* c_str() const;

	/** @brief Get string data
	** Notice that no terminating null character is appended (see member c_str for such a
	*functionality).
	** The returned array points to an internal location which should not be modified directly in
	*the program.
	** Its contents are guaranteed to remain unchanged only until the next call to a non-constant
	*member function of the string object.
	** @return Pointer to an internal array containing the same content as the string.
	**/
	const StringBaseType* data() const;

	/** @brief Return an iterator to the beginning of the string
	** @return Read-write iterator to the beginning of the string characters
	** @see end
	**/
	Iterator begin();

	/** @brief Return an iterator to the beginning of the string
	** @return Read-only iterator to the beginning of the string characters
	** @see end
	**/
	ConstIterator begin() const;

	/** @brief Return an iterator to the beginning of the string
	** The end iterator refers to 1 position past the last character;
	** thus it represents an invalid character and should never be
	** accessed.
	** @return Read-write iterator to the end of the string characters
	** @see begin
	**/
	Iterator end();

	/** @brief Return an iterator to the beginning of the string
	** The end iterator refers to 1 position past the last character;
	** thus it represents an invalid character and should never be
	** accessed.
	** @return Read-only iterator to the end of the string characters
	** @see begin
	**/
	ConstIterator end() const;

	/** @brief Return an reverse iterator to the beginning of the string
	** @return Read-write reverse iterator to the beginning of the string characters
	** @see end
	**/
	ReverseIterator rbegin();

	/** @brief Return an reverse iterator to the beginning of the string
	** @return Read-only reverse iterator to the beginning of the string characters
	** @see end
	**/
	ConstReverseIterator rbegin() const;

	/** @brief Return an reverse iterator to the beginning of the string
	** The end reverse iterator refers to 1 position past the last character;
	** thus it represents an invalid character and should never be
	** accessed.
	** @return Read-write reverse iterator to the end of the string characters
	** @see begin
	**/
	ReverseIterator rend();

	/** @brief Return an reverse iterator to the beginning of the string
	** The end reverse iterator refers to 1 position past the last character;
	** thus it represents an invalid character and should never be
	** accessed.
	** @return Read-only reverse iterator to the end of the string characters
	** @see begin
	**/
	ConstReverseIterator rend() const;

	/** @brief Resize String */
	void resize( std::size_t n, StringBaseType c );

	/** @brief Resize String */
	void resize( std::size_t n );

	/** @return Maximum size of string */
	std::size_t max_size() const;

	/** @brief Request a change in capacity */
	void reserve( size_t res_arg = 0 );

	/** @return Size of allocated storage */
	std::size_t capacity() const;

	/** @brief Append character to string */
	void push_back( StringBaseType c );

	/** @brief Swap contents with another string */
	void swap( String& str );

	String& assign( const String& str );

	String& assign( const String& str, std::size_t pos, std::size_t n );

	String& assign( const char* s );

	/** Assigns UTF-8 text while retaining the current UTF-32 storage capacity. */
	String& assignUtf8( std::string_view utf8String );

	String& assign( std::size_t n, StringBaseType c );

	template <class InputIterator> String& assign( InputIterator first, InputIterator last ) {
		mString.assign( first, last );
		return *this;
	}

	String& append( const String& str );

	String& append( const String& str, std::size_t pos, std::size_t n );

	String& append( const char* s );

	String& append( std::size_t n, char c );

	String& append( std::size_t n, StringBaseType c );

	template <class InputIterator> String& append( InputIterator first, InputIterator last ) {
		mString.append( first, last );
		return *this;
	}

	String& replace( std::size_t pos1, std::size_t n1, const String& str );

	String& replace( Iterator i1, Iterator i2, const String& str );

	String& replace( std::size_t pos1, std::size_t n1, const String& str, std::size_t pos2,
					 std::size_t n2 );

	String& replace( std::size_t pos1, std::size_t n1, const char* s, std::size_t n2 );

	String& replace( Iterator i1, Iterator i2, const char* s, std::size_t n2 );

	String& replace( std::size_t pos1, std::size_t n1, const char* s );

	String& replace( Iterator i1, Iterator i2, const char* s );

	String& replace( std::size_t pos1, std::size_t n1, std::size_t n2, StringBaseType c );

	String& replace( Iterator i1, Iterator i2, std::size_t n2, StringBaseType c );

	template <class InputIterator>
	String& replace( Iterator i1, Iterator i2, InputIterator j1, InputIterator j2 ) {
		mString.replace( i1, i2, j1, j2 );
		return *this;
	}

	std::size_t rfind( const String& str, std::size_t pos = StringType::npos ) const;

	std::size_t rfind( const char* s, std::size_t pos = StringType::npos ) const;

	std::size_t rfind( const StringBaseType& c, std::size_t pos = StringType::npos ) const;

	String substr( std::size_t pos = 0, std::size_t n = StringType::npos ) const;

	std::size_t copy( StringBaseType* s, std::size_t n, std::size_t pos = 0 ) const;

	int compare( const String& str ) const;

	int compare( const char* s ) const;

	int compare( std::size_t pos1, std::size_t n1, const String& str ) const;

	int compare( std::size_t pos1, std::size_t n1, const char* s ) const;

	int compare( std::size_t pos1, std::size_t n1, const String& str, std::size_t pos2,
				 std::size_t n2 ) const;

	int compare( std::size_t pos1, std::size_t n1, const char* s, std::size_t n2 ) const;

	std::size_t find_first_of( const String& str, std::size_t pos = 0 ) const;

	std::size_t find_first_of( const char* s, std::size_t pos = 0 ) const;

	std::size_t find_first_of( StringBaseType c, std::size_t pos = 0 ) const;

	std::size_t find_last_of( const String& str, std::size_t pos = StringType::npos ) const;

	std::size_t find_last_of( const char* s, std::size_t pos = StringType::npos ) const;

	std::size_t find_last_of( StringBaseType c, std::size_t pos = StringType::npos ) const;

	std::size_t find_first_not_of( const String& str, std::size_t pos = 0 ) const;

	std::size_t find_first_not_of( const char* s, std::size_t pos = 0 ) const;

	std::size_t find_first_not_of( StringBaseType c, std::size_t pos = 0 ) const;

	std::size_t find_last_not_of( const String& str, std::size_t pos = StringType::npos ) const;

	std::size_t find_last_not_of( const char* s, std::size_t pos = StringType::npos ) const;

	std::size_t find_last_not_of( StringBaseType c, std::size_t pos = StringType::npos ) const;

	size_t countChar( StringBaseType c ) const;

	String& padLeft( unsigned int minDigits, StringBaseType padChar );

	String& toLower();

	String& toUpper();

	String& capitalize();

	String& escape();

	String& unescape();

	StringBaseType lastChar() const;

	std::vector<String> split( const StringBaseType& delim = '\n',
							   const bool& pushEmptyString = false,
							   const bool& keepDelim = false ) const;

	static std::string getFirstLine( const std::string& string );

	String getFirstLine();

	/** Replace all occurrences of the search string with the replacement string. */
	void replaceAll( const String& that, const String& with );

	void pop_back();

	const StringBaseType& front() const;

	const StringBaseType& back() const;

	String& trim( char character = ' ' );

	String& lTrim( char character = ' ' );

	String& rTrim( char character = ' ' );

	/** @return True if a string contains a substring.
	 * @param needle The searched string.
	 */
	bool contains( const String& needle ) const;

	bool isAscii() const;

	static bool isAscii( String::View str );

	bool isLatin1() const;

	static bool isLatin1( String::View str );

	Uint32 getTextHints() const;

	static Uint32 getTextHints( String::View str );

	String::View view() const;

	/* \brief Check if the position before a character is a grapheme boundary
	**
	** When manipulating unicode strings, removing single codepoints
	** does not always make sense since they might be a part
	** of a grapheme composed of multiple codepoints. In the case of
	** a text editor, it is more intuitive to the user if entire
	** graphemes are removed when e.g. delete or backspace is pressed
	** rather than single codepoints. For this reason, the visual caret
	** that marks the insertion/deletion point should only be
	** positioned at a grapheme boundaries.
	**
	** \param position The position of the character to check
	**
	** \return `true` if the position before a character is a grapheme boundary
	**
	** \see `isWordBoundary`, `isSentenceBoundary`
	*/
	bool isGraphemeBoundary( std::size_t position ) const;
	static bool isGraphemeBoundary( String::View string, std::size_t position );

	/** UAX #29 Grapheme_Cluster_Break property values. */
	enum class GraphemeBreakProperty : Uint8 {
		Other,
		Prepend,
		CR,
		LF,
		Control,
		Extend,
		RegionalIndicator,
		SpacingMark,
		L,
		V,
		T,
		LV,
		LVT,
		ZWJ,
	};

	/** \return The UAX #29 Grapheme_Cluster_Break property of a codepoint. */
	static GraphemeBreakProperty graphemeBreakProperty( StringBaseType codepoint );

	/** \return `true` if the codepoint has the Extended_Pictographic property (UTS #51). */
	static bool isExtendedPictographic( StringBaseType codepoint );

	/** \return `true` if the codepoint has any UTS #51 emoji property (Emoji, Emoji_Presentation,
	** Emoji_Modifier, Emoji_Modifier_Base, Emoji_Component or Extended_Pictographic). Every base of
	** an emoji variation sequence qualifies. */
	static bool hasEmojiProperty( StringBaseType codepoint );

	/* \brief Check if the position before a character is a word boundary
	**
	** When breaking text into multiple lines, it is important to know
	** where each word ends so that lines aren't broken in the middle
	** of a word. This should be used in combination with
	** `isSentenceBoundary` to ensure punctuation isn't broken into a
	** new line by itself.
	**
	** \param position The position of the character to check
	**
	** \return `true` if the position before a character is a word boundary
	**
	** \see `isGraphemeBoundary`, `isSentenceBoundary`
	*/
	bool isWordBoundary( std::size_t position ) const;
	static bool isWordBoundary( String::View string, std::size_t position );

	/* \brief Check if the position before a character is a sentence boundary
	**
	** This can be used together with `isWordBoundary` to break
	** lines. See `isWordBoundary` for more information.
	**
	** \param position The position of the character to check
	**
	** \return `true` if the position before a character is a sentence boundary
	**
	** \see `isGraphemeBoundary`, `isWordBoundary`
	*/
	bool isSentenceBoundary( std::size_t position ) const;
	static bool isSentenceBoundary( String::View string, std::size_t position );

	// No allocation int to str
	template <typename IntType, typename StrType>
	static const StrType* intToStrBuf( IntType value, StrType* buffer, size_t bufferSize,
									   size_t padding, StrType padChar ) {
		static_assert( std::is_integral<IntType>::value, "Type must be an integer" );

		if ( bufferSize <= 1 ) {
			if ( bufferSize == 1 )
				*buffer = '\0';
			return buffer;
		}

		StrType* ptr = buffer;
		StrType* endPtr = buffer + bufferSize - 1;

		if constexpr ( std::is_signed<IntType>::value ) {
			if ( value < 0 ) {
				if ( ptr == endPtr ) {
					*buffer = '\0';
					return buffer;
				}
				*ptr++ = '-';
				value = -value;
				padding--;
			}
		}

		StrType* start = ptr;
		do {
			if ( ptr == endPtr ) { // Out of buffer space
				*buffer = '\0';
				return buffer;
			}
			*ptr++ = '0' + ( value % 10 );
			value /= 10;
			padding--;
		} while ( value > 0 );

		while ( padding-- > 0 ) {
			if ( ptr == endPtr ) {
				*buffer = '\0';
				return buffer;
			}
			*ptr++ = padChar;
		}

		StrType* reverseEnd = ptr - 1;
		while ( start < reverseEnd )
			std::swap( *start++, *reverseEnd-- );

		*ptr = '\0';
		return buffer;
	}

	const StringType& getString() const { return mString; }

	StringType& getString() { return mString; }

	static void readBySeparator( std::string_view buf,
								 std::function<void( std::string_view )> onSepChunkRead,
								 char sep = '\n' );

	static void readBySeparatorStoppable( std::string_view buf,
										  std::function<bool( std::string_view )> onSepChunkRead,
										  char sep = '\n' );

	static void readBySeparator( String::View buf,
								 std::function<void( String::View )> onSepChunkRead,
								 String::StringBaseType sep = L'\n' );

	static void readBySeparatorStoppable( String::View buf,
										  std::function<bool( String::View )> onSepChunkRead,
										  String::StringBaseType sep = L'\n' );

	static size_t countLines( std::string_view text );

	static size_t countLines( String::View text );

	/** Strips any ANSI code found in the string.
	 *	@param str The string to strip
	 */
	static void stripAnsiCodes( std::string& str );

	static void removeExtraSpaces( std::string& str );

  private:
	friend EE_API bool operator==( const String& left, const String& right );
	friend EE_API bool operator<( const String& left, const String& right );

	StringType mString; ///< Internal string of UTF-32 characters
};

/** @relates String
** @brief Overload of == operator to compare two UTF-32 strings
** @param left  Left operand (a string)
** @param right Right operand (a string)
** @return True if both strings are equal
**/
EE_API bool operator==( const String& left, const String& right );

/** @relates String
** @brief Compare with UTF-8 text, decoded as the String constructor of its type decodes it (a
** std::string or std::string_view drops a leading byte order mark, a C string keeps it), without
** allocating. Both operand orders and != follow from these. They are templates so that only a
** String operand selects them: types that merely convert to String, as a string literal does, keep
** comparing with each other as before.
**/
template <typename T>
	requires std::is_same_v<T, String>
bool operator==( const T& left, const std::string& right ) {
	return left.equalsUtf8( right );
}

/** @relates String */
template <typename T>
	requires std::is_same_v<T, String>
bool operator==( const T& left, std::string_view right ) {
	return left.equalsUtf8( right );
}

/** @relates String */
template <typename T>
	requires std::is_same_v<T, String>
bool operator==( const T& left, const char* right ) {
	return right ? left.equalsUtf8( right, false ) : left.empty();
}

/** @relates String
** @brief Overload of != operator to compare two UTF-32 strings
** @param left  Left operand (a string)
** @param right Right operand (a string)
** @return True if both strings are different
**/
EE_API bool operator!=( const String& left, const String& right );

/** @relates String
** @brief Overload of < operator to compare two UTF-32 strings
** @param left  Left operand (a string)
** @param right Right operand (a string)
** @return True if \a left is alphabetically lesser than \a right
**/
EE_API bool operator<( const String& left, const String& right );

/** @relates String
** @brief Overload of > operator to compare two UTF-32 strings
** @param left  Left operand (a string)
** @param right Right operand (a string)
** @return True if \a left is alphabetically greater than \a right
**/
EE_API bool operator>( const String& left, const String& right );

/** @relates String
** @brief Overload of <= operator to compare two UTF-32 strings
** @param left  Left operand (a string)
** @param right Right operand (a string)
** @return True if \a left is alphabetically lesser or equal than \a right
**/
EE_API bool operator<=( const String& left, const String& right );

/** @relates String
** @brief Overload of >= operator to compare two UTF-32 strings
** @param left  Left operand (a string)
** @param right Right operand (a string)
** @return True if \a left is alphabetically greater or equal than \a right
**/
EE_API bool operator>=( const String& left, const String& right );

/** @relates String
** @brief Overload of binary + operator to concatenate two strings
** @param left  Left operand (a string)
** @param right Right operand (a string)
** @return Concatenated string
**/
EE_API String operator+( const String& left, const String& right );

struct TextHints {
	enum Hints {
		None = 0,
		AllAscii = 1 << 0,
		AllLatin1 = 1 << 1,
		NoKerning = 1 << 2,
		StandardLigatures = 1 << 3,
		ContextualAlternates = 1 << 4,
		ContextualLigatures = 1 << 5,
		DiscretionaryLigatures = 1 << 6,
		OpenTypeFeatures = StandardLigatures | ContextualAlternates | ContextualLigatures |
			DiscretionaryLigatures,
	};
};

} // namespace EE

namespace std {

template <> struct hash<EE::String> {
	std::size_t operator()( const EE::String& s ) const noexcept {
		return std::hash<EE::String::StringType>()( s.getString() );
	}
};

} // namespace std

#endif

/**
@class EE::String
EE::String is a utility string class defined mainly for
convenience. It is a Unicode string (implemented using
UTF-32), thus it can store any character in the world
(european, chinese, arabic, hebrew, etc.).
It automatically handles conversions from/to UTF-8 and
wide strings, so that you can work with standard string
classes and still be compatible with functions taking a
EE::String.
@code
EE::String s;
std::string s1 = s;  // automatically converted to UTF-8 string
String s2 = s; // automatically converted to wide string
s = "hello";         // automatically converted from UTF-8 string
s = L"hello";        // automatically converted from wide string
s += 'a';            // automatically converted from UTF-8 string
s += L'a';           // automatically converted from wide string
@endcode

EE::String defines the most important functions of the
standard std::string class: removing, random access, iterating,
appending, comparing, etc. However it is a simple class
provided for convenience, and you may have to consider using
a more optimized class if your program requires complex string
handling. The automatic conversion functions will then take
care of converting your string to EE::String whenever EE
requires it.

Please note that EE also defines a low-level, generic
interface for Unicode handling, see the EE::Utf classes.

All credits to Laurent Gomila, i just modified and expanded a little bit the implementation.
*/
