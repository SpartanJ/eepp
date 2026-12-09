#include "gallery.hpp"
#include <algorithm>

namespace {

// Styles with a marker survive a theme switch, so the gallery's own CSS carries one.
constexpr Uint32 GalleryStyleMarker = String::hash( "widget_gallery" );
constexpr const char* BaseThemePath = "assets/ui/breeze.css";
constexpr const char* NocturneThemePath = "assets/ui/themes/Nocturne.css";
constexpr size_t MaxLogLines = 500;

// Page layouts are indented raw literals; show them as a reader would write them in a file.
bool isBlank( std::string_view line ) {
	return line.find_first_not_of( " \t\r" ) == std::string_view::npos;
}

std::string dedent( std::string_view text ) {
	std::vector<std::string_view> lines = String::split( text, '\n', true );
	while ( !lines.empty() && isBlank( lines.front() ) )
		lines.erase( lines.begin() );
	while ( !lines.empty() && isBlank( lines.back() ) )
		lines.pop_back();
	size_t indent = std::string_view::npos;
	for ( const auto& line : lines ) {
		if ( isBlank( line ) )
			continue;
		indent = std::min( indent, line.find_first_not_of( " \t" ) );
	}
	std::string result;
	result.reserve( text.size() );
	for ( const auto& line : lines ) {
		if ( !result.empty() )
			result.push_back( '\n' );
		if ( line.size() > indent )
			result.append( line.substr( indent ) );
	}
	return result;
}

} // namespace

Gallery::Gallery( UIApplication& app ) : mApp( app ), mUI( app.getUI() ) {
	createShell();
}

void Gallery::addCategory( std::string name, std::vector<GalleryPage>&& pages ) {
	std::vector<std::string> names;
	names.reserve( pages.size() );
	for ( auto& page : pages ) {
		names.push_back( page.name );
		mPages.push_back( { std::move( page ) } );
		mPageByName[mPages.back().page.name] = &mPages.back();
	}
	mCategories.emplace_back( std::move( name ), std::move( names ) );
}

void Gallery::show() {
	mModel = Models::StringMapModel<std::string>::createOrdered( std::move( mCategories ) );
	mTree->setModel( mModel );
	mTree->expandAll();
	if ( !mPages.empty() )
		openPage( mPages.front() );
}

void Gallery::log( const String& message ) {
	if ( mLog->getItemsCount() >= MaxLogLines )
		mLog->removeListBoxItem( 0u );
	mLog->addListBoxItem( message );
	mLog->getVerticalScrollBar()->setValue( 1 );
}

