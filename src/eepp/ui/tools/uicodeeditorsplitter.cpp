#include <algorithm>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/ui/tools/uicodeeditorsplitter.hpp>
#include <eepp/ui/tools/uidiffview.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/window/displaymanager.hpp>
#include <eepp/window/engine.hpp>

using namespace EE::System;

namespace EE { namespace UI { namespace Tools {

const KeyBindings::ShortcutMap UICodeEditorSplitter::getDefaultKeybindings() {
	auto keybindings = UICodeEditor::getDefaultKeybindings();
	auto localKeybindings = getLocalDefaultKeybindings();
	for ( const auto& [shortcut, command] : keybindings->getShortcutMap() )
		localKeybindings.emplace( shortcut, command );
	return localKeybindings;
}

#if EE_PLATFORM == EE_PLATFORM_MACOS
static Uint32 DefaultSwitchToTabModifier = KEYMOD_CTRL;
#else
static Uint32 DefaultSwitchToTabModifier = KeyMod::getDefaultModifier();
#endif

Uint32 UICodeEditorSplitter::getDefaultSwitchToTabModifier() {
	return DefaultSwitchToTabModifier;
}

const KeyBindings::ShortcutMap UICodeEditorSplitter::getLocalDefaultKeybindings() {
	return {
		{ { KEY_S, KeyMod::getDefaultModifier() }, "save-doc" },
		{ { KEY_T, KeyMod::getDefaultModifier() }, "create-new" },
		{ { KEY_W, KeyMod::getDefaultModifier() }, "close-tab" },
		{ { KEY_TAB, DefaultSwitchToTabModifier }, "next-tab" },
		{ { KEY_TAB, DefaultSwitchToTabModifier | KEYMOD_SHIFT }, "previous-tab" },
		{ { KEY_J, KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT }, "split-left" },
		{ { KEY_L, KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT }, "split-right" },
		{ { KEY_I, KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT }, "split-top" },
		{ { KEY_K, KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT }, "split-bottom" },
		{ { KEY_S, KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT }, "split-swap" },
		{ { KEY_J, KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() },
		  "switch-to-previous-split" },
		{ { KEY_L, KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() },
		  "switch-to-next-split" },
		{ { KEY_N, KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() },
		  "switch-to-previous-colorscheme" },
		{ { KEY_M, KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() },
		  "switch-to-next-colorscheme" },
		{ { KEY_1, DefaultSwitchToTabModifier }, "switch-to-tab-1" },
		{ { KEY_2, DefaultSwitchToTabModifier }, "switch-to-tab-2" },
		{ { KEY_3, DefaultSwitchToTabModifier }, "switch-to-tab-3" },
		{ { KEY_4, DefaultSwitchToTabModifier }, "switch-to-tab-4" },
		{ { KEY_5, DefaultSwitchToTabModifier }, "switch-to-tab-5" },
		{ { KEY_6, DefaultSwitchToTabModifier }, "switch-to-tab-6" },
		{ { KEY_7, DefaultSwitchToTabModifier }, "switch-to-tab-7" },
		{ { KEY_8, DefaultSwitchToTabModifier }, "switch-to-tab-8" },
		{ { KEY_9, DefaultSwitchToTabModifier }, "switch-to-tab-9" },
		{ { KEY_0, DefaultSwitchToTabModifier }, "switch-to-last-tab" },
		{ { KEY_LEFT, KeyMod::getDefaultSecondaryModifier() }, "editor-go-back" },
		{ { KEY_RIGHT, KeyMod::getDefaultSecondaryModifier() }, "editor-go-forward" },
	};
}

std::vector<std::string> UICodeEditorSplitter::getUnlockedCommands() {
	const std::vector<std::string> unlockedCmds{ "lock-toggle",
												 "create-new",
												 "close-tab",
												 "keep-tab-open",
												 "next-tab",
												 "previous-tab",
												 "split-left",
												 "split-right",
												 "split-top",
												 "split-bottom",
												 "split-swap",
												 "switch-to-previous-split",
												 "switch-to-next-split",
												 "switch-to-previous-colorscheme",
												 "switch-to-next-colorscheme",
												 "close-other-tabs",
												 "close-all-tabs",
												 "close-clean-tabs",
												 "close-tabs-to-the-left",
												 "close-tabs-to-the-right" };
	return unlockedCmds;
}

UICodeEditorSplitter* UICodeEditorSplitter::New( UICodeEditorSplitter::Client* client,
												 UISceneNode* sceneNode,
												 std::shared_ptr<ThreadPool> threadPool,
												 const std::vector<SyntaxColorScheme>& colorSchemes,
												 const std::string& initColorScheme ) {
	return eeNew( UICodeEditorSplitter,
				  ( client, sceneNode, threadPool, colorSchemes, initColorScheme ) );
}

UICodeEditorSplitter::UICodeEditorSplitter( UICodeEditorSplitter::Client* client,
											UISceneNode* sceneNode,
											std::shared_ptr<ThreadPool> threadPool,
											const std::vector<SyntaxColorScheme>& colorSchemes,
											const std::string& initColorScheme ) :
	mUISceneNode( sceneNode ), mThreadPool( threadPool ), mClient( client ) {
	if ( !colorSchemes.empty() ) {
		for ( auto& colorScheme : colorSchemes )
			mColorSchemes.insert( std::make_pair( colorScheme.getName(), colorScheme ) );
		mCurrentColorScheme = mColorSchemes.find( initColorScheme ) != mColorSchemes.end()
								  ? initColorScheme
								  : colorSchemes[0].getName();
	} else {
		mColorSchemes["default"] = SyntaxColorScheme::getDefaultDark();
		mCurrentColorScheme = "default";
	}
}

UICodeEditorSplitter::~UICodeEditorSplitter() {
	std::vector<UITabWidget*> tabWidgets;
	{
		Lock l( mTabWidgetMutex );
		tabWidgets = mTabWidgets;
		mTabWidgets.clear();
	}

	for ( UITabWidget* tabWidget : tabWidgets ) {
		if ( nullptr == tabWidget )
			continue;

		tabWidget->setTabTryCloseCallback( nullptr );
		tabWidget->setSplitFunction( nullptr, mVisualSplitEdgePercent );
	}

	// Destroying the connections disconnects the listeners from still-alive nodes.
	mEventCbs.clear();
	mEditorCloseCbs.clear();
	mCurEditor = nullptr;
	mCurWidget = nullptr;
	mClient = nullptr;
}

UITabWidget* UICodeEditorSplitter::tabWidgetFromEditor( UICodeEditor* editor ) const {
	if ( editor && editor->getData() != 0 )
		return ( (UITab*)editor->getData() )->getTabWidget();
	return nullptr;
}

UITab* UICodeEditorSplitter::tabFromEditor( UICodeEditor* editor ) const {
	if ( editor )
		return (UITab*)editor->getData();
	return nullptr;
}

UITabWidget* UICodeEditorSplitter::tabWidgetFromWidget( UIWidget* widget ) const {
	if ( widget )
		return ( (UITab*)widget->getData() )->getTabWidget();
	return nullptr;
}

UISplitter* UICodeEditorSplitter::splitterFromEditor( UICodeEditor* editor ) const {
	return splitterFromWidget( editor );
}

UISplitter* UICodeEditorSplitter::splitterFromWidget( UIWidget* widget ) const {
	UITabWidget* tabWidget = UITabWidget::fromOwnedNode( widget );
	if ( tabWidget && tabWidget->getParent() && tabWidget->getParent()->isType( UI_TYPE_SPLITTER ) )
		return tabWidget->getParent()->asType<UISplitter>();
	return nullptr;
}

UICodeEditor* UICodeEditorSplitter::createCodeEditor() {
	UICodeEditor* editor = UICodeEditor::NewOpt( true, true );
	TextDocument& doc = editor->getDocument();
	/* document commands */
	doc.setCommand( "move-to-previous-line", [this] {
		if ( mCurEditor )
			mCurEditor->moveToPreviousLine();
	} );
	doc.setCommand( "move-to-next-line", [this] {
		if ( mCurEditor )
			mCurEditor->moveToNextLine();
	} );
	doc.setCommand( "select-to-previous-line", [this] {
		if ( mCurEditor )
			mCurEditor->selectToPreviousLine();
	} );
	doc.setCommand( "select-to-next-line", [this] {
		if ( mCurEditor )
			mCurEditor->selectToNextLine();
	} );
	doc.setCommand( "move-scroll-up", [this] {
		if ( mCurEditor )
			mCurEditor->moveScrollUp();
	} );
	doc.setCommand( "move-scroll-down", [this] {
		if ( mCurEditor )
			mCurEditor->moveScrollDown();
	} );
	doc.setCommand( "jump-lines-up", [this] {
		if ( mCurEditor )
			mCurEditor->jumpLinesUp();
	} );
	doc.setCommand( "jump-lines-down", [this] {
		if ( mCurEditor )
			mCurEditor->jumpLinesDown();
	} );
	doc.setCommand( "indent", [this] {
		if ( mCurEditor )
			mCurEditor->indent();
	} );
	doc.setCommand( "unindent", [this] {
		if ( mCurEditor )
			mCurEditor->unindent();
	} );
	doc.setCommand( "copy", [this] {
		if ( mCurEditor )
			mCurEditor->copy();
	} );
	doc.setCommand( "cut", [this] {
		if ( mCurEditor )
			mCurEditor->cut();
	} );
	doc.setCommand( "paste", [this] {
		if ( mCurEditor )
			mCurEditor->paste();
	} );
	doc.setCommand( "font-size-grow", [this] { zoomIn(); } );
	doc.setCommand( "font-size-shrink", [this] { zoomOut(); } );
	doc.setCommand( "font-size-reset", [this] { zoomReset(); } );
	doc.setCommand( "lock", [this] {
		if ( mCurEditor ) {
			mCurEditor->setLocked( true );
			mClient->onDocumentStateChanged( mCurEditor, mCurEditor->getDocument() );
		}
	} );
	doc.setCommand( "unlock", [this] {
		if ( mCurEditor ) {
			mCurEditor->setLocked( false );
			mClient->onDocumentStateChanged( mCurEditor, mCurEditor->getDocument() );
		}
	} );
	doc.setCommand( "lock-toggle", [this] {
		if ( mCurEditor ) {
			mCurEditor->setLocked( !mCurEditor->isLocked() );
			mClient->onDocumentStateChanged( mCurEditor, mCurEditor->getDocument() );
		}
	} );
	editor->addUnlockedCommand( "copy" );
	editor->addUnlockedCommand( "select-all" );
	/* document commands */

	/* editor commands */
	doc.setCommand( "switch-to-previous-colorscheme", [this] {
		auto it = mColorSchemes.find( mCurrentColorScheme );
		setColorScheme( it == mColorSchemes.begin() ? mColorSchemes.rbegin()->first
													: ( --it )->first );
	} );

	doc.setCommand( "switch-to-next-colorscheme", [this] {
		auto it = mColorSchemes.find( mCurrentColorScheme );
		if ( ++it != mColorSchemes.end() )
			mCurrentColorScheme = it->first;
		else
			mCurrentColorScheme = mColorSchemes.begin()->first;
		applyColorScheme( mColorSchemes[mCurrentColorScheme] );
	} );
	doc.setCommand( "open-containing-folder", [this] {
		if ( mCurEditor )
			mCurEditor->openContainingFolder();
	} );
	doc.setCommand( "copy-file-path", [this] {
		if ( mCurEditor )
			mCurEditor->copyFilePath();
	} );
	doc.setCommand( "editor-go-back", [this] { goBackInNavigationHistory(); } );
	doc.setCommand( "editor-go-forward", [this] { goForwardInNavigationHistory(); } );
	/* editor commands */

	/* Splitter commands */
	registerSplitterCommands( doc );
	/* Splitter commands */

	mEditorCloseCbs[editor] = editor->connect( Event::OnClose, [this, editor]( const Event* ) {
		mEditorSelections.erase( editor );
		mEditorCloseCbs.erase( editor );
	} );
	editor->addKeyBinds( getLocalDefaultKeybindings() );
	editor->addUnlockedCommands( getUnlockedCommands() );

	if ( nullptr == mCurEditor ) {
		mAboutToAddEditor = editor;
		setCurrentEditor( editor );
		mAboutToAddEditor = nullptr;
	}
	mClient->onCodeEditorCreated( editor, doc );

	if ( mCurEditor == nullptr )
		mCurEditor = editor;
	if ( mCurWidget == nullptr )
		mCurWidget = editor;

	return editor;
}

const std::string& UICodeEditorSplitter::getCurrentColorSchemeName() const {
	return mCurrentColorScheme;
}

const SyntaxColorScheme& UICodeEditorSplitter::getCurrentColorScheme() const {
	return mColorSchemes.at( mCurrentColorScheme );
}

void UICodeEditorSplitter::setColorScheme( const std::string& name ) {
	if ( name != mCurrentColorScheme ) {
		mCurrentColorScheme = name;
		applyColorScheme( mColorSchemes[mCurrentColorScheme] );
	}
}

const std::map<std::string, SyntaxColorScheme>& UICodeEditorSplitter::getColorSchemes() const {
	return mColorSchemes;
}

bool UICodeEditorSplitter::editorExists( UICodeEditor* editor ) {
	Lock l( mTabWidgetMutex );
	for ( auto tabWidget : mTabWidgets ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			if ( editor == tabWidget->getTab( i )->getOwnedWidget() ) {
				return true;
			}
		}
	}
	return false;
}

bool UICodeEditorSplitter::loadDocument( std::shared_ptr<TextDocument> doc,
										 UICodeEditor* codeEditor ) {
	if ( nullptr == codeEditor )
		codeEditor = mCurEditor;

	if ( nullptr == codeEditor )
		return false;

	codeEditor->setColorScheme( mColorSchemes[mCurrentColorScheme] );
	codeEditor->setDocument( doc );

	return true;
}

UITabWidget* UICodeEditorSplitter::getFirstTabWidget() const {
	eeASSERT( !mTabWidgets.empty() );
	return mTabWidgets[0];
}

UITabWidget* UICodeEditorSplitter::getPreferredTabWidget() const {
	return mOpenDocumentsInMainSplit ? getFirstTabWidget() : tabWidgetFromWidget( mCurWidget );
}

UITabWidget* UICodeEditorSplitter::getCurTabWidget() const {
	return getCurWidget() ? tabWidgetFromWidget( getCurWidget() ) : nullptr;
}

std::pair<UITab*, UICodeEditor*> UICodeEditorSplitter::createEditorInNewTab() {
	auto d = createCodeEditorInTabWidget( getPreferredTabWidget() );
	if ( d.first == nullptr || d.second == nullptr ) {
		if ( !mTabWidgets.empty() && mTabWidgets[0]->getTabCount() > 0 ) {
			d = createCodeEditorInTabWidget( mTabWidgets[0] );
		} else {
			Log::error( "Couldn't createCodeEditorInTabWidget in "
						"UICodeEditorSplitter::createEditorInNewTab" );
			return d;
		}
	}
	UITabWidget* tabWidget = d.first->getTabWidget();
	tabWidget->setTabSelected( d.first );
	return d;
}

std::pair<UITab*, UICodeEditor*>
UICodeEditorSplitter::loadDocumentInNewTab( std::shared_ptr<TextDocument> doc ) {
	auto d = createCodeEditorInTabWidget( getPreferredTabWidget() );
	if ( d.first == nullptr || d.second == nullptr ) {
		if ( !mTabWidgets.empty() && mTabWidgets[0]->getTabCount() > 0 ) {
			d = createCodeEditorInTabWidget( mTabWidgets[0] );
		} else {
			Log::error( "Couldn't createCodeEditorInTabWidget in "
						"UICodeEditorSplitter::loadDocumentInNewTab" );
			return d;
		}
	}
	UITabWidget* tabWidget = d.first->getTabWidget();
	loadDocument( doc, d.second );
	tabWidget->setTabSelected( d.first );
	return d;
}

bool UICodeEditorSplitter::loadFileFromPath( const std::string& path, UICodeEditor* codeEditor ) {
	if ( FileSystem::isDirectory( path ) )
		return false;
	if ( nullptr == codeEditor )
		codeEditor = mCurEditor;
	if ( nullptr == codeEditor && !mTabWidgets.empty() )
		codeEditor = createCodeEditorInTabWidget( mTabWidgets[0] ).second;
	codeEditor->setColorScheme( mColorSchemes[mCurrentColorScheme] );
	bool isUrl = String::startsWith( path, "https://" ) || String::startsWith( path, "http://" );
	bool ret = isUrl ? codeEditor->loadAsyncFromURL(
						   path, Http::Request::FieldTable(),
						   [this, codeEditor, path]( std::shared_ptr<TextDocument>, bool ) {
							   mClient->onDocumentLoaded( codeEditor, path );
						   } )
					 : codeEditor->loadFromFile( path ) == TextDocument::LoadStatus::Loaded;
	if ( ret && !isUrl )
		mClient->onDocumentLoaded( codeEditor, path );
	return ret;
}

void UICodeEditorSplitter::loadAsyncFileFromPath(
	const std::string& path, UICodeEditor* codeEditor,
	std::function<void( UICodeEditor* codeEditor, const std::string& path )> onLoaded ) {
	if ( !mThreadPool ) {
		Log::error( "UICodeEditorSplitter::loadAsyncFileFromPath loading file async "
					"without thread pool." );
		loadFileFromPath( path );
		return;
	}
	if ( FileSystem::isDirectory( path ) )
		return;
	if ( nullptr == codeEditor )
		codeEditor = mCurEditor;
	if ( nullptr == codeEditor && !mTabWidgets.empty() )
		codeEditor = createCodeEditorInTabWidget( mTabWidgets[0] ).second;
	codeEditor->setColorScheme( mColorSchemes[mCurrentColorScheme] );
	bool isUrl = String::startsWith( path, "https://" ) || String::startsWith( path, "http://" );
	if ( isUrl ) {
		codeEditor->loadAsyncFromURL(
			path, Http::Request::FieldTable(),
			[this, codeEditor, path, onLoaded]( std::shared_ptr<TextDocument>, bool ) {
				mClient->onDocumentLoaded( codeEditor, path );
				if ( onLoaded )
					onLoaded( codeEditor, path );
			} );
	} else {
		codeEditor->loadAsyncFromFile(
			path, mThreadPool,
			[this, codeEditor, path, onLoaded]( std::shared_ptr<TextDocument>, bool ) {
				mClient->onDocumentLoaded( codeEditor, path );
				if ( onLoaded )
					onLoaded( codeEditor, path );
			} );
	}
}

std::pair<UITab*, UICodeEditor*>
UICodeEditorSplitter::loadFileFromPathInNewTab( const std::string& path ) {
	auto d = createCodeEditorInTabWidget( getPreferredTabWidget() );
	if ( d.first == nullptr || d.second == nullptr ) {
		if ( !mTabWidgets.empty() && mTabWidgets[0]->getTabCount() > 0 ) {
			d = createCodeEditorInTabWidget( mTabWidgets[0] );
		} else {
			Log::error( "Couldn't createCodeEditorInTabWidget in "
						"UICodeEditorSplitter::loadFileFromPathInNewTab" );
			return d;
		}
	}
	UITabWidget* tabWidget = d.first->getTabWidget();
	loadFileFromPath( path, d.second );
	tabWidget->setTabSelected( d.first );
	return d;
}

void UICodeEditorSplitter::loadAsyncFileFromPathInNewTab(
	const std::string& path, std::function<void( UICodeEditor*, const std::string& )> onLoaded,
	UITabWidget* tabWidget ) {
	if ( !mThreadPool ) {
		Log::error( "UICodeEditorSplitter::loadAsyncFileFromPathInNewTab loading file async "
					"without thread pool." );
		loadFileFromPathInNewTab( path );
		return;
	}
	auto d = createCodeEditorInTabWidget( tabWidget );
	if ( d.first == nullptr || d.second == nullptr ) {
		if ( !mTabWidgets.empty() && mTabWidgets[0]->getTabCount() > 0 ) {
			d = createCodeEditorInTabWidget( mTabWidgets[0] );
		} else {
			Log::error( "Couldn't createCodeEditorInTabWidget in "
						"UICodeEditorSplitter::loadAsyncFileFromPathInNewTab" );
			return;
		}
	}
	UITab* addedTab = d.first;
	// Creation may have fallen back to the main split when no destination was supplied.
	tabWidget = addedTab->getTabWidget();
	loadAsyncFileFromPath( path, d.second, std::move( onLoaded ) );
	tabWidget->setTabSelected( addedTab );
}

void UICodeEditorSplitter::loadAsyncFileFromPathInNewTab(
	const std::string& path, std::function<void( UICodeEditor*, const std::string& )> onLoaded ) {
	loadAsyncFileFromPathInNewTab( path, std::move( onLoaded ), getPreferredTabWidget() );
}

void UICodeEditorSplitter::setCurrentEditor( UICodeEditor* editor ) {
	eeASSERT( checkEditorExists( editor ) );
	if ( !isWidgetInAnyWidget( editor ) ) {
		eeASSERT( true ); // This should not happen by design
		return;
	}
	bool isNew = mCurEditor != editor;
	bool isNewW = mCurWidget != editor;
	mCurEditor = editor;
	mCurWidget = editor;
	if ( isNewW )
		mClient->onWidgetFocusChange( editor );
	if ( isNew )
		mClient->onCodeEditorFocusChange( editor );
	if ( editor )
		mClient->onDocumentStateChanged( editor, editor->getDocument() );
}

void UICodeEditorSplitter::setCurrentWidget( UIWidget* curWidget ) {
	if ( curWidget == nullptr ) {
		if ( mCurEditor ) {
			mCurWidget = mCurEditor;
			mClient->onWidgetFocusChange( curWidget );
		} else {
			// Should never happen: curWidget == nullptr is passed when a terminal is moved outside
			// the splitter
			auto editor = getSomeEditor();
			if ( editor )
				setCurrentWidget( editor );
		}
		return;
	}
	if ( curWidget->isType( UI_TYPE_CODEEDITOR ) ) {
		setCurrentEditor( curWidget->asType<UICodeEditor>() );
		return;
	}
	bool isNewW = mCurWidget != curWidget;
	mCurWidget = curWidget;
	if ( isNewW )
		mClient->onWidgetFocusChange( curWidget );
}

std::pair<UITab*, UICodeEditor*>
UICodeEditorSplitter::createCodeEditorInTabWidget( UITabWidget* tabWidget ) {
	eeASSERT( curWidgetExists() );
	if ( nullptr == tabWidget )
		return std::make_pair( (UITab*)nullptr, (UICodeEditor*)nullptr );
	UICodeEditor* editor = createCodeEditor();
	mAboutToAddEditor = editor;
	UITab* tab = tabWidget->add( editor->getDocument().getFilename(), editor );
	editor->setData( (UintPtr)tab );
	DocEvent docEvent( editor, &editor->getDocument(), Event::OnEditorTabReady );
	editor->sendEvent( static_cast<const Event*>( &docEvent ) );
	mAboutToAddEditor = nullptr;
	mFirstCodeEditor = false;
	mClient->onTabCreated( tab, editor );
	return std::make_pair( tab, editor );
}

std::pair<UITab*, UIWidget*>
UICodeEditorSplitter::createWidget( UIWidget* widget, const std::string& tabName, bool focus ) {
	UITabWidget* tabWidget = nullptr;

	UIWidget* curWidget = getCurWidget();
	if ( !curWidget ) {
		Log::error( "UICodeEditorSplitter::createWidget curWidget was nullptr!" );
		return std::make_pair( (UITab*)nullptr, (UIWidget*)nullptr );
	}
	tabWidget = tabWidgetFromWidget( curWidget );

	if ( !tabWidget ) {
		if ( !getTabWidgets().empty() ) {
			tabWidget = getTabWidgets()[0];
		} else {
			return std::make_pair( (UITab*)nullptr, (UIWidget*)nullptr );
		}
	}

	return createWidgetInTabWidget( tabWidget, widget, tabName, focus );
}

std::pair<UITab*, UIWidget*>
UICodeEditorSplitter::createWidgetInTabWidget( UITabWidget* tabWidget, UIWidget* widget,
											   const std::string& tabName, bool focus ) {
	eeASSERT( curWidgetExists() );
	if ( nullptr == tabWidget )
		return std::make_pair( (UITab*)nullptr, (UIWidget*)nullptr );
	UITab* tab = tabWidget->add( tabName, widget );
	widget->setData( (UintPtr)tab );
	if ( focus )
		tabWidget->setTabSelected( tab );
	mClient->onTabCreated( tab, widget );
	return std::make_pair( tab, widget );
}

std::vector<std::pair<UITab*, UITabWidget*>>
UICodeEditorSplitter::getTabFromOwnedWidgetId( const std::string& id ) {
	std::vector<std::pair<UITab*, UITabWidget*>> ret;
	forEachTabWidget( [&ret, &id]( UITabWidget* tabWidget ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); ++i ) {
			UITab* tab = tabWidget->getTab( i );
			Node* ownedNode = tab->getOwnedWidget();
			if ( ownedNode->isWidget() && ownedNode->asType<UIWidget>()->getId() == id ) {
				ret.push_back( { tab, tabWidget } );
			}
		}
	} );
	return ret;
}

