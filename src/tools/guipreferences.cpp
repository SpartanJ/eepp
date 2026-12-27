#include "guipreferences.hpp"

#include <eepp/graphics/fontfamily.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/system/inifile.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/tools/fileassociationssettings.hpp>
#include <eepp/ui/tools/uifontpickerdialog.hpp>
#include <eepp/ui/tools/uisettingspanel.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uispinbox.hpp>
#include <eepp/ui/uithememanager.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::Tools;
using namespace EE::Window;

namespace {

constexpr auto MonitorRefreshRate = ContextSettings::FrameRateLimitScreenRefreshRate;
constexpr std::array<Uint32, 5> MultisampleLevels{ 0, 2, 4, 8, 16 };
constexpr const char* UIFontName = "tools-ui-font";
constexpr const char* FallbackFontName = "tools-fallback-font";

const auto& rendererVersions() {
	static const auto versions = Renderer::getAvailableGraphicsLibraryVersions();
	return versions;
}

void setFallback( FontService& service, const FontPtr& font ) {
	const auto& fonts = service.getFallbackFonts();
	if ( fonts.size() == 1 && fonts.front() == font )
		return;
	while ( !fonts.empty() )
		service.removeFallbackFont( fonts.back().get() );
	service.addFallbackFont( font );
}

} // namespace

void GuiPreferences::load( IniFile& ini, bool newProfile ) {
	mUIFont = { ini.getValue( "appearance", "ui_font" ),
				static_cast<Uint32>( ini.getValueU( "appearance", "ui_font_face", 0 ) ) };
	mFallbackFont = {
		ini.getValue( "appearance", "fallback_font" ),
		static_cast<Uint32>( ini.getValueU( "appearance", "fallback_font_face", 0 ) ) };
	const auto size = ini.getValueF( "appearance", "ui_font_size", 0 );
	if ( size >= 6 && size <= 72 )
		mFontSize = static_cast<Float>( size );
	const auto density = ini.getValueF( "appearance", "pixel_density", 0 );
	if ( density > 0 && density <= 6 )
		mDensity = static_cast<Float>( density );
	mScaleMode = newProfile ? EE::Window::Window::getNewProfilePixelDensityMode()
							: EE::Window::Window::pixelDensityModeFromString(
								  ini.getValue( "appearance", "pixel_density_mode" ) );
	mDisplayScales = EE::Window::Window::loadDisplayDensityOverrides( ini );
	const auto hinting = ini.getValueI( "appearance", "font_hinting", 2 );
	if ( hinting >= 0 && hinting <= 2 )
		mHinting = static_cast<FontHinting>( hinting );
	const auto antialiasing = ini.getValueI( "appearance", "font_antialiasing", 1 );
	if ( antialiasing >= 0 && antialiasing <= 2 )
		mAntialiasing = static_cast<FontAntialiasing>( antialiasing );
	mColorScheme = ColorSchemePreferences::fromStringExt(
		ini.getValue( "appearance", "color_scheme", "system" ) );
	mTheme = ini.getValue( "appearance", "ui_theme" );
	mVSync = ini.getValueB( "renderer", "vsync", false );
	const auto fps = ini.getValueI( "renderer", "frame_rate_limit", MonitorRefreshRate );
	if ( fps >= 0 && fps <= 1000 )
		mFrameRateLimit = fps;
	const auto renderer = ini.getValue( "renderer", "version" );
	for ( auto version : rendererVersions() ) {
		if ( renderer == Renderer::graphicsLibraryVersionToString( version ) ) {
			mRenderer = version;
			break;
		}
	}
	const auto samples = ini.getValueU( "renderer", "multisamples", 0 );
	if ( std::find( MultisampleLevels.begin(), MultisampleLevels.end(), samples ) !=
		 MultisampleLevels.end() )
		mMultisamples = samples;
}

