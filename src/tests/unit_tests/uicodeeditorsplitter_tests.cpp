#include "tabtransfer.hpp"
#include "utest.hpp"
#include <eepp/scene/eventdispatcher.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <eepp/ui/tools/uicodeeditorsplitter.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::UI;
using namespace EE::UI::Doc;
using namespace EE::UI::Tools;

class EditorSplitterTestClient : public UICodeEditorSplitter::Client {
  public:
	int widgetFocusChanges{ 0 };

	void onTabCreated( UITab*, UIWidget* ) override {}

	void onCodeEditorCreated( UICodeEditor*, TextDocument& ) override {}

	void onCodeEditorFocusChange( UICodeEditor* ) override {}

	void onWidgetFocusChange( UIWidget* ) override { widgetFocusChanges++; }

	void onDocumentStateChanged( UICodeEditor*, TextDocument& ) override {}

	void onDocumentModified( UICodeEditor*, TextDocument& ) override {}

	void onDocumentSelectionChange( UICodeEditor*, TextDocument& ) override {}

	void onDocumentCursorPosChange( UICodeEditor*, TextDocument& ) override {}

	void onDocumentUndoRedo( UICodeEditor*, TextDocument& ) override {}

	void onColorSchemeChanged( const std::string& ) override {}

	void onDocumentLoaded( UICodeEditor*, const std::string& ) override {}
};

class TestableEditorSplitter : public UICodeEditorSplitter {
  public:
	static TestableEditorSplitter* New( UICodeEditorSplitter::Client* client,
										UISceneNode* sceneNode ) {
		return eeNew( TestableEditorSplitter, ( client, sceneNode ) );
	}

	TestableEditorSplitter( UICodeEditorSplitter::Client* client, UISceneNode* sceneNode ) :
		UICodeEditorSplitter( client, sceneNode, nullptr, {}, "" ) {}

	bool hasWidgetEventCbs( Node* node ) const { return mEventCbs.find( node ) != mEventCbs.end(); }

	bool hasEditorSelection( UICodeEditor* editor ) const {
		return mEditorSelections.find( editor ) != mEditorSelections.end();
	}

	bool hasEditorCloseCb( UICodeEditor* editor ) const {
		return mEditorCloseCbs.find( editor ) != mEditorCloseCbs.end();
	}
};

static UICodeEditor* editorInTab( UITabWidget* tabWidget, Uint32 index ) {
	return tabWidget->getTab( index )->getOwnedWidget()->asType<UICodeEditor>();
}

UTEST( UICodeEditorSplitter, AsyncFileLoadSelectsTabInResolvedDestination ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto threadPool = ThreadPool::createShared( 1 );
	splitter->setThreadPool( threadPool );
	auto* mainTabs = splitter->createEditorWithTabWidget( app.getUI(), false );
	auto* otherTabs = splitter->splitTabWidget( SplitDirection::Right, mainTabs );
	splitter->createCodeEditorInTabWidget( otherTabs );
	const std::string path = Sys::getProcessPath() + "assets" + FileSystem::getOSSlash() +
							 "textformat" + FileSystem::getOSSlash() +
							 "english.utf8.crlf.nobom.txt";
	UICodeEditor* loadedEditor = nullptr;
	bool loaded = false;

	// A missing destination falls back to the main split; an explicit destination must win over
	// the preference, while the overload without a destination must honor it.
	for ( int destination = 0; destination < 3; ++destination ) {
		otherTabs->setTabSelected( otherTabs->getTab( 0 ) );
		splitter->setOpenDocumentsInMainSplit( true );
		loaded = false;
		loadedEditor = nullptr;
		auto onLoaded = [&]( UICodeEditor* editor, const std::string& loadedPath ) {
			loadedEditor = editor;
			EXPECT_TRUE( loadedPath == path );
			EXPECT_TRUE( editor->getDocument().getFilePath() == path );
			loaded = true;
		};
		auto* expectedTabs = destination == 1 ? otherTabs : mainTabs;
		const auto previousCount = expectedTabs->getTabCount();
		if ( destination == 2 ) {
			splitter->loadAsyncFileFromPathInNewTab( path, onLoaded );
		} else {
			splitter->loadAsyncFileFromPathInNewTab( path, onLoaded,
													 destination == 0 ? nullptr : otherTabs );
		}

		EXPECT_EQ( expectedTabs->getTabCount(), previousCount + 1 );
		EXPECT_EQ( expectedTabs->getTabSelected(), expectedTabs->getTab( previousCount ) );
		Clock clock;
		while ( !loaded && clock.getElapsedTime() < Seconds( 5 ) ) {
			app.getUI()->update( Milliseconds( 1 ) );
			Sys::sleep( Milliseconds( 1 ) );
		}
		EXPECT_TRUE( loaded );
		EXPECT_EQ( expectedTabs->getTabSelected()->getOwnedWidget(), loadedEditor );
	}

	// Join the worker before destroying the splitter referenced by the completion callback.
	splitter->setThreadPool( nullptr );
	threadPool.reset();
	app.getUI()->update( Time::Zero );
	eeDelete( splitter );
}

