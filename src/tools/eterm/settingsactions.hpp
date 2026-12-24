#pragma once

#include <eepp/config.hpp>
#include <string>

namespace EE::Graphics {

class Font;

} // namespace EE::Graphics

namespace EE::UI {

class UIWindow;

} // namespace EE::UI

using namespace EE;
using namespace EE::Graphics;
using namespace EE::UI;

namespace eterm {

class App;

class SettingsActions {
  public:
	explicit SettingsActions( App* app );

	void showSettings( const std::string& category = {} );

	void closeSettings();

	void refreshQuakeShortcutLabels();

	void openFontPicker( bool uiFont, bool fallbackFont = false );

	void setUIFontSize( Float size );

	void setTerminalFontSize( Float size );

	/** UI font (when not null) and size in dp, for new and existing text. */
	void applyUIFont( Font* font, Float sizeDp );

	/** Applies the hinting and anti-aliasing settings to every font, live. */
	void applyFontRendering();

  private:
	App* mApp{ nullptr };
	UIWindow* mSettingsWindow{ nullptr };
};

} // namespace eterm