void GuiPreferences::save( IniFile& ini ) const {
	ini.setValue( "appearance", "ui_font", mUIFont.path );
	ini.setValueU( "appearance", "ui_font_face", mUIFont.faceIndex );
	ini.setValue( "appearance", "fallback_font", mFallbackFont.path );
	ini.setValueU( "appearance", "fallback_font_face", mFallbackFont.faceIndex );
	ini.setValueF( "appearance", "ui_font_size", mFontSize );
	ini.setValueF( "appearance", "pixel_density", mDensity );
	ini.setValue( "appearance", "pixel_density_mode",
				  EE::Window::Window::pixelDensityModeToString( mScaleMode ) );
	EE::Window::Window::saveDisplayDensityOverrides( ini, mDisplayScales );
	ini.setValueI( "appearance", "font_hinting", static_cast<int>( mHinting ) );
	ini.setValueI( "appearance", "font_antialiasing", static_cast<int>( mAntialiasing ) );
	ini.setValue( "appearance", "color_scheme", ColorSchemePreferences::toString( mColorScheme ) );
	ini.setValue( "appearance", "ui_theme", mTheme );
	ini.setValueB( "renderer", "vsync", mVSync );
	ini.setValueI( "renderer", "frame_rate_limit", mFrameRateLimit );
	ini.setValue( "renderer", "version", Renderer::graphicsLibraryVersionToString( mRenderer ) );
	ini.setValueU( "renderer", "multisamples", mMultisamples );
}

void GuiPreferences::configureWindow( WindowSettings& settings ) const {
	const Float environmentDensity = PixelDensity::getEnvironmentPixelDensity();
	settings.PixelDensity = environmentDensity > 0.f ? environmentDensity : mDensity;
	settings.DensityMode = mScaleMode;
	settings.DensityOverrides = mDisplayScales;
}

ContextSettings GuiPreferences::contextSettings() const {
	return ContextSettings::desktop2D( mVSync, mFrameRateLimit, mMultisamples, mRenderer );
}

std::unique_ptr<UIApplication>
GuiPreferences::createApplication( const WindowSettings& window,
								   const UIApplication::Settings& settings,
								   const std::function<void()>& save ) {
	auto app = std::make_unique<UIApplication>( window, settings, contextSettings() );
	if ( app->getUI() || ( !mVSync && !mMultisamples && mRenderer == GLv_default ) )
		return app;
	app.reset();
	mVSync = false;
	mMultisamples = 0;
	mRenderer = GLv_default;
	app = std::make_unique<UIApplication>( window, settings, contextSettings() );
	if ( app->getUI() ) {
		Log::warning( "Could not start with the selected renderer settings. Restored renderer "
					  "defaults." );
		save();
	}
	return app;
}

Float GuiPreferences::fontSize( UISceneNode& scene ) const {
	return mFontSize > 0
			   ? mFontSize
			   : scene.getUIThemeManager()->getDefaultFontSize() / scene.getPixelDensity();
}

void GuiPreferences::applyFontSize( UISceneNode& scene ) const {
	const auto current = scene.makeCurrent();
	scene.applyDefaultFont( nullptr, mFontSize * scene.getPixelDensity() );
}

bool GuiPreferences::applyFont( UISceneNode& scene, const FontChoice& choice, bool fallback ) {
	const auto current = scene.makeCurrent();
	auto& scope = *scene.getResourceScope();
	const auto* name = fallback ? FallbackFontName : UIFontName;
	auto previous = scope.findFont( name );
	auto font = FontTrueType::New( name, scope );
	if ( !font->loadFromFile( choice.path, choice.faceIndex ) ) {
		if ( previous ) {
			scope.publishLocalFont( name, previous );
			if ( fallback )
				setFallback( scope.getFontService(), previous );
		} else {
			scope.eraseLocal( ResourceKey( name ) );
		}
		return false;
	}
	if ( fallback ) {
		setFallback( defaultResourceScope().getFontService(), font );
		setFallback( scope.getFontService(), font );
		scene.invalidateDraw();
	} else {
		FontFamily::loadFromRegular( font.get() );
		scene.applyDefaultFont( font.get(), fontSize( scene ) * scene.getPixelDensity() );
	}
	return true;
}