UTEST( UICodeEditorSplitter, EditorMovedBetweenSplitsKeepsFocusTracking ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto* tabWidgetA = splitter->createEditorWithTabWidget( app.getUI(), false );
	UICodeEditor* editorA = editorInTab( tabWidgetA, 0 );
	auto* tabWidgetB = splitter->splitTabWidget( SplitDirection::Right, tabWidgetA );
	auto tabAndEditorB = splitter->createCodeEditorInTabWidget( tabWidgetB );
	UITab* tabB = tabAndEditorB.first;
	UICodeEditor* editorB = tabAndEditorB.second;

	transferTabTo( tabB, tabWidgetA );

	EXPECT_EQ( splitter->getTabWidgets().size(), size_t{ 1 } );
	EXPECT_EQ( tabWidgetA->getTabCount(), Uint32{ 2 } );
	EXPECT_TRUE( app.getUI()->getRoot()->getParent() == app.getUI() );

	editorA->setFocus();
	EXPECT_EQ( splitter->getCurEditor(), editorA );

	editorB->setFocus();
	EXPECT_EQ( splitter->getCurEditor(), editorB );

	eeDelete( splitter );
}

UTEST( UICodeEditorSplitter, WidgetMovedBetweenSplitsKeepsFocusAndTitleTracking ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto* tabWidgetA = splitter->createEditorWithTabWidget( app.getUI(), false );
	UICodeEditor* editorA = editorInTab( tabWidgetA, 0 );
	auto* tabWidgetB = splitter->splitTabWidget( SplitDirection::Right, tabWidgetA );
	auto tabAndWidget = splitter->createWidgetInTabWidget( tabWidgetB, UIWidget::New(), "Widget" );
	UITab* tabW = tabAndWidget.first;
	UIWidget* widgetW = tabAndWidget.second;

	transferTabTo( tabW, tabWidgetA );

	editorA->setFocus();
	EXPECT_TRUE( splitter->getCurWidget() != widgetW );

	widgetW->setFocus();
	EXPECT_EQ( splitter->getCurWidget(), widgetW );

	widgetW->sendTextEvent( Event::OnTitleChange, "Renamed" );
	EXPECT_TRUE( tabW->getText() == "Renamed" );

	eeDelete( splitter );
}

UTEST( UICodeEditorSplitter, WidgetMovedOutsideSplitterStopsNotifyingSplitter ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto* tabWidget = splitter->createEditorWithTabWidget( app.getUI(), false );
	UICodeEditor* editorA = editorInTab( tabWidget, 0 );
	auto tabAndWidget = splitter->createWidgetInTabWidget( tabWidget, UIWidget::New(), "Widget" );
	UITab* tabW = tabAndWidget.first;
	UIWidget* widgetW = tabAndWidget.second;
	auto* external = UITabWidget::New();
	external->setParent( app.getUI() );
	external->setAllowDragAndDropTabs( true );

	transferTabTo( tabW, external );

	editorA->setFocus();
	EXPECT_TRUE( splitter->getCurWidget() != widgetW );

	int focusChanges = client.widgetFocusChanges;
	widgetW->setFocus();
	EXPECT_TRUE( splitter->getCurWidget() != widgetW );
	EXPECT_EQ( client.widgetFocusChanges, focusChanges );

	eeDelete( splitter );
}