void Gallery::createShell() {
	mUI->loadLayoutFromString( R"xml(
	<vbox id="gallery" layout_width="match_parent" layout_height="match_parent">
		<style>
			#gallery { background-color: var(--back); }
			#gallery_header { padding: 6dp 8dp; border-color: var(--tab-line); border-width: 0 0 1dp 0; }
			#gallery_header > TextView { layout-gravity: center_vertical; margin-left: 12dp; margin-right: 4dp; }
			#gallery_header > DropDownList, #gallery_header > CheckBox { layout-gravity: center_vertical; }
			#gallery_header > CheckBox { margin-left: 12dp; }
			#gallery_header > .gallery-title { font-size: 16dp; margin-left: 0; }
			#gallery_sidebar { padding: 6dp; }
			#gallery_filter { margin-bottom: 6dp; }
			#gallery_log_header { padding: 4dp 6dp; }
			#gallery_log_header > TextView { layout-gravity: center_vertical; }
			.gallery-page { padding: 12dp; }
			.gallery-page-title { font-size: 20dp; }
			.gallery-page-description { color: var(--font-hint); margin-bottom: 8dp; }
			.gallery-preview { padding: 12dp; }
			.demo-row { margin-bottom: 8dp; }
			.demo-hrow { margin-bottom: 8dp; }
			.demo-hrow > * { layout-gravity: center_vertical; margin-right: 8dp; }
			.demo-label { min-width: 150dp; color: var(--font-hint); margin-bottom: 4dp; }
			.demo-hrow > .demo-label { margin-bottom: 0; }
			.demo-box { background-color: var(--list-back); border-color: var(--button-border); border-width: 1dp; padding: 8dp; }
			TextView.demo-box { gravity: center; }
		</style>
		<hbox id="gallery_header" layout_width="match_parent" layout_height="wrap_content">
			<TextView class="gallery-title" text="eepp widget gallery" />
			<Widget layout_width="0dp" layout_height="1dp" layout_weight="1" />
			<TextView text="Theme" />
			<DropDownList id="gallery_theme" layout_width="180dp" />
			<TextView text="Scale" />
			<DropDownList id="gallery_scale" layout_width="90dp" />
			<CheckBox id="gallery_disable" text="Disable widgets" />
		</hbox>
		<Splitter layout_width="match_parent" layout_height="0dp" layout_weight="1"
				  orientation="horizontal" splitter-partition="20%">
			<vbox id="gallery_sidebar" layout_width="0dp" layout_height="match_parent" min-width="160dp">
				<TextInput id="gallery_filter" layout_width="match_parent" hint="Filter widgets" />
				<TreeView id="gallery_tree" layout_width="match_parent" layout_height="0dp" layout_weight="1" />
			</vbox>
			<Splitter layout_width="0dp" layout_height="match_parent" orientation="vertical"
					  splitter-partition="80%">
				<StackWidget id="gallery_stack" layout_width="match_parent" layout_height="0dp" />
				<vbox layout_width="match_parent" layout_height="0dp" min-height="64dp">
					<hbox id="gallery_log_header" layout_width="match_parent" layout_height="wrap_content">
						<TextView text="Event log" />
						<Widget layout_width="0dp" layout_height="1dp" layout_weight="1" />
						<PushButton id="gallery_clear_log" text="Clear" />
					</hbox>
					<ListBox id="gallery_log" layout_width="match_parent" layout_height="0dp" layout_weight="1" />
				</vbox>
			</Splitter>
		</Splitter>
	</vbox>
	)xml",
							   nullptr, GalleryStyleMarker );

	mTree = mUI->find<UITreeView>( "gallery_tree" );
	mStack = mUI->find<UIStackWidget>( "gallery_stack" );
	mLog = mUI->find<UIListBox>( "gallery_log" );

	mTree->setHeadersVisible( false );
	mTree->setAutoExpandOnSingleColumn( true );
	mTree->setOnSelection( [this]( const Models::ModelIndex& index ) {
		// Category rows have no page; only their children are selectable demos.
		auto found = mPageByName.find( mModel->data( index ).toString() );
		if ( found != mPageByName.end() )
			openPage( *found->second );
	} );

	auto* filter = mUI->find<UITextInput>( "gallery_filter" );
	filter->on( Event::OnTextChanged, [this, filter]( const Event* ) {
		mModel->filter( filter->getText().toUtf8() );
		mTree->expandAll();
	} );

	mUI->find( "gallery_clear_log" )->onClick( [this]( const MouseEvent* ) { mLog->clear(); } );

	mUI->find<UICheckBox>( "gallery_disable" )
		->on( Event::OnValueChange, [this]( const Event* event ) {
			setWidgetsDisabled( event->getNode()->asType<UICheckBox>()->isChecked() );
		} );

	createThemeSelector();
	createDensitySelector();

	mUI->on( Event::KeyUp, [this]( const Event* event ) {
		if ( event->asKeyEvent()->getKeyCode() == KEY_F11 )
			UIWidgetInspector::create( mUI );
	} );
}

