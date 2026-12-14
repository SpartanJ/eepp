#include "ecode.hpp"

#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiwebview.hpp>
#include <eepp/window/engine.hpp>

#include <eepp/system/fileinfo.hpp>
#include <eepp/system/filesystem.hpp>

namespace ecode {

namespace {

class UIOfflineManual : public UILinearLayout {
  public:
	explicit UIOfflineManual( App& app, std::string root ) :
		UILinearLayout( "offline-manual", UIOrientation::Vertical ),
		mApp( app ),
		mRoot( std::move( root ) ),
		mHome( mRoot.empty() ? URI{} : URI::fromFSPath( mRoot + "index.md" ) ) {
		setId( "ecode-offline-manual" );
		addClass( "offline-manual" );
		setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );

		static constexpr auto layout = (
#include "offlinemanuallayout.xml.hpp"
		);
		app.getUISceneNode()->loadLayoutFromString( layout, this );
		mBack = find<UIPushButton>( "manual-back" );
		mForward = find<UIPushButton>( "manual-forward" );
		auto* home = find<UIPushButton>( "manual-home" );
		mToggle = find<UIPushButton>( "manual-toggle-source" );
		mNotice = find<UITextView>( "manual-notice" );
		mView = find<UIWebView>( "manual-rendered" );
		mSourceHost = find<UILinearLayout>( "manual-source-host" );
		// These properties are state, not layout. Do not reset them on a theme reload.
		mNotice->setVisible( false );
		mSourceHost->setVisible( false );
		mSourceHost->setEnabled( false );
		updateSourceButton();

		mView->setLocalMarkdownEnabled( true );
		mView->setUseCodeEditorForPreCodeBlocks( true );
		mView->getDocumentSceneNode()->setNavigationInterceptorCb(
			[this]( const NavigationRequest& req ) { return followLink( req ); } );
		mView->onNavigationCompleted( [this]( const URI& uri ) {
			mPage = uri;
			mNotice->setVisible( false );
			refreshControls();
			if ( mShowSource )
				updateSource();
		} );
		mView->onNavigationError(
			[this]( const URI&, const std::string& ) { reportUnavailable(); } );

		mBack->onClick( [this]( const MouseEvent* ) { mView->goHistoryBack(); } );
		mForward->onClick( [this]( const MouseEvent* ) { mView->goHistoryForward(); } );
		home->onClick( [this]( const MouseEvent* ) { openPage( mHome ); } );
		mToggle->onClick( [this]( const MouseEvent* ) { setSourceVisible( !mShowSource ); } );
		refreshControls();
		refreshAppearance();
	}

	void openHome() { openPage( mHome ); }

	void refreshAppearance() {
		auto* document = mView->getDocumentSceneNode();
		auto* host = mApp.getUISceneNode();
		const auto preference = host->getColorSchemePreference();
		const auto& hostStyles = host->getStyleSheet();
		if ( mThemeStyleVersion != hostStyles.getVersion() ) {
			mThemeStyleVersion = hostStyles.getVersion();
			CSS::StyleSheet markdownStyles;
			for ( const auto& style : hostStyles.getStyles() ) {
				const auto& selector = style->getSelector().getName();
				if ( selector.find( ".markdown-content" ) != std::string::npos ) {
					markdownStyles.addStyle( style );
				} else if ( selector == ":root" && style->hasVariables() ) {
					markdownStyles.addStyle( std::make_shared<CSS::StyleSheetStyle>(
						selector, CSS::StyleSheetProperties{}, style->getVariables(),
						style->getMediaQueryList() ) );
				}
			}
			mView->setDocumentStyleSheet( markdownStyles );
		}
		if ( document->getColorSchemePreference() != preference ) {
			document->setColorSchemePreference( preference );
			mView->refreshDocumentLayout();
		}
		if ( mSource ) {
			if ( auto* colors = mApp.getCurrentColorScheme();
				 colors && mSource->getColorScheme().getName() != colors->getName() )
				mSource->setColorScheme( *colors );
		}
	}

  private:
	App& mApp;
	std::string mRoot;
	URI mHome;
	URI mPage;
	UIWebView* mView{ nullptr };
	UICodeEditor* mSource{ nullptr };
	UILinearLayout* mSourceHost{ nullptr };
	UIPushButton* mBack{ nullptr };
	UIPushButton* mForward{ nullptr };
	UIPushButton* mToggle{ nullptr };
	UITextView* mNotice{ nullptr };
	bool mShowSource{ false };
	Uint64 mThemeStyleVersion{ 0 };