UTEST( UICodeEditorSplitter, WidgetMovedIntoSplitterStartsNotifyingSplitter ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto* tabWidgetA = splitter->createEditorWithTabWidget( app.getUI(), false );
	UICodeEditor* editorA = editorInTab( tabWidgetA, 0 );
	auto* tabWidgetB = splitter->splitTabWidget( SplitDirection::Right, tabWidgetA );
	auto* external = UITabWidget::New();
	external->setParent( app.getUI() );
	external->setAllowDragAndDropTabs( true );
	auto* widgetW = UIWidget::New();
	UITab* tabW = external->add( "External", widgetW );
	widgetW->setData( (UintPtr)tabW );

	transferTabTo( tabW, tabWidgetB );

	editorA->setFocus();
	EXPECT_TRUE( splitter->getCurWidget() != widgetW );

	widgetW->setFocus();
	EXPECT_EQ( splitter->getCurWidget(), widgetW );

	widgetW->sendTextEvent( Event::OnTitleChange, "Renamed" );
	EXPECT_TRUE( tabW->getText() == "Renamed" );

	eeDelete( splitter );
}

UTEST( UICodeEditorSplitter, EditorSelectionCacheSurvivesSplitMove ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto* tabWidgetA = splitter->createEditorWithTabWidget( app.getUI(), false );
	UICodeEditor* editorA = editorInTab( tabWidgetA, 0 );
	auto* tabWidgetB = splitter->splitTabWidget( SplitDirection::Right, tabWidgetA );
	auto tabAndEditorB = splitter->createCodeEditorInTabWidget( tabWidgetB );
	UITab* tabB = tabAndEditorB.first;
	UICodeEditor* editorB = tabAndEditorB.second;
	TextDocument& docB = editorB->getDocument();
	const TextRange savedSelection( TextPosition( 0, 0 ), TextPosition( 0, 5 ) );
	docB.textInput( "hello world" );
	docB.setSelection( savedSelection );
	editorA->setFocus(); // B loses focus and its selection gets cached
	EXPECT_TRUE( splitter->hasEditorSelection( editorB ) );

	transferTabTo( tabB, tabWidgetA );
	EXPECT_TRUE( splitter->hasEditorSelection( editorB ) );

	// Exercise focus away/back with a mutated selection: refocusing B must restore the cached one.
	editorA->setFocus();
	docB.setSelection( TextRange( TextPosition( 0, 6 ), TextPosition( 0, 11 ) ) );
	editorB->setFocus();
	EXPECT_TRUE( docB.getSelection( true ) == savedSelection );

	eeDelete( splitter );
}

UTEST( UICodeEditorSplitter, EditorDestructionClearsSplitterBookkeeping ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto* tabWidgetA = splitter->createEditorWithTabWidget( app.getUI(), false );
	UICodeEditor* editorA = editorInTab( tabWidgetA, 0 );
	auto* tabWidgetB = splitter->splitTabWidget( SplitDirection::Right, tabWidgetA );
	auto tabAndEditorB = splitter->createCodeEditorInTabWidget( tabWidgetB );
	UITab* tabB = tabAndEditorB.first;
	UICodeEditor* editorB = tabAndEditorB.second;
	editorB->getDocument().textInput( "hello world" );
	editorB->getDocument().setSelection( TextRange( TextPosition( 0, 0 ), TextPosition( 0, 5 ) ) );
	editorA->setFocus(); // B loses focus and its selection gets cached
	EXPECT_TRUE( splitter->hasEditorSelection( editorB ) );
	EXPECT_TRUE( splitter->hasEditorCloseCb( editorB ) );
	EXPECT_TRUE( splitter->hasWidgetEventCbs( editorB ) );

	// Close and destroy the tab, which destroys the owned editor.
	tabWidgetB->removeTab( tabB, true, true );

	EXPECT_FALSE( splitter->hasEditorSelection( editorB ) );
	EXPECT_FALSE( splitter->hasEditorCloseCb( editorB ) );
	EXPECT_FALSE( splitter->hasWidgetEventCbs( editorB ) );

	eeDelete( splitter );
}