void Gallery::createThemeSelector() {
	// Breeze and Nocturne are complete themes, listed with each color scheme. The bundled themes
	// declare --inherit-base-theme, so they are completed with Breeze's rules when loaded.
	std::vector<String> names{ "Breeze Dark", "Breeze Light", "Nocturne Dark", "Nocturne Light" };
	mThemePaths = { BaseThemePath, BaseThemePath, NocturneThemePath, NocturneThemePath };
	const std::string themesPath( "assets/ui/themes/" );
	std::vector<std::pair<std::string, std::string>> themes;
	for ( const auto& file : FileSystem::filesInfoGetInPath( themesPath, true ) )
		// Nocturne supports both schemes, so it is listed above once for each.
		if ( file.getExtension() == "css" && file.getFilepath() != NocturneThemePath )
			themes.emplace_back( FileSystem::fileRemoveExtension( file.getFileName() ),
								 file.getFilepath() );
	std::sort( themes.begin(), themes.end() );
	for ( auto& [name, path] : themes ) {
		names.emplace_back( name );
		mThemePaths.emplace_back( std::move( path ) );
	}

	auto* theme = mUI->find<UIDropDownList>( "gallery_theme" );
	theme->getListBox()->addListBoxItems( names );
	theme->getListBox()->setSelected( 0 );
	theme->on( Event::OnItemSelected, [this, theme]( const Event* ) {
		setTheme( theme->getListBox()->getItemSelectedIndex() );
		log( "Theme: " + theme->getText() );
	} );
}

void Gallery::createDensitySelector() {
	static constexpr Float Densities[] = { 0, 1, 1.25, 1.5, 2 };
	auto* scale = mUI->find<UIDropDownList>( "gallery_scale" );
	scale->getListBox()->addListBoxItems( { "Native", "1x", "1.25x", "1.5x", "2x" } );
	scale->getListBox()->setSelected( 0 );
	scale->on( Event::OnItemSelected, [this, scale]( const Event* ) {
		const Float density = Densities[scale->getListBox()->getItemSelectedIndex()];
		if ( density == 0 )
			mUI->clearPixelDensityOverride();
		else
			mUI->setPixelDensity( density );
	} );
}

// Mirrors ecode's App::setTheme: the theme replaces the scene stylesheet, and only the styles
// that widgets and the gallery registered with a marker are carried over.
void Gallery::setTheme( size_t index ) {
	const std::string& path = mThemePaths[index];
	UIThemeManager* themeManager = mUI->getUIThemeManager();
	UIThemePtr theme =
		UITheme::load( "uitheme", "uitheme", "", themeManager->getDefaultFont(), path );
	CSS::StyleSheet& themeStyle = theme->getStyleSheet();

	std::string colorScheme( index == 1 || index == 3 ? "light" : "dark" );
	if ( auto root = themeStyle.getStyleFromSelector( ":root" ) ) {
		const auto preference = root->getVariableByName( "--color-scheme" ).getValue();
		if ( preference == "light" || preference == "dark" )
			colorScheme = preference;

		if ( path != BaseThemePath &&
			 !root->getVariableByName( "--inherit-base-theme" ).isEmpty() ) {
			themeStyle.updateMediaLists( mUI->getMediaFeatures() );
			CSS::StyleSheetParser parser;
			parser.loadFromFile( BaseThemePath );
			for ( auto& style : parser.getStyleSheet().getStyles() ) {
				if ( style->getSelector().getName() != ":root" ) {
					themeStyle.addStyle( style );
				} else if ( auto themeRoot = themeStyle.getStyleFromSelector( ":root", true ) ) {
					// Base variables the theme leaves undefined.
					for ( const auto& var : style->getVariables() )
						if ( !themeRoot->hasVariable( var.second.getName() ) )
							themeRoot->setVariable( var.second );
				}
			}
			themeStyle.addKeyframes( parser.getStyleSheet().getKeyframes() );
		}
	}

	const Uint32 themeMarker = mApp.getStyleSheetDefaultMarker();
	themeStyle.setMarker( themeMarker );
	themeStyle.invalidateCache();

	CSS::StyleSheet kept = mUI->getStyleSheet().getAllWithMarkers();
	kept.removeAllWithMarker( themeMarker );
	kept.invalidateCache();

	mUI->setStyleSheet( themeStyle, false );
	mUI->getStyleSheet().combineStyleSheet( kept );
	mUI->setColorSchemePreference( ColorSchemePreferences::fromString( colorScheme ) );
	mUI->getStyleSheet().updateMediaLists( mUI->getMediaFeatures() );

	themeManager->setDefaultTheme( theme );
	mUI->setTheme( theme.get() );
	mUI->reloadStyle( true, true, true );
}