bool UICodeEditorSplitter::ownedWidgetExists( UIWidget* widget ) {
	if ( !widget )
		return false;
	bool found = false;
	forEachTabWidgetStoppable( [&found, widget]( UITabWidget* tabWidget ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); ++i ) {
			UITab* tab = tabWidget->getTab( i );
			if ( tab->getOwnedWidget() == widget ) {
				found = true;
				return true;
			}
		}
		return false;
	} );
	return found;
}

bool UICodeEditorSplitter::removeTabWithOwnedWidgetId( const std::string& id, bool destroyOwnedNode,
													   bool immediateClose ) {
	auto ret = getTabFromOwnedWidgetId( id );
	if ( ret.empty() )
		return false;

	for ( const auto& r : ret )
		r.second->removeTab( r.first, destroyOwnedNode, immediateClose );

	return true;
}

void UICodeEditorSplitter::setPreviewTab( UITab* tab ) {
	if ( !tab || isPreviewTab( tab ) || !tab->getTabWidget() || !tab->getOwnedWidget() )
		return;

	const auto isDirty = []( UITab* tab ) {
		return tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) &&
			   tab->getOwnedWidget()->asType<UICodeEditor>()->isDirty();
	};

	if ( isDirty( tab ) )
		return;

	UITab* replaced = getPreviewTab( tab->getTabWidget() );
	tab->addClass( PreviewTabClass );

	if ( mEventCbs.find( tab ) == mEventCbs.end() ) {
		// These stay connected until the tab is closed: keepTab() is called from them.
		auto& connections = mEventCbs[tab];
		connections += tab->connect( Event::MouseDoubleClick, [this]( const Event* event ) {
			if ( event->asMouseEvent()->getFlags() & EE_BUTTON_LMASK )
				keepTab( event->getNode()->asType<UITab>() );
		} );
		connections += tab->connect( Event::OnDragStart, [this]( const Event* event ) {
			UITab* tab = event->getNode()->asType<UITab>();
			mPreviewTabDragIndex = tab->getTabWidget()->getTabIndex( tab );
		} );
		// A click with a shaky hand also starts a drag: only a tab that changed its place is kept.
		connections += tab->connect( Event::OnDragStop, [this]( const Event* event ) {
			UITab* tab = event->getNode()->asType<UITab>();
			if ( tab->getTabWidget() &&
				 tab->getTabWidget()->getTabIndex( tab ) != mPreviewTabDragIndex )
				keepTab( tab );
		} );
	}

	if ( !replaced )
		return;

	if ( isDirty( replaced ) ) {
		keepTab( replaced );
		return;
	}

	UIWidget* widget = replaced->getOwnedWidget()->asType<UIWidget>();
	widget->addClass( PreviewReplacedClass );
	closeTab( widget, UITabWidget::FocusTabBehavior::Default );
}