void GuiPreferences::apply( UIApplication& app, const std::string& themesPath ) {
	auto& scene = *app.getUI();
	app.setUserThemesPath( themesPath );
	app.setColorSchemePreference( mColorScheme );
	app.setUITheme( mTheme );
	scene.setFontRendering( mHinting, mAntialiasing );
	if ( mFontSize > 0 )
		applyFontSize( scene );
	if ( !mUIFont.path.empty() )
		applyFont( scene, mUIFont, false );
	if ( !mFallbackFont.path.empty() )
		applyFont( scene, mFallbackFont, true );
}

void GuiPreferences::applyToSecondary( UISceneNode& scene, UISceneNode& primary ) const {
	auto current = scene.makeCurrent();
	auto* window = scene.getWindow();
	auto* primaryWindow = primary.getWindow();
	const auto& overrides = primaryWindow->getDisplayDensityOverrides();
	const auto& currentOverrides = window->getDisplayDensityOverrides();
	for ( auto it = currentOverrides.begin(); it != currentOverrides.end(); ) {
		const auto& key = ( it++ )->first;
		if ( !overrides.contains( key ) )
			window->setDisplayDensityOverride( key, 0.f );
	}
	for ( const auto& [key, density] : overrides ) {
		const auto found = currentOverrides.find( key );
		if ( found == currentOverrides.end() || found->second != density )
			window->setDisplayDensityOverride( key, density );
	}
	window->setPixelDensityMode( primaryWindow->getPixelDensityMode() );
	window->setPixelDensityOverride( primaryWindow->getPixelDensityOverride() );
	window->setFrameRateLimit( mFrameRateLimit );
	scene.setFontRendering( mHinting, mAntialiasing );
	if ( mFontSize > 0 || !mUIFont.path.empty() )
		scene.applyDefaultFont( primary.getUIThemeManager()->getDefaultFont(),
								fontSize( primary ) * scene.getPixelDensity() );
	auto fallback = primary.getResourceScope()->findFont( FallbackFontName );
	if ( fallback )
		setFallback( scene.getResourceScope()->getFontService(), fallback );
}

void GuiPreferences::openFontPicker( UISettingsPanel& panel, UISceneNode& appScene, bool fallback,
									 const std::function<void()>& save ) {
	const auto current = panel.getUISceneNode()->makeCurrent();
	auto* scene = &appScene;
	const auto& choice = fallback ? mFallbackFont : mUIFont;
	const Uint32 flags =
		UIFontPickerDialog::ShowStyle | ( fallback ? 0 : UIFontPickerDialog::ShowSize );
	auto* dialog = UIFontPickerDialog::New( flags );
	dialog->setTitle( scene->i18n( "select_font", "Select Font" ) );
	dialog->setCloseShortcut( KEY_ESCAPE );
	if ( !choice.path.empty() ) {
		dialog->setSelectedFont( choice.path, choice.faceIndex );
	} else {
		auto* font = fallback ? scene->getResourceScope()->findFont( "DroidSansFallbackFull" ).get()
							  : scene->getUIThemeManager()->getDefaultFont();
		const auto path = FontTrueType::filePathOf( font );
		if ( !path.empty() )
			dialog->setSelectedFont( path, static_cast<FontTrueType*>( font )->getFaceIndex() );
	}
	if ( !fallback ) {
		auto selection = dialog->getSelection();
		selection.size = static_cast<Uint32>( std::lround( fontSize( *scene ) ) );
		dialog->setSelection( selection );
	}
	dialog->setOnFontPicked(
		[this, scene, &panel, fallback, save]( const UIFontSelection& selection ) {
			if ( selection.font.path.empty() )
				return;
			FontChoice picked{ selection.font.path, selection.font.faceIndex };
			// Keep the old font alive until the secondary windows have adopted the new font.
			auto previous =
				scene->getResourceScope()->findFont( fallback ? FallbackFontName : UIFontName );
			if ( !applyFont( *scene, picked, fallback ) )
				return;
			if ( fallback ) {
				mFallbackFont = std::move( picked );
			} else {
				mUIFont = std::move( picked );
				mFontSize = std::clamp<Float>( selection.size, 6, 72 );
				applyFontSize( *scene );
				if ( auto* row = panel.find<UIWidget>( "setting_uiFontSize" ) )
					if ( auto* spin = row->find<UISpinBox>( "setting_control_widget" ) )
						spin->setValue( mFontSize );
			}
			save();
		} );
	dialog->center();
	dialog->show();
}

