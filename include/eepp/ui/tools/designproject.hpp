#ifndef EE_UI_TOOLS_DESIGNPROJECT_HPP
#define EE_UI_TOOLS_DESIGNPROJECT_HPP

#include <eepp/core/containers.hpp>
#include <eepp/core/small_vector.hpp>
#include <eepp/math/size.hpp>
#include <eepp/network/uri.hpp>
#include <string>

namespace EE { namespace UI { namespace Tools {

/** Parsed contents of a <uiproject> manifest, with every path already resolved. A plain value: it
 * does not observe files or keep any preview state. */
struct EE_API DesignProject {
	using URI = Network::URI;

	/** Resource declarations. Fonts and images can be files or directories. */
	struct EE_API Resources {
		SmallVector<std::string, 2> fonts;
		SmallVector<std::string, 2> images;
		SmallVector<std::string, 2> themes;
		UnorderedMap<std::string, std::string> replacements;

		bool operator==( const Resources& other ) const;

		bool operator!=( const Resources& other ) const { return !( *this == other ); }

		/** Appends the other declarations. Its widget replacements take precedence. */
		void append( const Resources& other );
	};

	SmallVector<URI, 4> layouts;
	SmallVector<URI, 2> styles;
	/** Declared layout directories. Their XML files are already listed in layouts. */
	SmallVector<std::string, 2> layoutFolders;
	Resources resources;
	Math::Sizef viewport;

	/** Parses a manifest whose relative paths are resolved against uri. Lists the declared layout
	 * directories. On failure project is unspecified and error describes the problem. */
	static bool parse( const URI& uri, const std::string& xml, DesignProject& project,
					   std::string& error );
};

}}} // namespace EE::UI::Tools

#endif
