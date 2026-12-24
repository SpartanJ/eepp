#ifndef SETTINGSACTIONS_HPP
#define SETTINGSACTIONS_HPP

#include <eepp/core/string.hpp>
#include <eepp/network/http.hpp>
#include <eepp/scene/mainthreadlifetime.hpp>
#include <eepp/ui/css/stylesheetlength.hpp>

using namespace EE;
using namespace EE::Network;
using namespace EE::Scene;
using namespace EE::UI;
using namespace EE::UI::CSS;

namespace ecode {

class App;

class SettingsActions {
  public:
	explicit SettingsActions( App* app );

	void checkForUpdates( bool fromStartup = false );

	void aboutEcode();

	void ecodeSource();

	void setUIFontSize( const StyleSheetLength& size );

	void setEditorFontSize( const StyleSheetLength& size );

	void setTerminalFontSize( const StyleSheetLength& size );

	void setUIPanelFontSize( const StyleSheetLength& size );

	void setScreenshotSavePath();

  private:
	App* mApp{ nullptr };
	MainThreadLifetime<SettingsActions> mLifetime;

	String i18n( const std::string& key, const String& def );

	void checkForUpdatesResponse( Http::Response&& response, bool fromStartup );
};

} // namespace ecode

#endif
