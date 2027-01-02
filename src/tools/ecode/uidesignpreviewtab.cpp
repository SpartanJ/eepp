#include "uidesignpreviewtab.hpp"
#include "ecode.hpp"
#include <algorithm>
#include <array>
#include <eepp/system/filesystem.hpp>
#include <eepp/ui/uidropdownlist.hpp>
#include <eepp/ui/uifiledialog.hpp>
#include <eepp/ui/uilistbox.hpp>
#include <eepp/ui/uimenuitem.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiroot.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>

namespace ecode {

static constexpr auto AppThemeId = "ecode";
static constexpr auto NoThemeId = "none";

/** In the order of the selector items, the same one of the application setting. */
static constexpr std::array ColorSchemes = { ColorSchemeExtPreference::System,
											 ColorSchemeExtPreference::Light,
											 ColorSchemeExtPreference::Dark };

static Uint32 getColorSchemeIndex( ColorSchemeExtPreference colorScheme ) {
	return std::distance( ColorSchemes.begin(),
						  std::find( ColorSchemes.begin(), ColorSchemes.end(), colorScheme ) );
}

static constexpr auto LAYOUT = R"xml(
<vbox lw="mp" lh="mp">
	<FlowLayout lw="mp" lh="wc" padding="2dp 8dp">
		<hbox lw="wc" lh="wc" margin="2dp 8dp 2dp 0">
			<TextView lw="wc" lh="wc" lg="center_vertical" margin-right="8dp" text="@string(ui_theme, UI Theme)" />
			<DropDownList id="design_preview_theme" lw="180dp" lh="wc" max-visible-items="20" />
		</hbox>
		<DropDownList id="design_preview_color_scheme" lw="100dp" lh="wc" margin="2dp 8dp 2dp 0" tooltip="@string(ui_prefers_color_scheme, UI Prefers Color Scheme)" />
		<PushButton id="design_preview_stylesheets" lw="wc" lh="wc" margin="2dp 0" text="@string(stylesheets, Stylesheets)" icon="icon(filetype-css, 12dp)" />
	</FlowLayout>
	<Widget lw="mp" lh="1dp" background-color="var(--tab-line)" />
	<TextView id="design_preview_error" class="error" lw="mp" lh="wc" padding="4dp 8dp" word-wrap="true" />
	<designpreview id="design_preview" lw="mp" lh="0" lw8="1" />
</vbox>
)xml";

bool UIDesignPreviewTab::isLayout( const TextDocument& doc ) {
	static constexpr size_t MaxPrologSize = 16 * 1024;
	// Only the prolog and the root tag are needed: the document, or a single line, can be huge.
	std::string head;
	for ( size_t i = 0; i < doc.linesCount() && head.size() < MaxPrologSize; ++i )
		head += doc.line( i ).getText().substr( 0, MaxPrologSize ).toUtf8();
	size_t pos = 0;
	while ( ( pos = head.find( '<', pos ) ) != std::string::npos ) {
		if ( head.compare( pos, 4, "<!--" ) == 0 ) {
			pos = head.find( "-->", pos );
			continue;
		}
		++pos;
		if ( pos < head.size() && ( head[pos] == '?' || head[pos] == '!' ) )
			continue;
		const auto tag = head.substr( pos, head.find( '>', pos ) - pos );
		const auto name = tag.substr( 0, tag.find_first_of( " \t\r\n/" ) );
		return UIWidgetCreator::isWidgetRegistered( name ) &&
			   tag.find( "schemas.android.com" ) == std::string::npos;
	}
	return false;
}

