#ifndef EE_TOOLS_GUIPREFERENCES_HPP
#define EE_TOOLS_GUIPREFERENCES_HPP

#include <eepp/graphics/font.hpp>
#include <eepp/ui/colorschemepreferences.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/window/window.hpp>
#include <functional>
#include <memory>

namespace EE::System {
class IniFile;
}

namespace EE::UI {
class UISceneNode;
namespace Tools {
class UISettingsPanel;
}
} // namespace EE::UI

/** The interface settings that the desktop tools share: theme, fonts, scale and renderer. */
class GuiPreferences {
  public:
	void load( EE::System::IniFile& ini, bool newProfile );
	void save( EE::System::IniFile& ini ) const;
	void configureWindow( EE::Window::WindowSettings& settings ) const;
	/** Creates the application with the chosen renderer. If that fails, it restores the default
	 * renderer settings, calls save and tries once more. */
	std::unique_ptr<EE::UI::UIApplication>
	createApplication( const EE::Window::WindowSettings& window,
					   const EE::UI::UIApplication::Settings& settings,
					   const std::function<void()>& save );
	void apply( EE::UI::UIApplication& app, const std::string& themesPath );
	void applyToSecondary( EE::UI::UISceneNode& scene, EE::UI::UISceneNode& primary ) const;
	/** The panel can be in any window of the application. The save callback runs after each change,
	 * and has to call applyToSecondary() for the secondary windows. */
	void addSettings( EE::UI::Tools::UISettingsPanel& panel, EE::UI::UIApplication& app,
					  const std::string& applicationName, const std::function<void()>& save );

  private:
	struct FontChoice {
		std::string path;
		EE::Uint32 faceIndex{};
	};

	FontChoice mUIFont, mFallbackFont;
	std::string mTheme;
	EE::Window::DisplayDensityOverrides mDisplayScales;
	EE::Int32 mFrameRateLimit{ EE::Window::ContextSettings::FrameRateLimitScreenRefreshRate };
	EE::Graphics::GraphicsLibraryVersion mRenderer{ EE::Graphics::GLv_default };
	EE::Uint32 mMultisamples{};
	EE::Float mDensity{};
	EE::Float mFontSize{};
	EE::Window::PixelDensityMode mScaleMode{ EE::Window::PixelDensityMode::Default };
	EE::Graphics::FontHinting mHinting{ EE::Graphics::FontHinting::Full };
	EE::Graphics::FontAntialiasing mAntialiasing{ EE::Graphics::FontAntialiasing::Grayscale };
	EE::UI::ColorSchemeExtPreference mColorScheme{ EE::UI::ColorSchemeExtPreference::System };
	bool mVSync{};

	EE::Float fontSize( EE::UI::UISceneNode& scene ) const;
	void applyFontSize( EE::UI::UISceneNode& scene ) const;
	bool applyFont( EE::UI::UISceneNode& scene, const FontChoice& choice, bool fallback );
	EE::Window::ContextSettings contextSettings() const;
	void openFontPicker( EE::UI::Tools::UISettingsPanel& panel, EE::UI::UISceneNode& scene,
						 bool fallback, const std::function<void()>& save );
	void addRendererSettings( EE::UI::Tools::UISettingsPanel& panel, EE::UI::UIApplication& app,
							  const std::function<void()>& save );
};

#endif