UTEST( UICodeEditorSplitter, MouseFocusPreservesScrolledViewport ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto* tabWidgetA = splitter->createEditorWithTabWidget( app.getUI(), false );
	auto* editorA = editorInTab( tabWidgetA, 0 );
	auto* tabWidgetB = splitter->splitTabWidget( SplitDirection::Right, tabWidgetA );
	auto* editorB = splitter->createCodeEditorInTabWidget( tabWidgetB ).second;
	editorA->getDocument().textInput( String( std::string( 300, '\n' ) ) );
	editorA->setSize( 350, 400 );
	editorB->setSize( 350, 400 );
	const TextPosition savedCursor( 5, 0 );

	// Both independent documents and two views of one document must keep their viewport.
	for ( bool sharedDocument : { false, true } ) {
		if ( sharedDocument )
			editorB->setDocument( editorA->getDocumentRef() );
		editorA->setFocus();
		editorA->getDocument().setSelection( savedCursor );
		editorA->setScrollY( 150 * editorA->getLineHeight() );
		const auto scroll = editorA->getScroll();
		EXPECT_TRUE( scroll.y > 0 );
		editorB->setFocus();
		// Simulate another pane moving the shared cursor while A is inactive.
		editorA->getDocument().setSelection( TextPosition( 200, 0 ) );
		editorA->setFocus( NodeFocusReason::Click );
		EXPECT_TRUE( editorA->getScroll() == scroll );
		EXPECT_TRUE( editorA->getDocument().getSelection().start() == savedCursor );

		// Keyboard/programmatic activation still reveals the restored cursor.
		editorB->setFocus();
		editorA->setFocus();
		EXPECT_TRUE( editorA->getScroll().y < scroll.y );
	}

	eeDelete( splitter );
}

static UITab* openPreview( UICodeEditorSplitter* splitter, const std::string& path ) {
	auto d = splitter->loadFileFromPathInNewTab( path );
	splitter->setPreviewTab( d.first );
	return d.first;
}

