#ifndef EEMIX_GUIPREFERENCES_HPP
#define EEMIX_GUIPREFERENCES_HPP

#include <eepp/graphics/font.hpp>
#include <eepp/ui/colorschemepreferences.hpp>
#include <eepp/window/window.hpp>
#include <functional>

namespace EE::System {
class IniFile;
}

namespace EE::UI {
class UIApplication;
class UISceneNode;
namespace Tools {
class UISettingsPanel;
}
} // namespace EE::UI

namespace EEMix {

class GuiPreferences {
  public:
	void load( EE::System::IniFile& ini, bool newProfile );
	void save( EE::System::IniFile& ini ) const;
	void configureWindow( EE::Window::WindowSettings& settings ) const;
	EE::Window::ContextSettings contextSettings() const;
	void useDefaultRenderer();
	void apply( EE::UI::UIApplication& app, const std::string& themesPath );
	void applyToSecondary( EE::UI::UISceneNode& scene, EE::UI::UISceneNode& primary ) const;
	void addSettings( EE::UI::Tools::UISettingsPanel& panel, EE::UI::UIApplication& app,
					  const std::function<void()>& save );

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
	bool applyFont( EE::UI::UISceneNode& scene, const FontChoice& choice, bool fallback );
	void openFontPicker( EE::UI::Tools::UISettingsPanel& panel, bool fallback,
						 const std::function<void()>& save );
	void addRendererSettings( EE::UI::Tools::UISettingsPanel& panel, EE::UI::UIApplication& app,
							  const std::function<void()>& save );
};

} // namespace EEMix

#endif