void UICodeEditorSplitter::keepTab( UITab* tab ) {
	if ( isPreviewTab( tab ) )
		tab->removeClass( PreviewTabClass );
}

void UICodeEditorSplitter::keepAllTabs() {
	forEachTab( [this]( UITab* tab ) { keepTab( tab ); } );
}

bool UICodeEditorSplitter::isPreviewTab( const UITab* tab ) const {
	return tab && tab->hasClass( PreviewTabClass );
}

UITab* UICodeEditorSplitter::getPreviewTab( UITabWidget* tabWidget ) const {
	if ( !tabWidget )
		return nullptr;
	for ( Uint32 i = 0; i < tabWidget->getTabCount(); i++ )
		if ( isPreviewTab( tabWidget->getTab( i ) ) )
			return tabWidget->getTab( i );
	return nullptr;
}

void UICodeEditorSplitter::removeUnusedTab( UITabWidget* tabWidget, bool destroyOwnedNode,
											bool immediateClose ) {
	if ( tabWidget && tabWidget->getTabCount() >= 2 &&
		 tabWidget->getTab( 0 )->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) &&
		 tabWidget->getTab( 0 )
			 ->getOwnedWidget()
			 ->asType<UICodeEditor>()
			 ->getDocument()
			 .isEmpty() ) {
		tabWidget->removeTab( (Uint32)0, destroyOwnedNode, immediateClose );
	}
}

UITabWidget* UICodeEditorSplitter::createTabWidget( Node* parent ) {
	UITabWidget* tabWidget = UITabWidget::New();
	tabWidget->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	tabWidget->setParent( parent );
	tabWidget->setTabsClosable( true );
	tabWidget->setHideTabBarOnSingleTab( mHideTabBarOnSingleTab );
	tabWidget->setHideTabBar( mHideTabBar );
	tabWidget->setAllowRearrangeTabs( true );
	tabWidget->setAllowDragAndDropTabs( true );
	tabWidget->setAllowSwitchTabsInEmptySpaces( true );
	tabWidget->setEnabledCreateContextMenu( true );
	tabWidget->setFocusTabBehavior( UITabWidget::FocusTabBehavior::FocusOrder );
	if ( mVisualSplitting ) {
		tabWidget->setSplitFunction(
			[this]( SplitDirection dir, UITabWidget* widget ) -> UITabWidget* {
				return splitTabWidget( dir, widget );
			},
			mVisualSplitEdgePercent );
	}
	auto& tabWidgetCbs = mEventCbs[tabWidget];
	tabWidgetCbs += tabWidget->connect( Event::OnTabSelected, [this]( const Event* event ) {
		UITabWidget* tabWidget = event->getNode()->asType<UITabWidget>();
		eeASSERT( nullptr != tabWidget && nullptr != tabWidget->getTabSelected() &&
				  nullptr != tabWidget->getTabSelected()->getOwnedWidget() );
		if ( !isWidgetInAnyWidget(
				 tabWidget->getTabSelected()->getOwnedWidget()->asType<UIWidget>() ) )
			return;

		if ( tabWidget->getTabSelected()->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
			setCurrentEditor(
				tabWidget->getTabSelected()->getOwnedWidget()->asType<UICodeEditor>() );
		} else {
			setCurrentWidget( tabWidget->getTabSelected()->getOwnedWidget()->asType<UIWidget>() );
		}
	} );
	tabWidget->setTabTryCloseCallback(
		[this]( UITab* tab, UITabWidget::FocusTabBehavior focusTabBehavior ) -> bool {
			if ( tab->getOwnedWidget() &&
				 tryTabClose( tab->getOwnedWidget()->asType<UIWidget>(), focusTabBehavior ) ) {
				closeTab( tab->getOwnedWidget()->asType<UIWidget>(),
						  UITabWidget::FocusTabBehavior::Default );
			}
			return false;
		} );
	tabWidgetCbs += tabWidget->connect( Event::OnTabAdded, [this]( const Event* event ) {
		const auto* tabEvent = static_cast<const TabEvent*>( event );
		// A new tab is never a preview yet: this one was moved from another tab widget.
		keepTab( tabEvent->getTab() );
		Node* ownedNode = tabEvent->getTab()->getOwnedWidget();
		if ( ownedNode && ownedNode->isWidget() )
			attachWidgetEvents( ownedNode->asType<UIWidget>() );
	} );
	tabWidgetCbs += tabWidget->connect( Event::OnTabClosed, [this]( const Event* event ) {
		onTabClosed( static_cast<const TabEvent*>( event ) );
	} );
	if ( mOnTabWidgetCreateCb )
		mOnTabWidgetCreateCb( tabWidget );
	Lock l( mTabWidgetMutex );
	mTabWidgets.push_back( tabWidget );
	return tabWidget;
}