UTEST( UICodeEditorSplitter, PreviewTabs ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto* tabs = splitter->createEditorWithTabWidget( app.getUI(), false );
	const std::string dir = Sys::getProcessPath() + "assets" + FileSystem::getOSSlash() +
							"textformat" + FileSystem::getOSSlash();
	const std::string fileA = dir + "english.utf8.crlf.nobom.txt";
	const std::string fileB = dir + "english.utf8.lf.nobom.txt";
	ASSERT_TRUE( FileSystem::fileExists( fileA ) );
	ASSERT_TRUE( FileSystem::fileExists( fileB ) );
	const auto update = [&app] { app.getUI()->update( Time::Zero ); };

	// Loading the document doesn't count as a modification, and the next preview replaces it.
	UITab* tab = openPreview( splitter, fileA );
	EXPECT_TRUE( splitter->isPreviewTab( tab ) );
	EXPECT_EQ( tabs->getTabCount(), 2u );
	UICodeEditor* replaced = tab->getOwnedWidget()->asType<UICodeEditor>();
	tab = openPreview( splitter, fileB );
	EXPECT_EQ( tabs->getTabCount(), 2u );
	EXPECT_EQ( splitter->getPreviewTab( tabs ), tab );
	EXPECT_EQ( tabs->getTabSelected(), tab );
	EXPECT_EQ( splitter->getCurEditor(), tab->getOwnedWidget()->asType<UICodeEditor>() );
	EXPECT_TRUE( replaced->hasClass( UICodeEditorSplitter::PreviewReplacedClass ) );
	update();
	EXPECT_TRUE( splitter->isDocumentOpen( fileA ) == nullptr );

	// An edit keeps it, and undoing the edit doesn't bring the preview back.
	auto& doc = tab->getOwnedWidget()->asType<UICodeEditor>()->getDocument();
	doc.textInput( "x" );
	EXPECT_FALSE( splitter->isPreviewTab( tab ) );
	UITab* edited = tab;
	tab = openPreview( splitter, fileA );
	EXPECT_EQ( tabs->getTabCount(), 3u );
	EXPECT_TRUE( splitter->isDocumentOpen( fileB ) == edited );
	doc.undo();
	EXPECT_FALSE( splitter->isPreviewTab( edited ) );

	// A tab with unsaved changes can't be a preview.
	doc.textInput( "x" );
	splitter->setPreviewTab( edited );
	EXPECT_FALSE( splitter->isPreviewTab( edited ) );
	EXPECT_EQ( splitter->getPreviewTab( tabs ), tab );

	// A double click on the tab keeps it, the other buttons don't.
	MouseEvent rightClick( tab, Event::MouseDoubleClick, {}, EE_BUTTON_RMASK );
	tab->sendEvent( &rightClick );
	EXPECT_TRUE( splitter->isPreviewTab( tab ) );
	MouseEvent leftClick( tab, Event::MouseDoubleClick, {}, EE_BUTTON_LMASK );
	tab->sendEvent( &leftClick );
	EXPECT_FALSE( splitter->isPreviewTab( tab ) );

	// A drag keeps the tab only when it changes its place.
	splitter->setPreviewTab( tab );
	MouseEvent dragStart( tab, Event::OnDragStart, {}, EE_BUTTON_LMASK );
	MouseEvent dragStop( tab, Event::OnDragStop, {}, EE_BUTTON_LMASK );
	tab->sendEvent( &dragStart );
	tab->sendEvent( &dragStop );
	EXPECT_TRUE( splitter->isPreviewTab( tab ) );
	tab->sendEvent( &dragStart );
	tabs->moveTab( tab, 0 );
	tab->sendEvent( &dragStop );
	EXPECT_FALSE( splitter->isPreviewTab( tab ) );

	// Each split has its own preview, and moving one to another split keeps it.
	splitter->setPreviewTab( tab );
	auto* otherTabs = splitter->splitTabWidget( SplitDirection::Right, tabs );
	UITab* otherTab = splitter->createCodeEditorInTabWidget( otherTabs ).first;
	splitter->setPreviewTab( otherTab );
	EXPECT_TRUE( splitter->isPreviewTab( tab ) );
	EXPECT_TRUE( splitter->isPreviewTab( otherTab ) );
	transferTabTo( tab, otherTabs );
	EXPECT_EQ( tab->getTabWidget(), otherTabs );
	EXPECT_FALSE( splitter->isPreviewTab( tab ) );
	EXPECT_EQ( splitter->getPreviewTab( otherTabs ), otherTab );

	splitter->keepAllTabs();
	EXPECT_TRUE( splitter->getPreviewTab( otherTabs ) == nullptr );
	update();

	eeDelete( splitter );
}