UIDesignPreviewTab::UIDesignPreviewTab( App& app ) :
	mApp( app ), mColorScheme( app.getUIColorScheme() ), mAppColorScheme( mColorScheme ) {
	addClass( ClassName );
	setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	getUISceneNode()->loadLayoutFromString( LAYOUT, this, String::hash( "UIDesignPreviewTab" ) );
	mPreview = find<UIDesignPreview>( "design_preview" );
	mPreview->getPreviewScene()->getRoot()->addClass( "appbackground" );

	loadThemeList();
	loadColorSchemeList();

	auto* styleSheets = find<UIPushButton>( "design_preview_stylesheets" );
	styleSheets->onClick(
		[this, styleSheets]( const MouseEvent* ) { showStyleSheetsMenu( styleSheets ); } );

	auto* errorView = find<UITextView>( "design_preview_error" );
	errorView->setVisible( false );
	auto& controller = mPreview->getController();
	controller.setOnStateChanged( [this, errorView] {
		const auto& error = mPreview->getController().getLastError();
		errorView->setText( error );
		errorView->setVisible( !error.empty() );
	} );
	controller.setHostServices( createHostServices() );
	refreshAppearance();
}

UIDesignPreviewTab::UIDesignPreviewTab( App& app, const std::shared_ptr<TextDocument>& doc ) :
	UIDesignPreviewTab( app ) {
	auto& controller = mPreview->getController();
	// By convention, layout.xml is styled by the layout.css at its side.
	if ( doc->hasFilepath() ) {
		const auto path = FileSystem::fileRemoveExtension( doc->getFilePath() ) + ".css";
		if ( FileSystem::fileExists( path ) )
			controller.addStyleSheet( URI::fromFSPath( path ) );
	}
	controller.openDocument( doc );
}

UIDesignPreviewTab::UIDesignPreviewTab( App& app, const std::string& layoutPath,
										const std::vector<std::string>& styleSheetPaths ) :
	UIDesignPreviewTab( app ) {
	auto& controller = mPreview->getController();
	for ( const auto& path : styleSheetPaths )
		controller.addStyleSheet( URI::fromFSPath( path ) );
	controller.openLayout( URI::fromFSPath( layoutPath ) );
}

UIDesignPreviewTab::~UIDesignPreviewTab() {
	// The preview is a child: it's destroyed after the members that its services use.
	disconnect();
}

DesignPreviewController::HostServices UIDesignPreviewTab::createHostServices() {
	DesignPreviewController::HostServices services;
	services.findDocument = [this]( const URI& uri ) {
		return mApp.getSplitter()->findDocFromPath( uri.getFSPath() );
	};
	services.subscribeDocuments = [this]( DesignPreviewController::Changed changed ) {
		mDocumentsChanged = std::move( changed );
		return [this] { mDocumentsChanged = {}; };
	};
	auto* listener = mApp.getFileSystemListener();
	if ( !listener )
		return services;
	// The application leaves to the session the reloads of the documents that it uses.
	services.reloadUnmodifiedDocuments = true;
	services.subscribeFiles = [listener]( const DesignPreviewController::WatchList& paths,
										  DesignPreviewController::FileChanged changed ) {
		FileSystemListener::ListenerOptions options;
		// The session only records the change, it doesn't need the main thread.
		options.affinity = FileSystemListener::ThreadAffinity::Worker;
		for ( const auto& uri : paths ) {
			FileSystemListenerFilter filter;
			filter.path = uri.getFSPath();
			if ( FileSystem::isDirectory( filter.path ) )
				FileSystem::dirAddSlashAtEnd( filter.path );
			else
				filter.pathMatch = FileEventPathMatch::Exact;
			options.filters.emplace_back( std::move( filter ) );
		}
		const auto id = listener->addListener(
			[changed = std::move( changed )]( const FileEvent& event, const FileInfo& ) {
				auto directory = event.directory;
				FileSystem::dirAddSlashAtEnd( directory );
				changed( URI::fromFSPath( directory + event.filename ) );
				if ( event.type == FileSystemEventType::Moved && !event.oldFilename.empty() )
					changed( URI::fromFSPath( FileSystem::isRelativePath( event.oldFilename )
												  ? directory + event.oldFilename
												  : event.oldFilename ) );
			},
			std::move( options ) );
		return [listener, id] { listener->removeListener( id ); };
	};
	return services;
}