void Gallery::openPage( Entry& entry ) {
	if ( mCurrent == &entry )
		return;
	if ( mCurrent && mWidgetsDisabled )
		setPreviewDisabled( mCurrent->preview, false );
	if ( !entry.view )
		createPageView( entry );
	mCurrent = &entry;
	mStack->setActiveWidget( entry.view );
	if ( mWidgetsDisabled )
		setPreviewDisabled( entry.preview, true );
}

void Gallery::createPageView( Entry& entry ) {
	const GalleryPage& page = entry.page;
	UIWidget* view = mUI->loadLayoutFromString( R"xml(
		<vbox class="gallery-page" layout_width="match_parent" layout_height="match_parent">
			<TextView class="gallery-page-title" />
			<TextView class="gallery-page-description" layout_width="match_parent" word-wrap="true" />
			<TabWidget layout_width="match_parent" layout_height="0dp" layout_weight="1">
				<vbox id="preview" class="gallery-preview" layout_width="match_parent" layout_height="match_parent" />
				<CodeEditor id="source" layout_width="match_parent" layout_height="match_parent" />
				<Tab text="Preview" owns="preview" />
				<Tab text="Source" owns="source" />
			</TabWidget>
		</vbox>
	)xml",
												mStack );
	view->findByClass<UITextView>( "gallery-page-title" )->setText( page.name );
	view->findByClass<UITextView>( "gallery-page-description" )->setText( page.description );

	auto* source = view->find<UICodeEditor>( "source" );
	source->getDocument().setSyntaxDefinition(
		SyntaxDefinitionManager::instance()->getByLanguageName( "XML" ) );
	source->getDocument().textInput( dedent( page.layout ) );
	source->getDocument().moveToStartOfDoc();
	source->setLocked( true );
	source->setShowWhitespaces( false );
	source->setHighlightCurrentLine( false );

	entry.view = view;
	entry.preview = view->find<UIWidget>( "preview" );
	mUI->loadLayoutFromString( page.layout, entry.preview );
	if ( page.setup )
		page.setup( entry.preview, *this );
}

void Gallery::setWidgetsDisabled( bool disabled ) {
	mWidgetsDisabled = disabled;
	if ( mCurrent )
		setPreviewDisabled( mCurrent->preview, disabled );
}

void Gallery::setPreviewDisabled( UIWidget* preview, bool disabled ) {
	// The class marks only the widgets the toggle disabled, so widgets a demo disables on purpose
	// stay disabled when the toggle is cleared.
	static constexpr const char* DisabledClass = "gallery-disabled";
	if ( !disabled ) {
		for ( auto* widget : preview->querySelectorAll( "." + std::string( DisabledClass ) ) ) {
			widget->setEnabled( true );
			widget->removeClass( DisabledClass );
		}
		return;
	}
	Node* node = preview->getFirstChild();
	while ( node && node != preview ) {
		if ( node->isWidget() && node->isEnabled() ) {
			node->setEnabled( false );
			node->asType<UIWidget>()->addClass( DisabledClass );
		}
		// Depth-first walk of the preview subtree.
		if ( node->getFirstChild() ) {
			node = node->getFirstChild();
			continue;
		}
		while ( node != preview && !node->getNextNode() )
			node = node->getParent();
		if ( node != preview )
			node = node->getNextNode();
	}
}