void GuiPreferences::addSettings( UISettingsPanel& panel, UIApplication& app,
								  const std::string& applicationName,
								  const std::function<void()>& save ) {
	auto* scene = app.getUI();
	FileAssociationsSettings::addLauncherTo( &panel, applicationName );
	panel.addCategory( "appearance.theme", scene->i18n( "appearance", "Appearance" ),
					   scene->i18n( "theme", "Theme" ) );
	panel.addUIThemeSettings( "appearance.theme", app, [this, &app, save] {
		mColorScheme = app.getColorSchemePreference();
		mTheme = app.getUITheme();
		save();
	} );

	panel.addCategory( "appearance.fonts", scene->i18n( "appearance", "Appearance" ),
					   scene->i18n( "fonts_and_scale", "Fonts & Scale" ) );
	const auto chooseFont = scene->i18n( "choose_font", "Choose Font…" );
	panel.addAction(
		{ "uiFont", "appearance.fonts",
		  scene->i18n( "ui_font_and_size_ellipsis", "UI Font & Size…" ),
		  scene->i18n( "ui_font_desc", "Choose the proportional font used by the interface." ) },
		chooseFont, [this, &panel, scene, save] { openFontPicker( panel, *scene, false, save ); } );
	panel.addAction(
		{ "fallbackFont", "appearance.fonts",
		  scene->i18n( "fallback_font_ellipsis", "Fallback Font…" ),
		  scene->i18n( "fallback_font_desc", "Choose the font used for missing glyphs." ) },
		chooseFont, [this, &panel, scene, save] { openFontPicker( panel, *scene, true, save ); } );
	panel.addFloat(
		{ "uiFontSize", "appearance.fonts", scene->i18n( "ui_font_size", "UI Font Size" ),
		  scene->i18n( "ui_font_size_desc", "Set the font size used by the application UI." ) },
		6, 72, 0.5, [this, scene] { return fontSize( *scene ); },
		[this, scene, save]( double value ) {
			if ( mFontSize == value )
				return;
			mFontSize = static_cast<Float>( value );
			applyFontSize( *scene );
			save();
		} );
	panel.addUIScaleSettings( "appearance.fonts", app.getWindow(), mDensity, mScaleMode, save,
							  &mDisplayScales );
	panel.addChoice(
		{ "fontHinting", "appearance.fonts", scene->i18n( "ui_font_hint", "Font Hinting" ),
		  scene->i18n( "ui_font_hint_desc", "Control glyph alignment to the pixel grid." ) },
		{ scene->i18n( "none", "None" ), scene->i18n( "slight", "Slight" ),
		  scene->i18n( "full", "Full" ) },
		[this] { return static_cast<size_t>( mHinting ); },
		[this, scene, save]( size_t selected ) {
			mHinting = static_cast<FontHinting>( selected );
			scene->setFontRendering( mHinting, mAntialiasing );
			save();
		} );
	panel.addChoice(
		{ "fontAntialiasing", "appearance.fonts",
		  scene->i18n( "ui_font_antialiasing", "Font Anti-Aliasing" ),
		  scene->i18n( "ui_font_antialiasing_desc", "Choose how glyph edges are smoothed." ) },
		{ scene->i18n( "none", "None" ), scene->i18n( "grayscale", "Grayscale" ),
		  scene->i18n( "subpixel", "Subpixel" ) },
		[this] { return static_cast<size_t>( mAntialiasing ); },
		[this, scene, save]( size_t selected ) {
			mAntialiasing = static_cast<FontAntialiasing>( selected );
			scene->setFontRendering( mHinting, mAntialiasing );
			save();
		} );
	addRendererSettings( panel, app, save );
}

