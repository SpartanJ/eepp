#pragma once

#include <eepp/ui/colorschemepreferences.hpp>
#include <eepp/ui/doc/syntaxcolorscheme.hpp>
#include <initializer_list>

using namespace EE::UI::Doc;

namespace ecode {

class ColorSchemeTranslator {
  public:
	static std::string fromSyntaxColorScheme( const SyntaxColorScheme& colorScheme );

	static EE::UI::ColorSchemePreference
	getColorSchemePreference( const SyntaxColorScheme& colorScheme );

  private:
	static double contrastRatio( const Color& foreground, const Color& background );
	static double minContrast( const Color& foreground, std::initializer_list<Color> backgrounds );
	static Color ensureTextContrast( Color foreground, std::initializer_list<Color> backgrounds );
};

} // namespace ecode