UITabWidget* UICodeEditorSplitter::createEditorWithTabWidget( Node* parent, bool openCurEditor ) {
	eeASSERT( curWidgetExists() );
	if ( nullptr == mBaseLayout )
		mBaseLayout = parent;
	UICodeEditor* prevCurEditor = mCurEditor;
	UITabWidget* tabWidget = createTabWidget( parent );
	auto editorData = createCodeEditorInTabWidget( tabWidget );
	if ( editorData.first == nullptr || editorData.second == nullptr ) {
		if ( !mTabWidgets.empty() && mTabWidgets[0]->getTabCount() > 0 ) {
			editorData = createCodeEditorInTabWidget( mTabWidgets[0] );
		} else {
			Log::error( "Couldn't createCodeEditorInTabWidget in "
						"UICodeEditorSplitter::createEditorWithTabWidget" );
			return nullptr;
		}
	}
	mAboutToAddEditor = editorData.second;
	// Open same document in the new split
	if ( openCurEditor && prevCurEditor && prevCurEditor != editorData.second &&
		 !prevCurEditor->getDocument().isEmpty() ) {
		editorData.second->setDocument( prevCurEditor->getDocumentRef() );
		editorData.second->goToLine( prevCurEditor->getDocument().getSelection().start() );
		auto path( editorData.second->getDocument().getFilePath() );
		if ( !path.empty() )
			editorData.first->setTooltipText( path );
	}
	mAboutToAddEditor = nullptr;
	return tabWidget;
}

UITab* UICodeEditorSplitter::isDocumentOpen( const std::string& path,
											 bool checkOnlyInCurrentTabWidget,
											 bool checkOpeningDocuments ) const {
	return isDocumentOpen( URI( "file://" + path ), checkOnlyInCurrentTabWidget,
						   checkOpeningDocuments );
}

UITab* findDocument( UITabWidget* tabWidget, const URI& uri, bool checkOpeningDocuments ) {
	if ( nullptr == tabWidget )
		return nullptr;
	for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
		UITab* tab = tabWidget->getTab( i );
		if ( !tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) )
			continue;
		UICodeEditor* editor = tab->getOwnedWidget()->asType<UICodeEditor>();

		if ( editor->getDocument().getURI() == uri ||
			 ( checkOpeningDocuments && editor->getDocument().getLoadingFileURI() == uri ) ) {
			return tab;
		}
	}
	return nullptr;
}

UITab* UICodeEditorSplitter::isDocumentOpen( const URI& uri, bool checkOnlyInCurrentTabWidget,
											 bool checkOpeningDocuments ) const {
	if ( checkOnlyInCurrentTabWidget ) {
		return findDocument( tabWidgetFromEditor( mCurEditor ), uri, checkOpeningDocuments );
	} else {
		// First check in the current tab widget
		UITabWidget* curTabWidget = tabWidgetFromEditor( mCurEditor );
		UITab* tab = nullptr;
		if ( ( tab = findDocument( curTabWidget, uri, checkOpeningDocuments ) ) )
			return tab;

		for ( auto tabWidget : mTabWidgets ) {
			if ( tabWidget == curTabWidget )
				continue;
			if ( ( tab = findDocument( tabWidget, uri, checkOpeningDocuments ) ) )
				return tab;
		}
	}
	return nullptr;
}

UICodeEditor* UICodeEditorSplitter::editorFromTab( UITab* tab ) const {
	return tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR )
			   ? tab->getOwnedWidget()->asType<UICodeEditor>()
			   : nullptr;
}

UICodeEditor* UICodeEditorSplitter::findEditorFromPath( const std::string& path ) {
	UICodeEditor* editor = nullptr;
	forEachEditorStoppable( [&]( UICodeEditor* curEditor ) -> bool {
		if ( curEditor->getDocument().getFilePath() == path ) {
			editor = curEditor;
			return true;
		}
		return false;
	} );
	return editor;
}

void UICodeEditorSplitter::applyColorScheme( const SyntaxColorScheme& colorScheme ) {
	forEachEditor(
		[&colorScheme]( UICodeEditor* editor ) { editor->setColorScheme( colorScheme ); } );
	forEachWidgetType( UI_TYPE_DIFF_VIEW, [&colorScheme]( UIWidget* widget ) {
		widget->asType<UIDiffView>()->setSyntaxColorScheme( colorScheme );
	} );
	mClient->onColorSchemeChanged( mCurrentColorScheme );
}

void UICodeEditorSplitter::forEachWidgetClass( const std::string& className,
											   std::function<void( UIWidget* )> run ) const {
	Node* node;
	UIWidget* widget;
	for ( auto tabWidget : mTabWidgets ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			node = tabWidget->getTab( i )->getOwnedWidget();
			if ( node && node->isWidget() ) {
				widget = node->asType<UIWidget>();
				if ( widget->hasClass( className ) )
					run( widget );
			}
		}
	}
}

void UICodeEditorSplitter::forEachWidgetClassStoppable(
	const std::string& className, std::function<bool( UIWidget* )> run ) const {
	Node* node;
	UIWidget* widget;
	for ( auto tabWidget : mTabWidgets ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			node = tabWidget->getTab( i )->getOwnedWidget();
			if ( node && node->isWidget() ) {
				widget = node->asType<UIWidget>();
				if ( widget->hasClass( className ) && run( widget ) )
					return;
			}
		}
	}
}

void UICodeEditorSplitter::forEachWidgetType( const UINodeType& nodeType,
											  std::function<void( UIWidget* )> run ) const {
	Node* node;
	UIWidget* widget;
	for ( auto tabWidget : mTabWidgets ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			node = tabWidget->getTab( i )->getOwnedWidget();
			if ( node && node->isWidget() ) {
				widget = node->asType<UIWidget>();
				if ( widget->isType( nodeType ) )
					run( widget );
			}
		}
	}
}

void UICodeEditorSplitter::forEachWidgetTypeStoppable(
	const UINodeType& nodeType, std::function<bool( UIWidget* )> run ) const {
	Node* node;
	UIWidget* widget;
	for ( auto tabWidget : mTabWidgets ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			node = tabWidget->getTab( i )->getOwnedWidget();
			if ( node && node->isWidget() ) {
				widget = node->asType<UIWidget>();
				if ( widget->isType( nodeType ) && run( widget ) )
					return;
			}
		}
	}
}

void UICodeEditorSplitter::forEachEditor( std::function<void( UICodeEditor* )> run ) const {
	for ( auto tabWidget : mTabWidgets )
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			if ( tabWidget->getTab( i )->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) )
				run( tabWidget->getTab( i )->getOwnedWidget()->asType<UICodeEditor>() );
		}
}

void UICodeEditorSplitter::forEachDoc( std::function<void( TextDocument& )> run ) const {
	std::unordered_set<TextDocument*> docs;
	forEachEditor(
		[&docs]( UICodeEditor* editor ) { docs.insert( editor->getDocumentRef().get() ); } );
	for ( auto doc : docs )
		run( *doc );
}

void UICodeEditorSplitter::forEachDocSharedPtr(
	std::function<void( std::shared_ptr<TextDocument> )> run ) const {
	std::unordered_map<TextDocument*, std::shared_ptr<TextDocument>> docs;
	forEachEditor( [&docs]( UICodeEditor* editor ) {
		docs.insert( { editor->getDocumentRef().get(), editor->getDocumentRef() } );
	} );
	for ( const auto& doc : docs )
		run( doc.second );
}

void UICodeEditorSplitter::forEachTabWidget( std::function<void( UITabWidget* )> run ) const {
	for ( auto widget : mTabWidgets )
		run( widget );
}

void UICodeEditorSplitter::forEachTabWidgetStoppable(
	std::function<bool( UITabWidget* )> run ) const {
	for ( auto widget : mTabWidgets )
		if ( run( widget ) )
			return;
}

void UICodeEditorSplitter::forEachTab( std::function<void( UITab* )> run ) const {
	for ( auto tabWidget : mTabWidgets )
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ )
			run( tabWidget->getTab( i ) );
}

void UICodeEditorSplitter::forEachEditorStoppable(
	std::function<bool( UICodeEditor* )> run ) const {
	for ( auto tabWidget : mTabWidgets ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			if ( tabWidget->getTab( i )->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) &&
				 run( tabWidget->getTab( i )->getOwnedWidget()->asType<UICodeEditor>() ) ) {
				return;
			}
		}
	}
}

void UICodeEditorSplitter::forEachWidgetStoppable( std::function<bool( UIWidget* )> run ) const {
	for ( auto tabWidget : mTabWidgets ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			if ( tabWidget->getTab( i )->getOwnedWidget()->isWidget() &&
				 run( tabWidget->getTab( i )->getOwnedWidget()->asType<UIWidget>() ) ) {
				return;
			}
		}
	}
}