// A tab gives the focus to its content when it's pressed, but the clicks are still for the tab.
UTEST( UICodeEditorSplitter, PreviewTabIsKeptByARealDoubleClick ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	EditorSplitterTestClient client;
	auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
	auto* tabs = splitter->createEditorWithTabWidget( app.getUI(), false );
	tabs->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	tabs->setSize( 600, 400 );
	const std::string dir = Sys::getProcessPath() + "assets" + FileSystem::getOSSlash() +
							"textformat" + FileSystem::getOSSlash();
	UITab* tab = openPreview( splitter, dir + "english.utf8.crlf.nobom.txt" );
	ASSERT_TRUE( splitter->isPreviewTab( tab ) );
	auto* editor = tab->getOwnedWidget()->asType<UICodeEditor>();
	int editorClicks = 0;
	for ( auto type : { Event::MouseClick, Event::MouseDoubleClick } )
		editor->on( type, [&editorClicks]( const Event* ) { editorClicks++; } );

	auto* input = app.getWindow()->getInput();
	const auto frame = [&app] { app.getUI()->update( Milliseconds( 16 ) ); };
	const auto send = [&]( Uint32 type ) {
		InputEvent event{};
		event.Type = type;
		event.WinID = app.getWindow()->getWindowID();
		event.button.button = EE_BUTTON_LEFT;
		input->cleanStates();
		input->pushEvent( event );
	};
	frame();
	input->cleanStates();
	input->setMousePos( tab->convertToWorldSpace( tab->getPixelsSize() * 0.5f ).asInt() );
	frame();
	ASSERT_TRUE( app.getUI()->getEventDispatcher()->getMouseOverNode() == tab );

	// With the press and the release in different frames, and both in the same one.
	for ( bool sameFrame : { false, true } ) {
		splitter->setPreviewTab( tab );
		// Ends the double click of the previous round.
		Sys::sleep( input->getDoubleClickInterval() + Milliseconds( 10 ) );
		for ( int click = 0; click < 2; ++click ) {
			EXPECT_TRUE( splitter->isPreviewTab( tab ) );
			send( InputEvent::MouseButtonDown );
			if ( !sameFrame )
				frame();
			send( InputEvent::MouseButtonUp );
			frame();
			EXPECT_TRUE( editor->hasFocus() );
			// Two clicks in the same millisecond aren't a double click.
			Sys::sleep( Milliseconds( 5 ) );
		}
		EXPECT_FALSE( splitter->isPreviewTab( tab ) );
	}
	EXPECT_EQ( editorClicks, 0 );

	input->cleanStates();
	eeDelete( splitter );
}

// The context menu of a tab takes the focus, and gives it back to the content of the selected tab.
UTEST( UICodeEditorSplitter, TabContextMenuReturnsTheFocus ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	for ( bool effects : { false, true } ) {
		app.getUI()->getUIThemeManager()->setDefaultEffectsEnabled( effects );
		EditorSplitterTestClient client;
		auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
		auto* tabs = splitter->createEditorWithTabWidget( app.getUI(), false );
		UITab* tab = tabs->getTab( 0 );
		UICodeEditor* editor = editorInTab( tabs, 0 );
		auto* other = UICodeEditor::New();
		other->setParent( app.getUI() );
		int selectedItems = 0;
		tab->on( Event::OnCreateContextMenu, [&selectedItems]( const Event* event ) {
			auto* menu = static_cast<const ContextMenuEvent*>( event )->getMenu();
			menu->add( "Item" );
			menu->on( Event::OnItemClicked, [&selectedItems]( const Event* ) { selectedItems++; } );
		} );
		const auto focused = [&app] { return app.getUI()->getEventDispatcher()->getFocusNode(); };
		const auto key = [&app]( Keycode code ) {
			app.getUI()->getEventDispatcher()->sendKeyDown( code, SCANCODE_UNKNOWN, 0, 0, false );
		};
		const auto openMenu = [&] {
			editor->setFocus();
			app.getUI()->getEventDispatcher()->sendMouseUp( tab, { 10, 10 }, EE_BUTTON_RMASK );
			EXPECT_TRUE( focused()->isType( UI_TYPE_POPUPMENU ) );
		};
		// The menu is closed when its animation ends.
		const auto finish = [&app] {
			for ( int i = 0; i < 4; ++i )
				app.getUI()->update( Seconds( 1 ) );
		};

		openMenu();
		key( KEY_ESCAPE );
		EXPECT_TRUE( editor->hasFocus() );
		finish();
		EXPECT_TRUE( editor->hasFocus() );

		openMenu();
		key( KEY_DOWN );
		key( KEY_RETURN );
		EXPECT_EQ( selectedItems, 1 );
		finish();
		EXPECT_TRUE( editor->hasFocus() );

		openMenu();
		other->setFocus();
		EXPECT_TRUE( other->hasFocus() );
		finish();
		EXPECT_TRUE( other->hasFocus() );

		other->close();
		// The splitter releases its tab widgets: it must be destroyed before them.
		eeDelete( splitter );
		tabs->close();
		app.getUI()->update( Time::Zero );
	}
}