	void updateSourceButton() {
		mToggle->setText( mShowSource ? mApp.i18n( "manual_contents", "Contents" )
									  : mApp.i18n( "manual_source", "View Source" ) );
		mToggle->setTooltipText(
			mShowSource
				? mApp.i18n( "manual_rendered", "Return to the rendered page" )
				: mApp.i18n( "manual_source_tooltip", "Read this page’s Markdown source" ) );
		mToggle->applyProperty( CSS::StyleSheetProperty(
			"icon", mShowSource ? "icon(file, 17dp)" : "icon(file-code, 17dp)" ) );
	}

	void refreshControls() {
		mBack->setEnabled( mView->canGoBack() );
		mForward->setEnabled( mView->canGoForward() );
		mToggle->setEnabled( !mPage.empty() );
	}

	void reportUnavailable() {
		mNotice->setText( mApp.i18n( "manual_page_unavailable",
									 "This page is not available in the offline manual." ) );
		mNotice->setVisible( true );
		refreshControls();
	}

	bool followLink( const NavigationRequest& req ) {
		URI target = mPage;
		target.resolve( req.uri );
		if ( target.getScheme().empty() && !target.getAuthority().empty() )
			target.setScheme( "https" );
		if ( target.getScheme() == "http" || target.getScheme() == "https" ) {
			Engine::instance()->openURI( target.toString() );
		} else if ( target.getScheme() == "file" && req.method == "GET" ) {
			openPage( target );
		}
		return true;
	}

	void openPage( const URI& uri ) {
		if ( mRoot.empty() || uri.getScheme() != "file" ||
			 uri.getAuthority() != mHome.getAuthority() ) {
			reportUnavailable();
			return;
		}
		const auto path = FileSystem::getCanonicalPath( uri.getFSPath() );
		// mRoot includes the directory separator, so a sibling with the same prefix is excluded.
		if ( !String::startsWith( path, mRoot ) || FileSystem::fileExtension( path ) != "md" ||
			 !FileInfo( path ).isRegularFile() ) {
			reportUnavailable();
			return;
		}
		auto page = URI::fromFSPath( path );
		page.setRawQuery( uri.getRawQuery() );
		page.setFragment( uri.getFragment() );
		mNotice->setVisible( false );
		if ( page != mPage )
			mView->loadURI( std::move( page ) );
	}

	void updateSource() {
		if ( !mSource || mPage.empty() )
			return;
		const auto path = mPage.getFSPath();
		if ( mSource->getDocument().getFilePath() != path )
			mSource->loadFromFile( path );
	}

	void setSourceVisible( bool visible ) {
		if ( visible && !mSource ) {
			mSource = UICodeEditor::New();
			mSource->setId( "manual-markdown-source" );
			mSource->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
			mSource->setLocked( true );
			mSource->setFont( mApp.getFontMono() );
			if ( auto* colors = mApp.getCurrentColorScheme() )
				mSource->setColorScheme( *colors );
			mSource->setParent( mSourceHost );
		}
		mShowSource = visible;
		if ( visible )
			updateSource();
		mSourceHost->setVisible( visible );
		mSourceHost->setEnabled( visible );
		mView->setVisible( !visible );
		mView->setEnabled( !visible );
		if ( visible )
			mSource->setFocus();
		else
			mView->setFocus();
		updateSourceButton();
	}
};

} // namespace

void App::openOfflineManual() {
	auto* tabs = getSplitter()->getCurTabWidget();
	if ( !tabs )
		return;
	for ( Uint32 i = 0; i < tabs->getTabCount(); ++i ) {
		auto* tab = tabs->getTab( i );
		if ( tab->getOwnedWidget()->getId() == "ecode-offline-manual" ) {
			tabs->setTabSelected( tab );
			return;
		}
	}

	auto path = mResPath;
	FileSystem::dirAddSlashAtEnd( path );
	auto root = FileSystem::getCanonicalPath( path + "manual" );
	const auto slash = FileSystem::getOSSlash();
	if ( !root.empty() && !String::endsWith( root, slash ) )
		root += slash;
	auto* manual = eeNew( UIOfflineManual, ( *this, std::move( root ) ) );
	auto [tab, widget] = getSplitter()->createWidgetInTabWidget(
		tabs, manual, i18n( "offline_manual", "Offline Manual" ), true );
	tab->setIcon( findIcon( "help" ) );
	manual->openHome();
}

void App::refreshOfflineManualAppearance() {
	if ( mSplitter )
		mSplitter->forEachWidgetClass( "offline-manual", []( UIWidget* widget ) {
			static_cast<UIOfflineManual*>( widget )->refreshAppearance();
		} );
}

} // namespace ecode