void UICodeEditorSplitter::forEachWidget( std::function<void( UIWidget* )> run ) const {
	for ( auto tabWidget : mTabWidgets ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			if ( tabWidget->getTab( i )->getOwnedWidget()->isWidget() )
				run( tabWidget->getTab( i )->getOwnedWidget()->asType<UIWidget>() );
		}
	}
}

void UICodeEditorSplitter::forEachDocStoppable( std::function<bool( TextDocument& )> run ) const {
	for ( auto tabWidget : mTabWidgets ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
			if ( tabWidget->getTab( i )->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) &&
				 run( *tabWidget->getTab( i )
						   ->getOwnedWidget()
						   ->asType<UICodeEditor>()
						   ->getDocumentRef()
						   .get() ) ) {
				return;
			}
		}
	}
}

std::shared_ptr<TextDocument> UICodeEditorSplitter::findDocFromURI( const URI& uri ) {
	std::unordered_set<std::shared_ptr<TextDocument>> docs;
	forEachEditor( [&docs]( UICodeEditor* editor ) { docs.insert( editor->getDocumentRef() ); } );
	for ( const auto& doc : docs ) {
		if ( doc->getURI() == uri )
			return doc;
	}
	return {};
}

std::shared_ptr<TextDocument> UICodeEditorSplitter::findDocFromPath( const std::string& path ) {
	std::unordered_set<std::shared_ptr<TextDocument>> docs;
	forEachEditor( [&docs]( UICodeEditor* editor ) { docs.insert( editor->getDocumentRef() ); } );
	for ( const auto& doc : docs ) {
		if ( doc->getFilePath() == path )
			return doc;
	}
	return {};
}

bool UICodeEditorSplitter::getHideTabBarOnSingleTab() const {
	return mHideTabBarOnSingleTab;
}

void UICodeEditorSplitter::setHideTabBarOnSingleTab( bool hideTabBarOnSingleTab ) {
	if ( hideTabBarOnSingleTab != mHideTabBarOnSingleTab ) {
		mHideTabBarOnSingleTab = hideTabBarOnSingleTab;

		for ( auto widget : mTabWidgets )
			widget->setHideTabBarOnSingleTab( hideTabBarOnSingleTab );
	}
}

void UICodeEditorSplitter::setHideTabBar( bool hideTabBar ) {
	if ( hideTabBar != mHideTabBar ) {
		mHideTabBar = hideTabBar;

		for ( auto widget : mTabWidgets )
			widget->setHideTabBar( hideTabBar );
	}
}

const std::vector<UITabWidget*>& UICodeEditorSplitter::getTabWidgets() const {
	return mTabWidgets;
}

Node* UICodeEditorSplitter::getBaseLayout() const {
	return mBaseLayout;
}

UIWidget* UICodeEditorSplitter::getCurWidget() const {
	return mCurWidget;
}

std::vector<UICodeEditor*> UICodeEditorSplitter::getAllEditors() {
	std::vector<UICodeEditor*> editors;
	forEachEditor( [&editors]( UICodeEditor* editor ) { editors.push_back( editor ); } );
	return editors;
}

bool UICodeEditorSplitter::isAnyEditorDirty() {
	bool any = false;
	forEachEditorStoppable( [&any]( UICodeEditor* editor ) {
		if ( editor->isDirty() ) {
			any = true;
			return true;
		}
		return false;
	} );
	return any;
}

bool UICodeEditorSplitter::allEditorsEmpty() {
	bool empty = true;
	forEachEditor( [&empty]( UICodeEditor* editor ) {
		empty &= editor->getDocument().isEmpty();
		return false;
	} );
	return empty;
}

void UICodeEditorSplitter::zoomIn() {
	forEachEditor( []( UICodeEditor* editor ) { editor->fontSizeGrow(); } );
}

void UICodeEditorSplitter::zoomOut() {
	forEachEditor( []( UICodeEditor* editor ) { editor->fontSizeShrink(); } );
}

void UICodeEditorSplitter::zoomReset() {
	forEachEditor( []( UICodeEditor* editor ) { editor->fontSizeReset(); } );
}

bool UICodeEditorSplitter::tryCodeEditorClose( UICodeEditor* editor,
											   UITabWidget::FocusTabBehavior focusTabBehavior,
											   std::function<void()> onMsgBoxCloseCb ) {
	if ( !editor )
		return true;

	if ( editor->isType( UI_TYPE_CODEEDITOR ) && nullptr != editor && editor->isDirty() &&
		 countEditorsOpeningDoc( editor->getDocument() ) == 1 ) {
		if ( nullptr != mTryCloseMsgBox )
			return false;
		mTryCloseMsgBox = UIMessageBox::New(
			UIMessageBox::OK_CANCEL,
			String::format( editor->getUISceneNode()
								->i18n( "confirm_close_tab",
										"Do you really want to close this tab?\nAll changes in "
										"\"%s\" will be lost." )
								.toUtf8(),
							editor->getDocument().getFilename() ) );
		mTryCloseMsgBox->on( Event::OnConfirm, [this, editor, focusTabBehavior]( const Event* ) {
			closeTab( editor, focusTabBehavior );
		} );
		mTryCloseMsgBox->on( Event::OnClose, [this, onMsgBoxCloseCb]( const Event* ) {
			mTryCloseMsgBox = nullptr;
			if ( !SceneManager::instance()->isShuttingDown() && mCurEditor )
				mCurEditor->setFocus();
			if ( onMsgBoxCloseCb )
				onMsgBoxCloseCb();
		} );
		mTryCloseMsgBox->setTitle(
			editor->getUISceneNode()->i18n( "ask_close_tab", "Close Tab?" ) );
		mTryCloseMsgBox->center();
		mTryCloseMsgBox->showWhenReady();
		return false;
	}

	return true;
}

bool UICodeEditorSplitter::tryTabClose( UIWidget* widget,
										UITabWidget::FocusTabBehavior focusTabBehavior,
										std::function<void()> onMsgBoxCloseCb ) {
	if ( !widget )
		return true;

	if ( mTabTryCloseCb )
		return mTabTryCloseCb( widget, focusTabBehavior, onMsgBoxCloseCb );

	if ( widget->isType( UI_TYPE_CODEEDITOR ) ) {
		return tryCodeEditorClose( widget->asType<UICodeEditor>(), focusTabBehavior,
								   onMsgBoxCloseCb );
	}

	return true;
}

void UICodeEditorSplitter::closeAllTabs( std::vector<UITab*> tabs,
										 UITabWidget::FocusTabBehavior focusTabBehavior ) {
	while ( !tabs.empty() ) {
		UITab* tab = tabs.back();
		if ( tab && !tryTabClose( tab->getOwnedWidget()->asType<UIWidget>(), focusTabBehavior,
								  [this, tabs, focusTabBehavior]() mutable {
									  tabs.pop_back();
									  closeAllTabs( tabs, focusTabBehavior );
								  } ) ) {
			return;
		} else {
			closeTab( tab->getOwnedWidget()->asType<UIWidget>(),
					  UITabWidget::FocusTabBehavior::Default );
			tabs.pop_back();
		}
	}
}

bool UICodeEditorSplitter::tryCloseAllTabs( UIWidget* widget,
											UITabWidget::FocusTabBehavior focusTabBehavior ) {
	UITabWidget* tabW = tabWidgetFromWidget( widget );
	if ( !tabW )
		return false;

	size_t tabCount = tabW->getTabCount();
	std::vector<UITab*> tabs;
	for ( size_t i = 0; i < tabCount; i++ ) {
		if ( tabW->getTab( i )->getOwnedWidget() )
			tabs.push_back( tabW->getTab( i ) );
	}

	closeAllTabs( tabs, focusTabBehavior );

	return true;
}

bool UICodeEditorSplitter::tryCloseOtherTabs( UIWidget* widget,
											  UITabWidget::FocusTabBehavior focusTabBehavior ) {
	UITabWidget* tabW = tabWidgetFromWidget( widget );
	if ( !tabW )
		return false;

	size_t tabCount = tabW->getTabCount();
	std::vector<UITab*> tabs;
	for ( size_t i = 0; i < tabCount; i++ ) {
		if ( tabW->getTab( i )->getOwnedWidget() != widget )
			tabs.push_back( tabW->getTab( i ) );
	}

	closeAllTabs( tabs, focusTabBehavior );

	return true;
}

bool UICodeEditorSplitter::tryCloseCleanTabs( UIWidget* widget,
											  UITabWidget::FocusTabBehavior focusTabBehavior ) {
	UITabWidget* tabW = tabWidgetFromWidget( widget );
	if ( !tabW )
		return false;

	size_t tabCount = tabW->getTabCount();
	std::vector<UITab*> tabs;
	for ( size_t i = 0; i < tabCount; i++ ) {
		UITab* tab = tabW->getTab( i );
		UIWidget* widget =
			tab->getOwnedWidget()->isWidget() ? tab->getOwnedWidget()->asType<UIWidget>() : nullptr;
		if ( widget && widget->isType( UI_TYPE_CODEEDITOR ) &&
			 !widget->asType<UICodeEditor>()->isDirty() )
			tabs.push_back( tabW->getTab( i ) );
	}

	closeAllTabs( tabs, focusTabBehavior );

	return true;
}

bool UICodeEditorSplitter::tryCloseTabsToDirection( UIWidget* widget,
													UITabWidget::FocusTabBehavior focusTabBehavior,
													bool toTheRight ) {
	UITabWidget* tabW = tabWidgetFromWidget( widget );
	if ( !tabW )
		return false;

	UITab* tab = tabW->getTabFromOwnedWidget( widget );
	if ( !tab )
		return false;
	size_t tabIndex = tabW->getTabIndex( tab );
	if ( tabIndex == eeINDEX_NOT_FOUND )
		return false;

	size_t tabCount = tabW->getTabCount();
	std::vector<UITab*> tabs;

	if ( toTheRight ) {
		for ( size_t i = tabIndex + 1; i < tabCount; i++ )
			tabs.push_back( tabW->getTab( i ) );
	} else {
		for ( size_t i = 0; i < tabIndex; i++ )
			tabs.push_back( tabW->getTab( i ) );
	}

	closeAllTabs( tabs, focusTabBehavior );

	return true;
}