void GuiPreferences::addRendererSettings( UISettingsPanel& panel, UIApplication& app,
										  const std::function<void()>& save ) {
	auto* scene = app.getUI();
	panel.addCategory( "window.renderer", scene->i18n( "window", "Window" ),
					   scene->i18n( "renderer", "Renderer" ) );
	panel.addBool( { "vsync", "window.renderer", scene->i18n( "vsync", "VSync" ),
					 scene->i18n( "vsync_desc",
								  "Synchronize rendering with the display. Restart required." ) },
				   &mVSync, [save]( bool ) { save(); } );
	const auto monitor = scene->i18n( "monitor_refresh_rate", "Monitor Refresh Rate" );
	const auto unlimited = scene->i18n( "unlimited", "Unlimited" );
	panel.addEditableChoice(
		{ "frameRateLimit", "window.renderer",
		  scene->i18n( "frame_rate_limit", "Frame Rate Limit" ),
		  scene->i18n( "frame_rate_limit_desc", "Limit rendered frames per second, follow the "
												"monitor refresh rate, or disable the limit." ) },
		{ monitor, unlimited, "30", "60", "75", "120", "144", "165", "240" },
		[this, monitor, unlimited] {
			if ( mFrameRateLimit == MonitorRefreshRate )
				return monitor;
			if ( mFrameRateLimit == 0 )
				return unlimited;
			return String( String::toString( mFrameRateLimit ) );
		},
		[this, window = app.getWindow(), monitor, unlimited, save]( const String& selection ) {
			Int32 limit = 0;
			if ( selection == monitor )
				limit = MonitorRefreshRate;
			else if ( selection != unlimited &&
					  ( !String::fromString( limit, selection ) || limit < 0 || limit > 1000 ) )
				return false;
			mFrameRateLimit = limit;
			window->setFrameRateLimit( limit );
			save();
			return true;
		} );
	std::vector<String> names{ scene->i18n( "default", "Default" ) };
	for ( auto version : rendererVersions() )
		names.emplace_back( Renderer::graphicsLibraryVersionToString( version ) );
	panel.addChoice(
		{ "rendererVersion", "window.renderer",
		  scene->i18n( "ui_renderer_version", "Renderer Version" ),
		  scene->i18n( "ui_renderer_version_desc", "Select the graphics API. Restart required." ) },
		std::move( names ),
		[this] {
			const auto& versions = rendererVersions();
			const auto found = std::find( versions.begin(), versions.end(), mRenderer );
			return found == versions.end() ? size_t{ 0 }
										   : static_cast<size_t>( found - versions.begin() + 1 );
		},
		[this, save]( size_t selected ) {
			mRenderer = selected == 0 ? GLv_default : rendererVersions()[selected - 1];
			save();
		} );
	panel.addChoice(
		{ "multisamples", "window.renderer",
		  scene->i18n( "ui_multisamples_level", "Multisample Anti-Aliasing Level" ),
		  scene->i18n( "ui_multisamples_level_desc",
					   "Set renderer multisampling. Restart required." ) },
		{ "0", "2", "4", "8", "16" },
		[this] {
			return static_cast<size_t>(
				std::find( MultisampleLevels.begin(), MultisampleLevels.end(), mMultisamples ) -
				MultisampleLevels.begin() );
		},
		[this, save]( size_t selected ) {
			mMultisamples = MultisampleLevels[selected];
			save();
		} );
}
