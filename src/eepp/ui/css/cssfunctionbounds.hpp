#ifndef EE_UI_CSS_CSSFUNCTIONBOUNDS_HPP
#define EE_UI_CSS_CSSFUNCTIONBOUNDS_HPP

#include <eepp/config.hpp>
#include <string>
#include <string_view>

namespace EE { namespace UI { namespace CSS {

/** Internal: finds, quotes and unquotes the parts of a CSS value, as functions such as var() and
 * quoted strings, which hold text, delimit them. */
struct EE_API CSSFunctionBounds {
	/** The position of the parenthesis that closes the function whose name starts at start, as
	 * var(--a, "x)y") has it: parentheses inside quoted strings, escapes included, do not count.
	 * std::string::npos when it is not closed. */
	static std::string::size_type findFunctionEnd( const std::string& value,
												   std::string::size_type start ) {
		int depth = 0;
		char quote = 0;
		for ( std::string::size_type i = start; i < value.size(); ++i ) {
			const char c = value[i];
			if ( quote ) {
				if ( c == '\\' )
					++i;
				else if ( c == quote )
					quote = 0;
			} else if ( c == '"' || c == '\'' ) {
				quote = c;
			} else if ( c == '(' ) {
				++depth;
			} else if ( c == ')' && --depth == 0 ) {
				return i;
			}
		}
		return std::string::npos;
	}

	/** The position of the first function called name, such as "var(", at or after from and outside
	 * quoted strings, which hold text. from must not be inside a quoted string. std::string::npos
	 * when there is none. */
	static std::string::size_type findFunction( const std::string& value, std::string_view name,
												std::string::size_type from = 0 ) {
		char quote = 0;
		for ( std::string::size_type i = from; i < value.size(); ++i ) {
			const char c = value[i];
			if ( quote ) {
				if ( c == '\\' )
					++i;
				else if ( c == quote )
					quote = 0;
			} else if ( c == '"' || c == '\'' ) {
				quote = c;
			} else if ( value.compare( i, name.size(), name ) == 0 ) {
				return i;
			}
		}
		return std::string::npos;
	}

	/** Whether value is one quoted string, escapes included, from its first character to its last.
	 */
	static bool isWholeQuoted( std::string_view value ) {
		if ( value.size() < 2 || ( value.front() != '"' && value.front() != '\'' ) )
			return false;
		std::string_view::size_type i = 1;
		while ( i < value.size() && value[i] != value.front() )
			i += value[i] == '\\' ? 2 : 1;
		return i == value.size() - 1;
	}

	/** Replaces every from outside quoted strings, which hold text, with to. */
	static bool replaceOutsideQuotes( std::string& value, std::string_view from,
									  std::string_view to ) {
		if ( from.empty() )
			return false;
		bool replaced = false;
		char quote = 0;
		std::string::size_type i = 0;
		while ( i < value.size() ) {
			const char c = value[i];
			if ( quote ) {
				if ( c == '\\' )
					++i;
				else if ( c == quote )
					quote = 0;
			} else if ( value.compare( i, from.size(), from ) == 0 ) {
				// Past the replacement, which is not searched again; after an erasure, what
				// followed the match is at the same index.
				value.replace( i, from.size(), to );
				i += to.size();
				replaced = true;
				continue;
			} else if ( c == '"' || c == '\'' ) {
				quote = c;
			}
			++i;
		}
		return replaced;
	}

	/** text as a CSS string: in double quotes, its backslashes and double quotes escaped, so that
	 * unquoting it (see unquoteString()) gives text back. */
	static std::string quoteString( std::string_view text ) {
		std::string quoted;
		quoted.reserve( text.size() + 2 );
		quoted += '"';
		for ( const char c : text ) {
			if ( c == '\\' || c == '"' )
				quoted += '\\';
			quoted += c;
		}
		quoted += '"';
		return quoted;
	}

	/** The text of a quoted CSS string, without its quotes and its escapes resolved: a backslash
	 * and one to six hex digits (and a space after them) is that code point, a backslash before a
	 * new line is a line continuation, and before any other character, that character. */
	static std::string unquoteString( std::string_view quoted ) {
		std::string text;
		if ( quoted.size() < 2 )
			return text;
		const std::string_view body( quoted.substr( 1, quoted.size() - 2 ) );
		text.reserve( body.size() );
		const auto isHex = []( char c ) {
			return ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'f' ) || ( c >= 'A' && c <= 'F' );
		};
		for ( std::string_view::size_type i = 0; i < body.size(); ++i ) {
			const char c = body[i];
			if ( c != '\\' || i + 1 >= body.size() ) {
				text += c;
				continue;
			}
			const char next = body[++i];
			if ( next == '\n' )
				continue;
			if ( !isHex( next ) ) {
				text += next;
				continue;
			}
			char32_t codePoint = 0;
			std::string_view::size_type digits = 0;
			while ( i < body.size() && digits < 6 && isHex( body[i] ) ) {
				const char h = body[i++];
				codePoint = codePoint * 16 + ( h <= '9' ? h - '0' : ( h | 0x20 ) - 'a' + 10 );
				++digits;
			}
			if ( i < body.size() && ( body[i] == ' ' || body[i] == '\t' || body[i] == '\n' ) )
				++i;
			--i;
			if ( codePoint == 0 || codePoint > 0x10FFFF ||
				 ( codePoint >= 0xD800 && codePoint <= 0xDFFF ) )
				codePoint = 0xFFFD;
			// As UTF-8.
			if ( codePoint < 0x80 ) {
				text += static_cast<char>( codePoint );
			} else if ( codePoint < 0x800 ) {
				text += static_cast<char>( 0xC0 | ( codePoint >> 6 ) );
				text += static_cast<char>( 0x80 | ( codePoint & 0x3F ) );
			} else if ( codePoint < 0x10000 ) {
				text += static_cast<char>( 0xE0 | ( codePoint >> 12 ) );
				text += static_cast<char>( 0x80 | ( ( codePoint >> 6 ) & 0x3F ) );
				text += static_cast<char>( 0x80 | ( codePoint & 0x3F ) );
			} else {
				text += static_cast<char>( 0xF0 | ( codePoint >> 18 ) );
				text += static_cast<char>( 0x80 | ( ( codePoint >> 12 ) & 0x3F ) );
				text += static_cast<char>( 0x80 | ( ( codePoint >> 6 ) & 0x3F ) );
				text += static_cast<char>( 0x80 | ( codePoint & 0x3F ) );
			}
		}
		return text;
	}
};

}}} // namespace EE::UI::CSS

#endif