void UICodeEditorSplitter::closeTab( UIWidget* widget,
									 UITabWidget::FocusTabBehavior focusTabBehavior ) {
	if ( widget ) {
		if ( widget->isType( UI_TYPE_CODEEDITOR ) ) {
			UICodeEditor* editor = widget->asType<UICodeEditor>();
			UITabWidget* tabWidget = tabWidgetFromEditor( editor );
			if ( tabWidget ) {
				if ( !( editor->getDocument().isEmpty() &&
						!tabWidget->getParent()->isType( UI_TYPE_SPLITTER ) &&
						tabWidget->getTabCount() == 1 ) ||
					 !editor->getDocument().isUntitledEmpty() ) {
					tabWidget->removeTab( (UITab*)editor->getData(), true, false,
										  focusTabBehavior );
				} else {
					return;
				}
			}
		} else {
			UITabWidget* tabWidget = tabWidgetFromWidget( widget );
			if ( tabWidget )
				tabWidget->removeTab( (UITab*)widget->getData(), true, false, focusTabBehavior );
		}
		if ( mCurEditor == widget )
			mCurEditor = nullptr;
		if ( mCurWidget == widget )
			mCurWidget = nullptr;
	}
}

bool UICodeEditorSplitter::curEditorExistsAndFocused() const {
	return mCurEditor && mCurEditor == mCurWidget;
}

UISplitter* UICodeEditorSplitter::split( const SplitDirection& direction, UIWidget* widget,
										 bool openCurEditor ) {
	if ( !widget || ( mCanCreateSplitFn && !mCanCreateSplitFn( direction, widget ) ) )
		return nullptr;
	UIOrientation orientation =
		direction == SplitDirection::Left || direction == SplitDirection::Right
			? UIOrientation::Horizontal
			: UIOrientation::Vertical;
	UITabWidget* tabWidget = tabWidgetFromWidget( widget );
	if ( !tabWidget )
		return nullptr;
	Node* parent = tabWidget->getParent();
	UISplitter* parentSplitter = nullptr;
	bool wasFirst = true;

	if ( parent->isType( UI_TYPE_SPLITTER ) ) {
		parentSplitter = parent->asType<UISplitter>();
		wasFirst = parentSplitter->getFirstWidget() == tabWidget;
		if ( !parentSplitter->isFull() ) {
			parentSplitter->setOrientation( orientation );
			createEditorWithTabWidget( parentSplitter );
			if ( direction == SplitDirection::Left || direction == SplitDirection::Top )
				parentSplitter->swap();
			return nullptr;
		}
	}

	UISplitter* splitter = UISplitter::New();
	splitter->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	splitter->setOrientation( orientation );
	tabWidget->detach();
	splitter->setParent( parent );
	tabWidget->setParent( splitter );
	createEditorWithTabWidget( splitter, openCurEditor );
	if ( direction == SplitDirection::Left || direction == SplitDirection::Top )
		splitter->swap();

	if ( parentSplitter ) {
		if ( wasFirst && parentSplitter->getFirstWidget() != splitter ) {
			parentSplitter->swap();
		} else if ( !wasFirst && parentSplitter->getLastWidget() != splitter ) {
			parentSplitter->swap();
		}
	}

	return splitter;
}

void UICodeEditorSplitter::setCanCreateSplitFn(
	std::function<bool( SplitDirection direction, UIWidget* tabWidget )> fn ) {
	mCanCreateSplitFn = fn;
}

UITabWidget* UICodeEditorSplitter::splitTabWidget( SplitDirection direction,
												   UITabWidget* tabWidget ) {
	if ( !tabWidget || ( mCanCreateSplitFn && !mCanCreateSplitFn( direction, tabWidget ) ) )
		return nullptr;
	UIOrientation orientation =
		direction == SplitDirection::Left || direction == SplitDirection::Right
			? UIOrientation::Horizontal
			: UIOrientation::Vertical;
	Node* parent = tabWidget->getParent();
	UISplitter* parentSplitter = nullptr;
	bool wasFirst = true;

	if ( parent->isType( UI_TYPE_SPLITTER ) ) {
		parentSplitter = parent->asType<UISplitter>();
		wasFirst = parentSplitter->getFirstWidget() == tabWidget;
		if ( !parentSplitter->isFull() ) {
			parentSplitter->setOrientation( orientation );
			UITabWidget* newTabWidget = createTabWidget( parentSplitter );
			if ( direction == SplitDirection::Left || direction == SplitDirection::Top )
				parentSplitter->swap();
			return newTabWidget;
		}
	}

	UISplitter* splitter = UISplitter::New();
	splitter->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	splitter->setOrientation( orientation );
	tabWidget->detach();
	splitter->setParent( parent );
	tabWidget->setParent( splitter );
	UITabWidget* newTabWidget = createTabWidget( splitter );
	if ( direction == SplitDirection::Left || direction == SplitDirection::Top )
		splitter->swap();

	if ( parentSplitter ) {
		if ( wasFirst && parentSplitter->getFirstWidget() != splitter ) {
			parentSplitter->swap();
		} else if ( !wasFirst && parentSplitter->getLastWidget() != splitter ) {
			parentSplitter->swap();
		}
	}

	return newTabWidget;
}

void UICodeEditorSplitter::switchToTab( Int32 index ) {
	UITabWidget* tabWidget = tabWidgetFromWidget( mCurWidget );
	if ( tabWidget ) {
		tabWidget->setTabSelected( eeclamp<Int32>( index, 0, tabWidget->getTabCount() - 1 ) );
	}
}

UITabWidget* UICodeEditorSplitter::findPreviousSplit( UIWidget* widget ) {
	if ( !widget )
		return nullptr;
	UISplitter* splitter = splitterFromWidget( widget );
	if ( !splitter )
		return nullptr;
	UITabWidget* tabWidget = tabWidgetFromWidget( widget );
	if ( tabWidget ) {
		auto it = std::find( mTabWidgets.rbegin(), mTabWidgets.rend(), tabWidget );
		if ( it != mTabWidgets.rend() && ++it != mTabWidgets.rend() ) {
			return *it;
		}
	}
	return nullptr;
}

void UICodeEditorSplitter::switchPreviousSplit( UIWidget* widget ) {
	UITabWidget* tabWidget = findPreviousSplit( widget );
	if ( tabWidget && tabWidget->getTabSelected() &&
		 tabWidget->getTabSelected()->getOwnedWidget() ) {
		tabWidget->getTabSelected()->getOwnedWidget()->setFocus();
	} else {
		tabWidget = findNextSplit( widget );
		if ( tabWidget && tabWidget->getTabSelected() &&
			 tabWidget->getTabSelected()->getOwnedWidget() ) {
			tabWidget->getTabSelected()->getOwnedWidget()->setFocus();
		}
	}
}

UITabWidget* UICodeEditorSplitter::findNextSplit( UIWidget* widget ) {
	if ( !widget )
		return nullptr;
	UISplitter* splitter = splitterFromWidget( widget );
	if ( !splitter )
		return nullptr;
	UITabWidget* tabWidget = tabWidgetFromWidget( widget );
	if ( tabWidget ) {
		auto it = std::find( mTabWidgets.begin(), mTabWidgets.end(), tabWidget );
		if ( it != mTabWidgets.end() && ++it != mTabWidgets.end() ) {
			return *it;
		}
	}
	return nullptr;
}

void UICodeEditorSplitter::switchNextSplit( UIWidget* widget ) {
	UITabWidget* tabWidget = findNextSplit( widget );
	if ( tabWidget && tabWidget->getTabSelected() &&
		 tabWidget->getTabSelected()->getOwnedWidget() ) {
		tabWidget->getTabSelected()->getOwnedWidget()->setFocus();
	} else {
		tabWidget = findPreviousSplit( widget );
		if ( tabWidget && tabWidget->getTabSelected() &&
			 tabWidget->getTabSelected()->getOwnedWidget() ) {
			tabWidget->getTabSelected()->getOwnedWidget()->setFocus();
		}
	}
}

void UICodeEditorSplitter::focusSomeEditor( Node* searchFrom ) {
	UICodeEditor* editor =
		searchFrom && searchFrom->isType( UI_TYPE_CODEEDITOR )
			? searchFrom->findByType<UICodeEditor>( UI_TYPE_CODEEDITOR )
			: ( mBaseLayout ? mBaseLayout->findByType<UICodeEditor>( UI_TYPE_CODEEDITOR )
							: nullptr );

	UITabWidget* tabW = nullptr;
	if ( editor && UITabWidget::fromOwnedNode( editor ) &&
		 ( tabW = tabWidgetFromEditor( editor ) ) && !tabW->isClosing() &&
		 tabW->getTabCount() > 1 ) {
		if ( tabW && ( tabW->getTabSelected()->getOwnedWidget() != editor ||
					   ( searchFrom == nullptr && editor != nullptr ) ) ) {
			tabW->setTabSelected( tabW->getTabSelected() );
			return;
		} else if ( tabW ) {
			for ( size_t i = 0; i < tabW->getTabCount(); ++i ) {
				if ( tabW->getTab( i )->getOwnedWidget() != editor ) {
					tabW->setTabSelected( i );
					return;
				}
			}
		}
	}

	for ( auto widget : mTabWidgets ) {
		if ( !widget->isClosing() && widget->getTabCount() > 0 ) {
			if ( widget->getTabSelected() != nullptr ) {
				widget->setTabSelected( widget->getTabSelected() );
			} else {
				widget->setTabSelected( (Uint32)0 );
			}
			return;
		}
	}
}

void UICodeEditorSplitter::closeTabWidgets( UISplitter* splitter ) {
	Node* node = splitter->getFirstChild();
	while ( node ) {
		if ( node->isType( UI_TYPE_TABWIDGET ) ) {
			auto it =
				std::find( mTabWidgets.begin(), mTabWidgets.end(), node->asType<UITabWidget>() );
			if ( it != mTabWidgets.end() ) {
				Lock l( mTabWidgetMutex );
				mTabWidgets.erase( it );
			}
		} else if ( node->isType( UI_TYPE_SPLITTER ) ) {
			closeTabWidgets( node->asType<UISplitter>() );
		}
		node = node->getNextNode();
	}
}

bool UICodeEditorSplitter::checkWidgetExists( UIWidget* checkWidget ) const {
	bool found = false;
	forEachWidgetStoppable( [&]( UIWidget* widget ) {
		if ( widget == checkWidget ) {
			found = true;
			return true;
		}
		return false;
	} );
	return found || checkWidget == nullptr;
}

bool UICodeEditorSplitter::checkEditorExists( UICodeEditor* checkEditor ) const {
	bool found = false;
	forEachEditorStoppable( [&found, checkEditor]( UICodeEditor* editor ) {
		if ( editor == checkEditor ) {
			found = true;
			return true;
		}
		return false;
	} );
	return found || checkEditor == nullptr || mAboutToAddEditor == checkEditor || mFirstCodeEditor;
}