void UIDesignPreviewTab::loadThemeList() {
	std::vector<String> names{ "ecode", "Breeze",
							   mApp.i18n( "syntax_color_scheme", "Syntax Color Scheme" ) };
	mThemeIds = { AppThemeId, "default_theme", "syntax_color_scheme" };
	for ( auto& theme : mApp.getUIThemes() ) {
		names.emplace_back( theme );
		mThemeIds.emplace_back( std::move( theme ) );
	}
	names.emplace_back( mApp.i18n( "none", "None" ) );
	mThemeIds.emplace_back( NoThemeId );
	mThemeId = AppThemeId;

	auto* selector = find<UIDropDownList>( "design_preview_theme" );
	selector->getListBox()->addListBoxItems( names );
	selector->getListBox()->setSelected( 0 );
	selector->on( Event::OnItemSelected, [this, selector]( const Event* ) {
		const auto index = selector->getListBox()->getItemSelectedIndex();
		if ( index < mThemeIds.size() )
			setThemeId( mThemeIds[index] );
	} );
}

void UIDesignPreviewTab::loadColorSchemeList() {
	auto* selector = find<UIDropDownList>( "design_preview_color_scheme" );
	selector->getListBox()->addListBoxItems( { mApp.i18n( "system", "System" ),
											   mApp.i18n( "light", "Light" ),
											   mApp.i18n( "dark", "Dark" ) } );
	selector->getListBox()->setSelected( getColorSchemeIndex( mColorScheme ) );
	selector->on( Event::OnItemSelected, [this, selector]( const Event* ) {
		const auto index = selector->getListBox()->getItemSelectedIndex();
		if ( index >= ColorSchemes.size() || mColorScheme == ColorSchemes[index] )
			return;
		mColorScheme = ColorSchemes[index];
		refreshAppearance();
	} );
}

void UIDesignPreviewTab::setThemeId( const std::string& id ) {
	if ( mThemeId == id )
		return;
	mThemeId = id;
	refreshAppearance();
	mPreview->getController().refresh();
}

void UIDesignPreviewTab::showStyleSheetsMenu( UIWidget* button ) {
	auto* menu = UIPopUpMenu::New();
	menu->setCloseOnHide( true );
	menu->add( mApp.i18n( "attach_stylesheet_ellipsis", "Attach Stylesheet..." ),
			   mApp.findIcon( "add" ) )
		->setId( "attach-stylesheet" );
	menu->on( Event::OnItemClicked, [this]( const Event* event ) {
		if ( event->getNode()->getId() == "attach-stylesheet" )
			attachStyleSheet();
	} );
	const auto sources = mPreview->getController().getStyleSheetSources();
	if ( !sources.empty() )
		menu->addSeparator();
	for ( const auto& uri : sources ) {
		auto* actions = UIPopUpMenu::New();
		actions->add( mApp.i18n( "edit", "Edit" ) )->setId( "edit-stylesheet" );
		actions->add( mApp.i18n( "detach", "Detach" ) )->setId( "detach-stylesheet" );
		actions->on( Event::OnItemClicked, [this, uri]( const Event* event ) {
			if ( event->getNode()->getId() == "edit-stylesheet" )
				editStyleSheet( uri );
			else
				detachStyleSheet( uri );
		} );
		menu->addSubMenu( FileSystem::fileNameFromPath( uri.getFSPath() ),
						  mApp.findIcon( "filetype-css" ), actions );
	}
	menu->showAtScreenPosition(
		button->convertToWorldSpace( { 0, button->getPixelsSize().getHeight() } ) );
}

void UIDesignPreviewTab::attachStyleSheet() {
	auto* dialog = mApp.openFileDialog( false, "*.css" );
	dialog->setAllowsMultiFileSelect( true );
	// The tab can be closed before the dialog.
	mFileDialogConnection = dialog->connect( Event::OpenFile, [this]( const Event* event ) {
		for ( const auto& path : event->getNode()->asType<UIFileDialog>()->getFullPaths() ) {
			const auto uri = URI::fromFSPath( path );
			mPreview->getController().addStyleSheet( uri );
			editStyleSheet( uri );
		}
	} );
}

void UIDesignPreviewTab::detachStyleSheet( const URI& uri ) {
	auto& controller = mPreview->getController();
	auto sources = controller.getStyleSheetSources();
	sources.erase( std::remove( sources.begin(), sources.end(), uri ), sources.end() );
	controller.setStyleSheetSources( sources );
}