// A right click opens the menu of the clicked widget, also when the menu of another one is open.
UTEST( UICodeEditorSplitter, ContextMenuReplacesTheOpenOne ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - unit tests" ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	for ( bool effects : { false, true } ) {
		app.getUI()->getUIThemeManager()->setDefaultEffectsEnabled( effects );
		EditorSplitterTestClient client;
		auto* splitter = TestableEditorSplitter::New( &client, app.getUI() );
		auto* tabs = splitter->createEditorWithTabWidget( app.getUI(), false );
		tabs->add( "Other", UICodeEditor::New() );
		tabs->setTabSelected( tabs->getTab( 0 ) );
		ASSERT_EQ( 2u, tabs->getTabCount() );
		tabs->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		tabs->setPixelsSize( 600, 400 );
		auto* input = UITextInput::New();
		input->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		input->setPixelsSize( 200, 30 );
		input->setParent( app.getUI() );
		UICodeEditor* editor = editorInTab( tabs, tabs->getTabSelectedIndex() );
		UIPopUpMenu* menu = nullptr;
		Node* owner = nullptr;
		const auto onMenu = [&]( const Event* event ) {
			menu = static_cast<const ContextMenuEvent*>( event )->getMenu();
			menu->add( "Item" );
			owner = event->getNode();
		};
		const std::vector<Node*> nodes{ tabs->getTab( 0 ), tabs->getTab( 1 ), editor, input };
		for ( Node* node : nodes )
			node->on( Event::OnCreateContextMenu, onMenu );
		const auto frames = [&app] {
			for ( int i = 0; i < 4; ++i )
				app.getUI()->update( Seconds( 1 ) );
		};
		const auto visibleMenus = [&app] {
			int visible = 0;
			for ( auto* popup : app.getUI()->getRoot()->findAllByType( UI_TYPE_POPUPMENU ) )
				visible += popup->isVisible() && !popup->isClosing() ? 1 : 0;
			return visible;
		};
		const auto rightClick = [&app]( Node* node ) {
			const auto size = node->getPixelsSize();
			const auto center = node->convertToWorldSpace( { size.x * 0.5f, size.y * 0.5f } );
			app.getUI()->getEventDispatcher()->sendMouseUp( node, center.asInt(), EE_BUTTON_RMASK );
		};
		for ( Node* first : nodes ) {
			for ( Node* second : nodes ) {
				editor->setFocus();
				rightClick( first );
				frames();
				EXPECT_EQ( 1, visibleMenus() );
				menu = nullptr;
				rightClick( second );
				ASSERT_TRUE( menu != nullptr );
				EXPECT_TRUE( owner == second );
				frames();
				EXPECT_EQ( 1, visibleMenus() );
				EXPECT_TRUE( menu->isVisible() );
				EXPECT_TRUE( menu->hasFocus() );
				app.getUI()->getEventDispatcher()->sendKeyDown( KEY_ESCAPE, SCANCODE_UNKNOWN, 0, 0,
																false );
				frames();
				EXPECT_EQ( 0, visibleMenus() );
				EXPECT_TRUE( second == input ? input->hasFocus() : editor->hasFocus() );
			}
		}
		// The input is destroyed with its menu open.
		rightClick( input );
		input->close();
		frames();
		app.getUI()->getEventDispatcher()->sendKeyDown( KEY_ESCAPE, SCANCODE_UNKNOWN, 0, 0, false );
		frames();

		// The splitter releases its tab widgets: it must be destroyed before them.
		eeDelete( splitter );
		tabs->close();
		app.getUI()->update( Time::Zero );
	}
}