bool UICodeEditorSplitter::isWidgetInAnyWidget( UIWidget* checkWidget ) const {
	bool found = false;
	forEachWidgetStoppable( [&found, checkWidget]( UIWidget* widget ) {
		if ( widget == checkWidget ) {
			found = true;
			return true;
		}
		return false;
	} );
	return found;
}

UITab* UICodeEditorSplitter::getTabFromWidget( UIWidget* checkWidget ) const {
	for ( auto tabWidget : mTabWidgets ) {
		size_t tabCount = tabWidget->getTabCount();
		for ( size_t i = 0; i < tabCount; i++ ) {
			UITab* tab = tabWidget->getTab( i );
			if ( tab->getOwnedWidget() == checkWidget )
				return tab;
		}
	}
	return nullptr;
}

bool UICodeEditorSplitter::curEditorExists() const {
	bool found = false;
	forEachEditorStoppable( [&]( UICodeEditor* editor ) {
		if ( editor == mCurEditor ) {
			found = true;
			return true;
		}
		return false;
	} );
	return found || mCurEditor == nullptr || mAboutToAddEditor == mCurEditor || mFirstCodeEditor;
}

bool UICodeEditorSplitter::hasSplit() const {
	return mTabWidgets.size() > 1;
}

UIOrientation UICodeEditorSplitter::getMainSplitOrientation() const {
	if ( !hasSplit() )
		return UIOrientation::Vertical;

	UITab* tab = nullptr;
	if ( mTabWidgets[0]->getTabCount() > 0 && ( tab = mTabWidgets[0]->getTab( 0 ) ) &&
		 tab->getOwnedWidget() && tab->getOwnedWidget()->isWidget() ) {
		UISplitter* splitter = splitterFromWidget( tab->getOwnedWidget()->asType<UIWidget>() );
		if ( splitter )
			return splitter->getOrientation();
	}

	return UIOrientation::Vertical;
}

void UICodeEditorSplitter::addCurrentPositionToNavigationHistory() {
	addEditorPositionToNavigationHistory( mCurEditor );
}

void UICodeEditorSplitter::addEditorPositionToNavigationHistory( UICodeEditor* editor ) {
	if ( editor == nullptr || !editor->hasDocument() )
		return;

	auto doc = editor->getDocumentRef();
	if ( doc->isLoading() || doc->isUntitledEmpty() )
		return;

	if ( !mNavigationHistory.empty() &&
		 doc->getFilePath() == mNavigationHistory[mNavigationHistory.size() - 1].path &&
		 doc->getSelection().start() == mNavigationHistory[mNavigationHistory.size() - 1].pos ) {
		return;
	}

	NavigationRecord rec{ doc->getFilePath(), doc->getSelection().start(), Sys::getTicks() };

	// This usually happens in quick-searches
	if ( !mNavigationHistory.empty() &&
		 rec.path == mNavigationHistory[mNavigationHistory.size() - 1].path &&
		 rec.timestamp - mNavigationHistory[mNavigationHistory.size() - 1].timestamp < 300 &&
		 rec.pos.line() == mNavigationHistory[mNavigationHistory.size() - 1].pos.line() &&
		 rec.pos.distance( mNavigationHistory[mNavigationHistory.size() - 1].pos ) < 20 ) {
		mNavigationHistory.pop_back();
	}

	mNavigationHistory.emplace_back( std::move( rec ) );
	mNavigationHistoryPos = mNavigationHistory.size() - 1;

	while ( mNavigationHistory.size() >= mNavigationHistoryMaxSize ) {
		if ( mNavigationHistoryPos > mNavigationHistoryMaxSize / 2 ) {
			mNavigationHistory.erase( mNavigationHistory.begin() );
			mNavigationHistoryPos--;
		} else {
			mNavigationHistory.pop_back();
		}
	}
}

void UICodeEditorSplitter::updateCurrentPositionInNavigationHistory() {
	if ( mCurEditor == nullptr || !mCurEditor->hasDocument() )
		return;

	auto doc = mCurEditor->getDocumentRef();
	if ( doc->isLoading() || doc->isUntitledEmpty() )
		return;

	NavigationRecord* rec;
	if ( mNavigationHistoryPos < mNavigationHistory.size() ) {
		rec = &mNavigationHistory[mNavigationHistoryPos];
	} else {
		mNavigationHistory.push_back( {} );
		rec = &mNavigationHistory[mNavigationHistory.size() - 1];
	}

	if ( ( mNavigationHistoryPos > 0 && mNavigationHistory.size() > 1 &&
		   doc->getSelection().start() == mNavigationHistory[mNavigationHistoryPos - 1].pos ) ||
		 ( mNavigationHistoryPos < mNavigationHistory.size() - 1 &&
		   doc->getSelection().start() == mNavigationHistory[mNavigationHistoryPos + 1].pos ) ) {
		return; // shouldn't happen
	}

	rec->path = doc->getFilePath();
	rec->pos = doc->getSelection().start();
}

void UICodeEditorSplitter::goBackInNavigationHistory() {
	if ( mNavigationHistoryPos == std::numeric_limits<size_t>::max() )
		return;
	updateCurrentPositionInNavigationHistory();
	while ( mNavigationHistoryPos > 0 ) {
		mNavigationHistoryPos--;

		const auto& rec = mNavigationHistory[mNavigationHistoryPos];
		auto editor = findEditorFromPath( rec.path );
		if ( editor ) {
			if ( !editor->hasDocument() || editor->getDocument().isLoading() )
				break;
			editor->goToLine( rec.pos );
			auto tab = tabFromEditor( editor );
			if ( tab )
				tab->setTabSelected();
			break;
		} else {
			if ( !FileSystem::fileExists( rec.path ) ) {
				mNavigationHistory.erase( mNavigationHistory.begin() + mNavigationHistoryPos );
				continue;
			} else {
				auto pos = rec.pos;
				loadAsyncFileFromPathInNewTab(
					rec.path, [pos]( UICodeEditor* editor, auto ) { editor->goToLine( pos ); } );
				break;
			}
		}
	}
}

void UICodeEditorSplitter::goForwardInNavigationHistory() {
	updateCurrentPositionInNavigationHistory();
	if ( mNavigationHistoryPos >= mNavigationHistory.size() - 1 )
		return;
	mNavigationHistoryPos++;
	while ( mNavigationHistoryPos < mNavigationHistory.size() ) {
		const auto& rec = mNavigationHistory[mNavigationHistoryPos];
		auto editor = findEditorFromPath( rec.path );

		if ( editor ) {
			if ( !editor->hasDocument() || editor->getDocument().isLoading() )
				break;
			editor->goToLine( rec.pos );
			auto tab = tabFromEditor( editor );
			if ( tab )
				tab->setTabSelected();
			break;
		} else {
			if ( !FileSystem::fileExists( rec.path ) ) {
				mNavigationHistory.erase( mNavigationHistory.begin() + mNavigationHistoryPos );
				continue;
			} else {
				auto pos = rec.pos;
				loadAsyncFileFromPathInNewTab(
					rec.path, [pos]( UICodeEditor* editor, auto ) { editor->goToLine( pos ); } );
				break;
			}
		}
	}
	if ( mNavigationHistoryPos >= mNavigationHistory.size() )
		mNavigationHistoryPos = eemax( mNavigationHistory.size(), (size_t)0 );
}

void UICodeEditorSplitter::clearNavigationHistory() {
	mNavigationHistory.clear();
	mNavigationHistoryPos = std::numeric_limits<size_t>::max();
}

void UICodeEditorSplitter::setRestoreEditorSelectionOnFocus( bool restore ) {
	if ( mRestoreEditorSelectionOnFocus == restore )
		return;

	mRestoreEditorSelectionOnFocus = restore;
	if ( !mRestoreEditorSelectionOnFocus )
		mEditorSelections.clear();
}

void UICodeEditorSplitter::saveEditorSelection( UICodeEditor* editor ) {
	if ( editor && editor->hasDocument() )
		mEditorSelections[editor] = editor->getDocument().getSelections();
}

void UICodeEditorSplitter::restoreEditorSelection( UICodeEditor* editor, bool scrollToCursor ) {
	if ( !editor || !editor->hasDocument() )
		return;

	auto it = mEditorSelections.find( editor );
	if ( it == mEditorSelections.end() )
		return;

	TextRanges selection = editor->getDocument().sanitizeRange( it->second );
	if ( selection.empty() )
		return;

	// resetSelection() drops stale extra cursors; setSelection() updates the active cursor index.
	editor->getDocument().resetSelection( selection );
	editor->getDocument().setSelection( selection );
	if ( scrollToCursor )
		editor->scrollToCursor();
}

std::shared_ptr<ThreadPool> UICodeEditorSplitter::getThreadPool() const {
	return mThreadPool;
}

void UICodeEditorSplitter::setThreadPool( const std::shared_ptr<ThreadPool>& threadPool ) {
	mThreadPool = threadPool;
}

bool UICodeEditorSplitter::curWidgetExists() const {
	bool found = false;
	forEachWidgetStoppable( [&]( UIWidget* widget ) {
		if ( widget == mCurWidget ) {
			found = true;
			return true;
		}
		return false;
	} );
	return found || mCurWidget == nullptr;
}

bool UICodeEditorSplitter::isCurEditor( UICodeEditor* editor ) {
	return mCurEditor == editor;
}

UICodeEditor* UICodeEditorSplitter::getSomeEditor() {
	UICodeEditor* ed = nullptr;
	forEachEditorStoppable( [&]( UICodeEditor* editor ) {
		ed = editor;
		return true;
	} );
	return ed;
}

size_t UICodeEditorSplitter::countEditorsOpeningDoc( const TextDocument& doc ) const {
	size_t count = 0;
	const TextDocument* docPtr = &doc;
	forEachEditor( [&count, docPtr]( UICodeEditor* editor ) {
		const TextDocument* editorDocPtr = &editor->getDocument();
		if ( editorDocPtr == docPtr )
			++count;
	} );
	return count;
}

UISceneNode* UICodeEditorSplitter::getUISceneNode() const {
	return mUISceneNode;
}

UICodeEditor* UICodeEditorSplitter::getCurEditor() const {
	eeASSERT( curEditorExists() );
	return mCurEditor;
}

bool UICodeEditorSplitter::curEditorIsNotNull() const {
	return mCurEditor != nullptr;
}

