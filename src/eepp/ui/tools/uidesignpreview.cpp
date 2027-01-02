#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/textureatlasloader.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/tools/designpreviewcontroller.hpp>
#include <eepp/ui/tools/uidesignpreview.hpp>
#include <eepp/ui/uiiconthememanager.hpp>
#include <eepp/ui/uiroot.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>
#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

using namespace EE::Graphics;
using namespace EE::System;

namespace EE { namespace UI { namespace Tools {
namespace {

class PreviewScene : public UISceneNode {
  public:
	explicit PreviewScene( EE::Window::Window* window ) : UISceneNode( window, false ) {}

	void clearDocument() {
		// Drain the close queue without running actions, timers, or scheduled document updates.
		getRoot()->closeAllChildren();
		checkClose();
	}
};

} // namespace

struct UIDesignPreview::Impl {
	SmallVector<UIThemePtr, 2> themes;
	SmallVector<UIThemePtr, 1> retiredBaseThemes;
	UnorderedMap<std::string, std::string> replacements;
	UIThemePtr baseTheme;
	PreviewScene* scene{ nullptr };
	std::unique_ptr<DesignPreviewController> controller;
	Sizef viewport;

	void updateTheme() {
		scene->getUIThemeManager()->setDefaultTheme( themes.empty() ? baseTheme : themes.back() );
	}
};

UIDesignPreview* UIDesignPreview::New() {
	return eeNew( UIDesignPreview, () );
}

UIDesignPreview::UIDesignPreview() :
	UIWidget( "designpreview" ), mImpl( std::make_unique<Impl>() ) {
	setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	setClipType( ClipType::ContentBox );
	auto* host = getUISceneNode();
	mImpl->scene = eeNew( PreviewScene, ( host->getWindow() ) );
	mImpl->scene->setParent( this );
	mImpl->scene->setVisibleBoundsNode( this );
	mImpl->scene->getResourceScope()->importCatalog( defaultResourceScope().getLocalCatalog() );
	mImpl->scene->getUIIconThemeManager()->setFallbackTheme(
		host->getUIIconThemeManager()->getCurrentThemeHandle() );
	mImpl->scene->enableDrawInvalidation();
	updateViewport();
	mImpl->controller.reset( new DesignPreviewController( *this ) );
	subscribeScheduledUpdate();
}

UIDesignPreview::~UIDesignPreview() {
	// The session borrows the view: end it while the view is still complete.
	mImpl->controller.reset();
	// Widgets borrow project theme pointers: destroy the scene before releasing theme handles.
	eeDelete( mImpl->scene );
}

Uint32 UIDesignPreview::getType() const {
	return UI_TYPE_DESIGNPREVIEW;
}

bool UIDesignPreview::isType( const Uint32& type ) const {
	return type == UI_TYPE_DESIGNPREVIEW || UIWidget::isType( type );
}

DesignPreviewController& UIDesignPreview::getController() const {
	return *mImpl->controller;
}

UISceneNode* UIDesignPreview::getPreviewScene() const {
	return mImpl->scene;
}

void UIDesignPreview::setBaseTheme( UIThemePtr theme ) {
	// Old widgets can borrow the previous theme until the next successful document rebuild.
	if ( mImpl->baseTheme && mImpl->baseTheme != theme )
		mImpl->retiredBaseThemes.emplace_back( std::move( mImpl->baseTheme ) );
	mImpl->baseTheme = std::move( theme );
	mImpl->updateTheme();
}

void UIDesignPreview::setViewportSize( Sizef size ) {
	mImpl->viewport = size;
	updateViewport();
}

void UIDesignPreview::scheduledUpdate( const Time& time ) {
	mImpl->controller->update();
	UIWidget::scheduledUpdate( time );
	// Nested scenes are owner-updated and never registered with SceneManager.
	mImpl->scene->update( time );
}

bool UIDesignPreview::loadDocument( const Network::URI& uri, const std::string& xml,
									const SmallVector<StyleSource, 4>& styles, std::string& error,
									bool useThemeStyleSheet,
									const DesignProject::Resources* resources ) {
	error.clear();
	pugi::xml_document document;
	if ( !uri.empty() ) {
		const auto result = document.load_buffer( xml.data(), xml.size(),
												  pugi::parse_default | pugi::parse_ws_pcdata );
		if ( !result ) {
			error = String::format( "Couldn't preview %s: %s (offset %td)", uri.toString().c_str(),
									result.description(), result.offset );
			return false;
		}
	}
	auto context = mImpl->scene->makeCurrent();
	// Retire deferred CSS/images/fonts before replacing the document. Old callbacks are generation
	// guarded.
	mImpl->scene->invalidateAsyncResourceLoads();
	mImpl->scene->beginDocumentNavigation( uri );
	clearDocument();
	if ( resources ) {
		clearResources();
		loadResources( *resources );
	}
	mImpl->scene->setURIFromURL( uri );
	if ( useThemeStyleSheet && mImpl->baseTheme ) {
		const auto& path = mImpl->baseTheme->getStyleSheetPath();
		mImpl->scene->combineStyleSheet( mImpl->baseTheme->getStyleSheet(), false,
										 path.empty() ? Network::URI{}
													  : Network::URI::fromFSPath( path ) );
	}
	for ( const auto& style : styles ) {
		mImpl->scene->combineStyleSheet( style.contents, false,
										 String::hash( style.uri.toString() ), style.uri );
	}
	UIWidgetCreator::ScopedCustomWidgetCallback factory(
		mImpl->scene, [this]( const std::string& name ) -> UIWidget* {
			const auto it = mImpl->replacements.find( name );
			return it == mImpl->replacements.end() ||
						   ( !UIWidgetCreator::isWidgetRegistered( it->second ) &&
							 !UIWidgetCreator::existsCustomWidgetCallback( it->second ) )
					   ? nullptr
					   : UIWidgetCreator::createFromName( it->second );
		} );
	mImpl->scene->loadLayoutNodes( document.first_child(), mImpl->scene->getRoot(),
								   String::hash( uri.toString() ) );
	mImpl->scene->reloadStyle( true, true, true );
	mImpl->scene->invalidateDraw();
	return true;
}

void UIDesignPreview::updateViewport() {
	if ( !mImpl || !mImpl->scene )
		return;
	auto* scene = mImpl->scene;
	scene->setFollowParentSize( !( mImpl->viewport.x > 0 && mImpl->viewport.y > 0 ) );
	if ( !( mImpl->viewport.x > 0 && mImpl->viewport.y > 0 ) ) {
		scene->setScale( 1.f );
		scene->setPosition( 0, 0 );
		return;
	}
	const Sizef available = getPixelsSize();
	const Sizef viewport = mImpl->viewport;
	Float scale = eemin( 1.f, eemin( available.x / viewport.x, available.y / viewport.y ) );
	scene->setPixelsSize( viewport );
	scene->setScale( scale, OriginPoint( OriginPoint::OriginTopLeft ) );
	scene->setPosition( ( available.x - viewport.x * scale ) * .5f,
						( available.y - viewport.y * scale ) * .5f );
}

void UIDesignPreview::onSizeChange() {
	UIWidget::onSizeChange();
	updateViewport();
}

void UIDesignPreview::clearDocument() {
	auto context = mImpl->scene->makeCurrent();
	mImpl->scene->clearDocument();
	mImpl->retiredBaseThemes.clear();
	mImpl->scene->clearFontFaces();
	mImpl->scene->setStyleSheet( CSS::StyleSheet{}, false );
	// Author glyph rules can retain project fonts. Replace the document-owned icon theme while
	// retaining the host's immutable fallback theme.
	auto* icons = mImpl->scene->getUIIconThemeManager();
	if ( auto* theme = icons->getCurrentTheme() )
		icons->remove( theme );
	icons->setCurrentTheme( UIIconTheme::New( "preview-icons" ) );
}

void UIDesignPreview::clearResources() {
	for ( const auto& theme : mImpl->themes )
		mImpl->scene->getUIThemeManager()->remove( theme.get() );
	mImpl->themes.clear();
	mImpl->updateTheme();
	mImpl->scene->getResourceScope()->clearLocal();
	mImpl->replacements.clear();
}

void UIDesignPreview::clear() {
	auto context = mImpl->scene->makeCurrent();
	mImpl->scene->invalidateAsyncResourceLoads();
	mImpl->scene->beginDocumentNavigation( Network::URI{} );
	clearDocument();
	clearResources();
	mImpl->scene->setURI( Network::URI{} );
	setViewportSize( {} );
}

void UIDesignPreview::loadResources( const DesignProject::Resources& resources ) {
	auto loadFont = [this]( const std::string& path ) {
		auto name = FileSystem::fileRemoveExtension( FileSystem::fileNameFromPath( path ) );
		auto font = FontTrueType::New( name, *mImpl->scene->getResourceScope() );
		if ( !font->loadFromFile( path ) )
			mImpl->scene->getResourceScope()->eraseLocalFont( font.get() );
	};
	auto loadImage = [this]( const std::string& path ) {
		auto name = FileSystem::fileRemoveExtension( FileSystem::fileNameFromPath( path ) );
		if ( auto texture = TextureFactory::instance()->loadFromFile( path ) ) {
			mImpl->scene->getResourceScope()->publishLocalDrawable(
				name, TextureRegion::New( std::move( texture ), name ) );
		}
	};
	auto loadPaths = []( const auto& paths, auto supported, auto load ) {
		for ( const auto& path : paths ) {
			if ( FileSystem::isDirectory( path ) ) {
				auto base = path;
				FileSystem::dirAddSlashAtEnd( base );
				for ( const auto& file : FileSystem::filesGetInPath( path ) ) {
					if ( supported( file ) )
						load( base + file );
				}
			} else if ( supported( path ) ) {
				load( path );
			}
		}
	};
	loadPaths( resources.fonts, Font::isFontExtension, loadFont );
	loadPaths(
		resources.images, []( const std::string& path ) { return Image::isImageExtension( path ); },
		loadImage );
	for ( const auto& path : resources.themes ) {
		TextureAtlasLoader loader;
		loader.setResourceScope( mImpl->scene->getResourceScope() );
		loader.loadFromFile( path );
		auto name = FileSystem::fileRemoveExtension( FileSystem::fileNameFromPath( path ) );
		auto theme =
			UITheme::loadFromTextureAtlas( UITheme::New( name, name ), loader.getTextureAtlas() );
		mImpl->scene->getUIThemeManager()->add( theme );
		mImpl->themes.emplace_back( std::move( theme ) );
	}
	mImpl->replacements = resources.replacements;
	mImpl->updateTheme();
}

}}} // namespace EE::UI::Tools