void UIDesignPreviewTab::editStyleSheet( const URI& uri ) {
	const auto path = uri.getFSPath();
	if ( auto* tab = mApp.findTabFromPath( path ) ) {
		tab->getTabWidget()->setTabSelected( tab );
		return;
	}
	auto* splitter = mApp.getSplitter();
	auto* previewTabs = splitter->tabWidgetFromWidget( this );
	const auto& tabWidgets = splitter->getTabWidgets();
	auto found = std::find_if( tabWidgets.begin(), tabWidgets.end(),
							   [&]( UITabWidget* tabs ) { return tabs != previewTabs; } );
	splitter->loadAsyncFileFromPathInNewTab( path, {},
											 found != tabWidgets.end() ? *found : previewTabs );
}

void UIDesignPreviewTab::refreshAppearance() {
	auto* scene = mPreview->getPreviewScene();
	if ( mAppColorScheme != mApp.getUIColorScheme() ) {
		mColorScheme = mAppColorScheme = mApp.getUIColorScheme();
		find<UIDropDownList>( "design_preview_color_scheme" )
			->getListBox()
			->setSelected( getColorSchemeIndex( mColorScheme ) );
	}
	const auto colorScheme = ColorSchemePreferences::fromExt( mColorScheme );
	const bool usesApp = mThemeId == AppThemeId;
	const auto& themeId = usesApp ? mApp.getConfig().ui.theme : mThemeId;

	UIThemePtr theme;
	if ( usesApp ) {
		theme = mApp.getTheme();
		mThemeKey.clear();
	} else if ( mThemeId != NoThemeId ) {
		// Only this theme depends on something else than its own file.
		auto key = themeId;
		if ( const auto* colors = mApp.getCurrentColorScheme();
			 colors && themeId == "syntax_color_scheme" )
			key += colors->getName();
		if ( mThemeKey == key ) {
			theme = mTheme;
		} else {
			mThemeKey = std::move( key );
			auto mediaFeatures = scene->getMediaFeatures();
			mediaFeatures.prefersColorScheme = ColorSchemePreferences::toString( colorScheme );
			theme = mApp.loadTheme( mApp.getThemePath( themeId ), mediaFeatures );
		}
	}

	// As in the application, a theme made for a single color scheme ignores the preference.
	std::optional<ColorSchemePreference> fixed;
	if ( theme )
		fixed = mApp.getThemeColorScheme( themeId, theme->getStyleSheet() );
	find( "design_preview_color_scheme" )->setEnabled( !fixed );
	scene->setColorSchemePreference( fixed.value_or( colorScheme ) );

	auto& controller = mPreview->getController();
	controller.setUseBaseTheme( theme != nullptr );
	if ( theme && theme != mTheme ) {
		mTheme = theme;
		controller.setBaseTheme( std::move( theme ) );
	}
}

std::string UIDesignPreviewTab::getLayoutPath() const {
	const auto& uri = mPreview->getController().getLayoutSource();
	return uri.getScheme() == "file" ? uri.getFSPath() : std::string{};
}

std::vector<std::string> UIDesignPreviewTab::getStyleSheetPaths() const {
	std::vector<std::string> paths;
	for ( const auto& uri : mPreview->getController().getStyleSheetSources() )
		paths.emplace_back( uri.getFSPath() );
	return paths;
}

bool UIDesignPreviewTab::usesDocument( const TextDocument& doc ) const {
	const auto& controller = mPreview->getController();
	const auto& uri = doc.getURI();
	const auto styleSheets = controller.getStyleSheetSources();
	return controller.getLayoutSource() == uri ||
		   std::find( styleSheets.begin(), styleSheets.end(), uri ) != styleSheets.end();
}

void UIDesignPreviewTab::onDocumentOpened() {
	if ( mDocumentsChanged )
		mDocumentsChanged();
}

void UIDesignPreviewTab::disconnect() {
	mPreview->getController().setHostServices( {} );
}

} // namespace ecode