void UICodeEditorSplitter::addRemainingTabWidgets( Node* widget ) {
	if ( widget->isType( UI_TYPE_TABWIDGET ) ) {
		if ( std::find( mTabWidgets.begin(), mTabWidgets.end(), widget->asType<UITabWidget>() ) ==
			 mTabWidgets.end() ) {
			Lock l( mTabWidgetMutex );
			mTabWidgets.push_back( widget->asType<UITabWidget>() );
		}
	} else if ( widget->isType( UI_TYPE_SPLITTER ) ) {
		UISplitter* splitter = widget->asType<UISplitter>();
		addRemainingTabWidgets( splitter->getFirstWidget() );
		addRemainingTabWidgets( splitter->getLastWidget() );
	}
}

void UICodeEditorSplitter::closeSplitter( UISplitter* splitter ) {
	splitter->setParent( mUISceneNode->getRoot() );
	splitter->setVisible( false );
	splitter->setEnabled( false );
	splitter->close();
	closeTabWidgets( splitter );
}

void UICodeEditorSplitter::attachWidgetEvents( UIWidget* widget ) {
	if ( nullptr == widget || mEventCbs.find( widget ) != mEventCbs.end() )
		return;

	auto& connections = mEventCbs[widget];

	if ( widget->isType( UI_TYPE_CODEEDITOR ) ) {
		UICodeEditor* editor = widget->asType<UICodeEditor>();
		connections += editor->connect( Event::OnFocus, [this]( const Event* event ) {
			UICodeEditor* editor = event->getNode()->asType<UICodeEditor>();
			UICodeEditor* prevEditor = mCurEditor;
			if ( mRestoreEditorSelectionOnFocus && prevEditor && prevEditor != editor &&
				 !prevEditor->hasFocus() )
				saveEditorSelection( prevEditor );
			setCurrentWidget( editor );
			if ( mRestoreEditorSelectionOnFocus && prevEditor && prevEditor != editor ) {
				// Mouse hit testing must use the viewport the user clicked, before any scroll.
				restoreEditorSelection( editor, event->asFocusEvent()->getReason() !=
													NodeFocusReason::Click );
			}
		} );
		connections += editor->connect( Event::OnFocusLoss, [this]( const Event* event ) {
			if ( mRestoreEditorSelectionOnFocus )
				saveEditorSelection( event->getNode()->asType<UICodeEditor>() );
		} );
		connections += editor->connect( Event::OnTextChanged, [this]( const Event* event ) {
			UICodeEditor* editor = event->getNode()->asType<UICodeEditor>();
			if ( editor->getDocument().isDirty() )
				keepTab( getTabFromWidget( editor ) );
			mClient->onDocumentModified( event->getNode()->asType<UICodeEditor>(),
										 event->getNode()->asType<UICodeEditor>()->getDocument() );
		} );
		connections += editor->connect( Event::OnSelectionChanged, [this]( const Event* event ) {
			mClient->onDocumentSelectionChange(
				event->getNode()->asType<UICodeEditor>(),
				event->getNode()->asType<UICodeEditor>()->getDocument() );
		} );
		connections += editor->connect( Event::OnCursorPosChange, [this]( const Event* event ) {
			mClient->onDocumentCursorPosChange(
				event->getNode()->asType<UICodeEditor>(),
				event->getNode()->asType<UICodeEditor>()->getDocument() );
		} );
		connections += editor->connect( Event::OnDocumentUndoRedo, [this]( const Event* event ) {
			mClient->onDocumentUndoRedo( event->getNode()->asType<UICodeEditor>(),
										 event->getNode()->asType<UICodeEditor>()->getDocument() );
		} );
		connections += editor->connect( Event::OnDocumentChanged, [this]( const Event* event ) {
			UICodeEditor* editor = event->getNode()->asType<UICodeEditor>();
			mEditorSelections.erase( editor );
			mClient->onDocumentStateChanged( editor, editor->getDocument() );
		} );
	} else {
		// We use both events because there was an strange behavior that sometimes OnFocusWithin was
		// not enough, so this is just in case.
		connections += widget->connect( Event::OnFocus, [this]( const Event* event ) {
			setCurrentWidget( event->getNode()->asType<UIWidget>() );
		} );
		connections += widget->connect( Event::OnFocusWithin, [this]( const Event* event ) {
			setCurrentWidget( event->getNode()->asType<UIWidget>() );
		} );
		connections += widget->connect( Event::OnTitleChange, [this]( const Event* event ) {
			const TextEvent* tevent = static_cast<const TextEvent*>( event );
			UIWidget* widget = event->getNode()->asType<UIWidget>();
			UITab* tab = getTabFromWidget( widget );
			if ( !tab )
				return;
			tab->setText( tevent->getText() );
		} );
	}
}

void UICodeEditorSplitter::detachWidgetEvents( UIWidget* widget ) {
	if ( nullptr == widget )
		return;

	// Destroying the connection list disconnects the listeners.
	mEventCbs.erase( widget );
}

void UICodeEditorSplitter::onTabClosed( const TabEvent* tabEvent ) {
	UIWidget* widget = tabEvent->getTab()->getOwnedWidget()->asType<UIWidget>();
	UITabWidget* tabWidget = tabEvent->getTab()->getTabWidget();
	detachWidgetEvents( widget );
	detachWidgetEvents( tabEvent->getTab() );
	if ( tabWidget->getTabCount() == 0 ) {
		UISplitter* splitter = splitterFromWidget( widget );
		if ( splitter ) {
			if ( splitter->isFull() ) {
				mEventCbs.erase( tabWidget );
				tabWidget->close();
				auto itWidget = std::find( mTabWidgets.begin(), mTabWidgets.end(), tabWidget );
				if ( itWidget != mTabWidgets.end() ) {
					Lock l( mTabWidgetMutex );
					mTabWidgets.erase( itWidget );
				}

				// Remove splitter if it's redundant
				Node* parent = splitter->getParent();
				if ( parent->isType( UI_TYPE_SPLITTER ) ) {
					UISplitter* parentSplitter = parent->asType<UISplitter>();
					Node* remainingNode = tabWidget == splitter->getFirstWidget()
											  ? splitter->getLastWidget()
											  : splitter->getFirstWidget();
					bool wasFirst = parentSplitter->getFirstWidget() == splitter;
					remainingNode->detach();
					closeSplitter( splitter );
					remainingNode->setParent( parentSplitter );
					addRemainingTabWidgets( remainingNode );
					if ( wasFirst )
						parentSplitter->swap();
					focusSomeEditor( parentSplitter );
				} else {
					// Then this is the main splitter
					Node* remainingNode = tabWidget == splitter->getFirstWidget()
											  ? splitter->getLastWidget()
											  : splitter->getFirstWidget();
					// Keep the surviving subtree out of closeSplitter()'s recursive bookkeeping.
					remainingNode->detach();
					closeSplitter( splitter );
					// The parent can also contain the scene root or the deferred closing splitter.
					remainingNode->setParent( parent );
					if ( remainingNode->isWidget() )
						remainingNode->asType<UIWidget>()->setLayoutSizePolicy(
							SizePolicy::MatchParent, SizePolicy::MatchParent );
					addRemainingTabWidgets( remainingNode );
					focusSomeEditor( nullptr );
				}

				eeASSERT( !mTabWidgets.empty() );
				eeASSERT( !( mTabWidgets.size() == 1 && mTabWidgets[0]->getTabCount() == 0 ) );
				return;
			}
		}
		mCurEditor = nullptr;
		mCurWidget = nullptr;
		auto d = createCodeEditorInTabWidget( tabWidget );
		if ( d.first == nullptr || d.second == nullptr ) {
			Log::error( "Couldn't createCodeEditorInTabWidget in "
						"UICodeEditorSplitter::onTabClosed" );
			return;
		}
		d.first->getTabWidget()->setTabSelected( d.first );
	} else {
		if ( tabWidget->getTabSelectedIndex() >= tabWidget->getTabCount() )
			tabWidget->setTabSelected(
				eemin( tabWidget->getTabCount() - 1, tabEvent->getTabIndex() ) );

		if ( mCurEditor == widget )
			mCurEditor = nullptr;

		if ( mCurWidget == widget )
			mCurWidget = nullptr;
	}

	if ( tabEvent->getTab()->getOwnedWidget() == mCurEditor )
		focusSomeEditor( nullptr );
	eeASSERT( curWidgetExists() );
}

void UICodeEditorSplitter::setOnTabWidgetCreateCb( std::function<void( UITabWidget* )> cb ) {
	mOnTabWidgetCreateCb = std::move( cb );
}

bool UICodeEditorSplitter::getVisualSplitting() const {
	return mVisualSplitting;
}

void UICodeEditorSplitter::setVisualSplitting( bool visualSplitting ) {
	if ( mVisualSplitting != visualSplitting ) {
		mVisualSplitting = visualSplitting;
		updateTabWidgetVisualSplitting();
	}
}

Float UICodeEditorSplitter::getVisualSplitEdgePercent() const {
	return mVisualSplitEdgePercent;
}

void UICodeEditorSplitter::setVisualSplitEdgePercent( Float visualSplitEdgePercent ) {
	if ( mVisualSplitEdgePercent != visualSplitEdgePercent ) {
		mVisualSplitEdgePercent = visualSplitEdgePercent;
		updateTabWidgetVisualSplitting();
	}
}

void UICodeEditorSplitter::updateTabWidgetVisualSplitting() {
	for ( UITabWidget* tabWidget : mTabWidgets ) {
		if ( mVisualSplitting ) {
			tabWidget->setSplitFunction(
				[this]( SplitDirection dir, UITabWidget* widget ) -> UITabWidget* {
					return splitTabWidget( dir, widget );
				},
				mVisualSplitEdgePercent );
		} else {
			tabWidget->setSplitFunction( nullptr, mVisualSplitEdgePercent );
		}
	}
}

std::shared_ptr<TextDocument> UICodeEditorSplitter::getTextDocumentRef( TextDocument* doc ) {
	std::shared_ptr<TextDocument> ret;
	forEachEditor( [doc, &ret]( UICodeEditor* editor ) {
		if ( editor->getDocumentRef().get() == doc )
			ret = editor->getDocumentRef();
	} );
	return ret;
}

void UICodeEditorSplitter::setTabTryCloseCallback( TabTryCloseCallback cb ) {
	mTabTryCloseCb = cb;
}

}}} // namespace EE::UI::Tools
