#include "../../tools/uieditor/filewatcher.hpp"
#include "utest.hpp"
#include <chrono>
#include <eepp/graphics/image.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <eepp/ui/tools/designpreviewcontroller.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiroot.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uiwebview.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>
#include <thread>

using namespace EE;
using namespace EE::System;
using namespace EE::Window;
using namespace EE::Scene;
using namespace EE::UI;
using namespace EE::UI::Tools;
using namespace EE::UI::Doc;

namespace {

UIDesignPreview* makePreview( UIApplication& app ) {
	auto context = app.getUI()->makeCurrent();
	auto* preview = UIDesignPreview::New();
	preview->setParent( app.getUI()->getRoot() );
	preview->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	preview->setPixelsSize( 200, 150 );
	return preview;
}

/** Destroys a preview before the host services it uses, as an application must do. */
struct PreviewSession {
	UIDesignPreview* preview;

	PreviewSession( UIDesignPreview* preview, DesignPreviewController::HostServices services ) :
		preview( preview ) {
		preview->getController().setHostServices( std::move( services ) );
	}

	~PreviewSession() { destroy(); }

	void destroy() { eeSAFE_DELETE( preview ); }
};

std::shared_ptr<TextDocument> buffer( const String& contents ) {
	auto doc = std::make_shared<TextDocument>( false );
	doc->textInput( contents );
	return doc;
}

void replaceText( TextDocument& doc, const String& contents ) {
	doc.selectAll();
	doc.textInput( contents );
}

bool waitFor( UIApplication& app, const std::function<bool()>& predicate ) {
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
	do {
		app.getUI()->update( Milliseconds( 16 ) );
		if ( predicate() )
			return true;
		std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
	} while ( std::chrono::steady_clock::now() < deadline );
	return false;
}

struct SourceFiles {
	std::string directory{ Sys::getTempPath() + "eepp-design-preview-" + UUID().toString() +
						   FileSystem::getOSSlash() };

	SourceFiles() { FileSystem::makeDir( directory ); }

	~SourceFiles() { FileSystem::dirRemoveAll( directory ); }
};

struct Documents {
	UnorderedMap<std::string, std::shared_ptr<TextDocument>> documents;
	UnorderedMap<Uint64, DesignPreviewController::Changed> listeners;
	std::shared_ptr<uieditor::FileWatcher> watcher;
	Uint64 nextID{ 0 };

	DesignPreviewController::HostServices services( bool reloadClean = false ) {
		DesignPreviewController::HostServices host;
		host.findDocument = [this]( const URI& uri ) {
			auto it = documents.find( uri.toString() );
			return it == documents.end() ? std::shared_ptr<TextDocument>{} : it->second;
		};
		host.subscribeDocuments = [this]( DesignPreviewController::Changed callback ) {
			auto id = ++nextID;
			listeners.emplace( id, std::move( callback ) );
			return [this, id] { listeners.erase( id ); };
		};
		if ( watcher ) {
			host.subscribeFiles = [service =
									   watcher]( const DesignPreviewController::WatchList& paths,
												 DesignPreviewController::FileChanged changed ) {
				return service->subscribe( paths, std::move( changed ) );
			};
		}
		host.reloadUnmodifiedDocuments = reloadClean;
		return host;
	}

	void publish( const URI& uri, const std::shared_ptr<TextDocument>& doc ) {
		if ( doc )
			documents[uri.toString()] = doc;
		else
			documents.erase( uri.toString() );
		for ( const auto& listener : listeners )
			listener.second();
	}
};

Float width( UIDesignPreview* preview, const std::string& selector = "#fixture" ) {
	auto* widget = preview->getPreviewScene()->getRoot()->querySelector( selector );
	return widget ? widget->getPixelsSize().x : -1.f;
}

} // namespace

UTEST( DesignPreviewController, IsolatesStylesReplacementsAndNestedHTML ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview isolation" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* first = makePreview( app );
	auto* second = makePreview( app );
	Documents docs;
	const URI style( "memory://fixture/style.css" );
	auto xml = buffer(
		"<vbox><GameWidget id='fixture'/><webview id='web' layout_width='match_parent' "
		"layout_height='80dp'><html><head><style>#nested { color: red; }</style></head><body><p "
		"id='nested'>Embedded</p></body></html></webview></vbox>" );
	docs.publish( style, buffer( "#fixture { width: 123px; }" ) );
	PreviewSession firstSession( first, docs.services() );
	auto& a = first->getController();
	PreviewSession secondSession( second, docs.services() );
	auto& b = second->getController();
	a.setStyleSheetSources( { style } );
	b.setStyleSheetSources( { style } );
	a.setWidgetReplacement( "GameWidget", "pushbutton" );
	b.setWidgetReplacement( "GameWidget", "textview" );
	ASSERT_TRUE( a.openDocument( xml ) );
	ASSERT_TRUE( b.openDocument( xml ) );
	ASSERT_TRUE( a.refresh() );
	app.getUI()->update( Milliseconds( 16 ) );
	auto* scene = first->getPreviewScene();
	ASSERT_TRUE( scene->getRoot()->find( "fixture" ) != nullptr );
	EXPECT_TRUE( scene->getRoot()->find( "fixture" )->isType( UI_TYPE_PUSHBUTTON ) );
	EXPECT_TRUE(
		second->getPreviewScene()->getRoot()->find( "fixture" )->isType( UI_TYPE_TEXTVIEW ) );
	EXPECT_FALSE( UIWidgetCreator::existsCustomWidgetCallback( "gamewidget" ) );
	EXPECT_EQ( SceneManager::instance()->count(), size_t( 1 ) );
	EXPECT_EQ( width( first ), 123.f );
	EXPECT_EQ( app.getUI()->getRoot()->querySelector( "#fixture" ), nullptr );
	auto* web = scene->getRoot()->find<UIWebView>( "web" );
	ASSERT_TRUE( web != nullptr );
	EXPECT_TRUE( web->getDocumentSceneNode()->getRoot()->querySelector( "#nested" ) != nullptr );
	EXPECT_EQ( scene->getRoot()->querySelector( "#nested" ), nullptr );
}

UTEST( DesignPreviewController, BuffersInvalidateWithoutEditorsAndKeepLastValidDocument ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview buffers" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	auto doc = buffer( "<widget id='initial'/>" );
	ASSERT_TRUE( controller.openDocument( doc ) );
	EXPECT_EQ( doc->clientOfTypeCount( TextDocument::Client::Auxiliary ), size_t( 1 ) );
	EXPECT_EQ( doc->clientOfTypeCount( TextDocument::Client::Core ), size_t( 0 ) );
	replaceText( *doc, "<widget id='updated'/>" );
	app.getUI()->update( Milliseconds( 16 ) );
	auto* lastValid = preview->getPreviewScene()->getRoot()->find( "updated" );
	ASSERT_TRUE( lastValid != nullptr );
	doc->resetUndoRedo();
	doc->textInput( "<" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( preview->getPreviewScene()->getRoot()->find( "updated" ), lastValid );
	EXPECT_FALSE( controller.getLastError().empty() );
	doc->undo();
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_TRUE( preview->getPreviewScene()->getRoot()->find( "updated" ) != nullptr );
	EXPECT_TRUE( controller.getLastError().empty() );
	controller.close();
	EXPECT_EQ( doc->clientOfTypeCount( TextDocument::Client::Auxiliary ), size_t( 0 ) );
}

UTEST( DesignPreviewController, FixedViewportAndHostViewportRemainDistinct ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview viewport" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	auto& controller = preview->getController();
	controller.setViewportSize( { 1920, 1080 } );
	EXPECT_TRUE( controller.getUseProjectViewport() );
	EXPECT_TRUE( preview->getPreviewScene()->getPixelsSize() == Sizef( 1920, 1080 ) );
	EXPECT_NEAR( preview->getPreviewScene()->getScale().x, 200.f / 1920.f, .0001f );
	preview->setPixelsSize( 300, 200 );
	EXPECT_TRUE( preview->getPreviewScene()->getPixelsSize() == Sizef( 1920, 1080 ) );
	EXPECT_NEAR( preview->getPreviewScene()->getScale().x, 300.f / 1920.f, .0001f );
	controller.setUseProjectViewport( false );
	EXPECT_TRUE( preview->getPreviewScene()->getPixelsSize() == Sizef( 300, 200 ) );
	EXPECT_EQ( preview->getPreviewScene()->getScale().x, 1.f );
	controller.setViewportSize( { 1920, 0 } );
	EXPECT_FALSE( controller.getUseProjectViewport() );
	EXPECT_TRUE( preview->getPreviewScene()->getPixelsSize() == Sizef( 300, 200 ) );
}

UTEST( DesignPreviewController, SharedWatcherAndBoundBuffersHaveIndependentLifetimes ) {
	SourceFiles files;
	const auto path = files.directory + "layout.xml";
	FileSystem::fileWrite( path, "<widget id='disk-initial'/>" );
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview watcher" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	Documents docs;
	docs.watcher = std::make_shared<uieditor::FileWatcher>( true, 10 );
	auto* first = makePreview( app );
	auto* second = makePreview( app );
	auto doc = std::make_shared<TextDocument>( false );
	ASSERT_EQ( doc->loadFromFile( path ), TextDocument::LoadStatus::Loaded );
	const URI uri = URI::fromFSPath( path );
	PreviewSession firstSession( first, docs.services() );
	auto& a = first->getController();
	PreviewSession secondSession( second, docs.services() );
	auto& b = second->getController();
	a.setRefreshDelay( Time::Zero );
	b.setRefreshDelay( Time::Zero );
	ASSERT_TRUE( a.openDocument( doc ) );
	ASSERT_TRUE( b.openLayout( uri ) );
	FileSystem::fileWrite( path, "<widget id='disk-external-change'/>" );
	ASSERT_TRUE( waitFor( app, [&] {
		return second->getPreviewScene()->getRoot()->find( "disk-external-change" );
	} ) );
	// Host-managed reload policy: even a clean bound buffer remains authoritative until reloaded.
	EXPECT_TRUE( first->getPreviewScene()->getRoot()->find( "disk-initial" ) != nullptr );
	EXPECT_FALSE( doc->isDirty() );
	doc->setDirtyOnFileSystem( true );
	ASSERT_EQ( doc->reload(), TextDocument::LoadStatus::Loaded );
	EXPECT_FALSE( doc->isDirtyOnFileSystem() );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_TRUE( first->getPreviewScene()->getRoot()->find( "disk-external-change" ) != nullptr );
	replaceText( *doc, "<widget id='unsaved'/>" );
	app.getUI()->update( Milliseconds( 16 ) );
	FileSystem::fileWrite( path, "<widget id='another-disk-version-with-longer-name'/>" );
	ASSERT_TRUE( waitFor( app, [&] {
		return second->getPreviewScene()->getRoot()->find(
			"another-disk-version-with-longer-name" );
	} ) );
	EXPECT_TRUE( first->getPreviewScene()->getRoot()->find( "unsaved" ) != nullptr );
	firstSession.destroy();
	EXPECT_EQ( doc->clientOfTypeCount( TextDocument::Client::Auxiliary ), size_t( 0 ) );
	FileSystem::fileWrite( path, "<widget id='surviving-subscriber'/>" );
	EXPECT_TRUE( waitFor( app, [&] {
		return second->getPreviewScene()->getRoot()->find( "surviving-subscriber" );
	} ) );
}

UTEST( DesignPreviewController, SaveAsUpdatesSourceURIAndBindingsDoNotRetainDocuments ) {
	SourceFiles files;
	const auto oldPath = files.directory + "original.xml";
	const auto newPath = files.directory + "renamed.xml";
	FileSystem::fileWrite( oldPath, "<widget id='initial'/>" );
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview save as" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	auto doc = std::make_shared<TextDocument>( false );
	ASSERT_EQ( doc->loadFromFile( oldPath ), TextDocument::LoadStatus::Loaded );
	ASSERT_TRUE( controller.openDocument( doc ) );
	ASSERT_TRUE( doc->save( newPath ) );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_TRUE( controller.getLayoutSource() == URI::fromFSPath( newPath ) );
	std::weak_ptr<TextDocument> weak = doc;
	doc.reset();
	EXPECT_TRUE( weak.expired() );
	EXPECT_TRUE( controller.refresh() );
	EXPECT_TRUE( preview->getPreviewScene()->getRoot()->find( "initial" ) != nullptr );
}

UTEST( DesignPreviewController, ThemeAndProjectCSSBuffersConnectWhenOpenedAndReopened ) {
	SourceFiles files;
	const auto themePath = files.directory + "breeze.css";
	const auto stylePath = files.directory + "style.css";
	FileSystem::fileWrite( themePath, "#fixture { width: 111px; }" );
	FileSystem::fileWrite( stylePath, "#fixture { height: 33px; }" );
	const URI theme = URI::fromFSPath( themePath );
	const URI style = URI::fromFSPath( stylePath );
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview CSS discovery" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	Documents docs;
	PreviewSession previewSession( preview, docs.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	controller.setThemeSources( { theme } );
	controller.addStyleSheet( style );
	auto xml = buffer( "<widget id='fixture'/>" );
	ASSERT_TRUE( controller.openDocument( xml ) );
	EXPECT_EQ( width( preview ), 111.f );
	auto css = std::make_shared<TextDocument>( false );
	ASSERT_EQ( css->loadFromFile( themePath ), TextDocument::LoadStatus::Loaded );
	docs.publish( theme, css );
	app.getUI()->update( Milliseconds( 16 ) );
	replaceText( *css, "#fixture { width: 222px; }" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( width( preview ), 222.f );
	// CSS focus never changes the pinned XML source.
	EXPECT_TRUE( controller.getLayoutSource() == xml->getURI() );
	auto authorCSS = std::make_shared<TextDocument>( false );
	ASSERT_EQ( authorCSS->loadFromFile( stylePath ), TextDocument::LoadStatus::Loaded );
	docs.publish( style, authorCSS );
	app.getUI()->update( Milliseconds( 16 ) );
	replaceText( *authorCSS, "#fixture { width: 333px; }" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( width( preview ), 333.f );
	controller.setUseBaseTheme( false );
	ASSERT_TRUE( controller.refresh() );
	EXPECT_EQ( width( preview ), 333.f );
	docs.publish( style, {} );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( authorCSS->clientOfTypeCount( TextDocument::Client::Auxiliary ), size_t( 0 ) );
	controller.setUseBaseTheme( true );
	ASSERT_TRUE( controller.refresh() );
	EXPECT_EQ( width( preview ), 222.f );
	docs.publish( theme, {} );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( width( preview ), 111.f );
	auto reopened = buffer( "#fixture { width: 444px; }" );
	docs.publish( theme, reopened );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( width( preview ), 444.f );
	controller.close();
	EXPECT_TRUE( controller.getLayoutSource().empty() );
	EXPECT_FALSE( controller.getUseProjectViewport() );
	EXPECT_EQ( preview->getPreviewScene()->getRoot()->find( "fixture" ), nullptr );
	// Theme settings intentionally survive ending a project session.
	EXPECT_EQ( controller.getThemeSources().size(), size_t( 1 ) );
}

UTEST( DesignPreviewController, StandaloneHostReloadsCleanXMLAndCSSButPreservesDirtyBuffers ) {
	SourceFiles files;
	const auto path = files.directory + "layout.xml";
	const auto cssPath = files.directory + "theme.css";
	FileSystem::fileWrite( path, "<widget id='fixture'/>" );
	FileSystem::fileWrite( cssPath, "#fixture { width: 111px; }" );
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview standalone reload" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	Documents docs;
	docs.watcher = std::make_shared<uieditor::FileWatcher>( true, 10 );
	auto xml = std::make_shared<TextDocument>( false );
	auto css = std::make_shared<TextDocument>( false );
	ASSERT_EQ( xml->loadFromFile( path ), TextDocument::LoadStatus::Loaded );
	ASSERT_EQ( css->loadFromFile( cssPath ), TextDocument::LoadStatus::Loaded );
	docs.publish( URI::fromFSPath( cssPath ), css );
	PreviewSession previewSession( preview, docs.services( true ) );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	controller.setThemeSources( { URI::fromFSPath( cssPath ) } );
	ASSERT_TRUE( controller.openDocument( xml ) );
	FileSystem::fileWrite( cssPath, "#fixture { width: 222px; height: 99px; }" );
	ASSERT_TRUE( waitFor( app, [&] { return width( preview ) == 222.f; } ) );
	EXPECT_FALSE( css->isDirty() );
	EXPECT_TRUE( css->getText().find( "222" ) != String::InvalidPos );
	replaceText( *css, "#fixture { width: 333px; }" );
	FileSystem::fileWrite( cssPath, "#fixture { width: 444px; height: 111px; }" );
	EXPECT_TRUE( waitFor( app, [&] { return width( preview ) == 333.f; } ) );
	FileSystem::fileWrite( path, "<widget id='changed-layout'/>" );
	EXPECT_TRUE( waitFor(
		app, [&] { return preview->getPreviewScene()->getRoot()->find( "changed-layout" ); } ) );
}

UTEST( DesignPreviewController, ProjectParsingSelectionAndInvalidManifestPreservePreview ) {
	SourceFiles files;
	const auto first = files.directory + "first.xml";
	const auto second = files.directory + "second.xml";
	const auto projectPath = files.directory + "project.xml";
	const auto cssPath = files.directory + "style.css";
	FileSystem::fileWrite( first, "<Custom id='fixture'/>" );
	FileSystem::fileWrite( second, "<widget id='second'/>" );
	FileSystem::fileWrite( cssPath, "#fixture { width: 123px; }" );
	FileSystem::fileWrite( projectPath,
						   "<uiproject><widget><customWidget name='Custom' "
						   "replacement='pushbutton'/></widget><layout width='1920' "
						   "height='1080'><path>first.xml</path><path>second.xml</path></"
						   "layout><stylesheet path='style.css'/></uiproject>" );
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview project" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	Documents docs;
	auto project = std::make_shared<TextDocument>( false );
	ASSERT_EQ( project->loadFromFile( projectPath ), TextDocument::LoadStatus::Loaded );
	docs.publish( URI::fromFSPath( projectPath ), project );
	PreviewSession previewSession( preview, docs.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	ASSERT_TRUE( controller.openProject( URI::fromFSPath( projectPath ) ) );
	EXPECT_EQ( controller.getLayouts().size(), size_t( 2 ) );
	EXPECT_TRUE( controller.getUseProjectViewport() );
	EXPECT_EQ( width( preview ), 123.f );
	ASSERT_TRUE( controller.selectLayout( URI::fromFSPath( second ) ) );
	auto* lastValid = preview->getPreviewScene()->getRoot()->find( "second" );
	ASSERT_TRUE( lastValid != nullptr );
	controller.setUseProjectViewport( false );
	replaceText( *project, "<uiproject>" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( preview->getPreviewScene()->getRoot()->find( "second" ), lastValid );
	EXPECT_EQ( controller.getLayouts().size(), size_t( 2 ) );
	EXPECT_FALSE( controller.getLastError().empty() );
	replaceText( *project, "<uiproject><layout width='1920' "
						   "height='1080'><path>second.xml</path></layout></uiproject>" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( controller.getLayouts().size(), size_t( 1 ) );
	EXPECT_TRUE( controller.getLastError().empty() );
	EXPECT_FALSE( controller.getUseProjectViewport() );
}

UTEST( DesignPreviewController, UntitledResourceBaseAndCSSSaveAsFollowTheirDocuments ) {
	SourceFiles files;
	const auto cssPath = files.directory + "style.css";
	const auto newCSS = files.directory + "renamed.css";
	const auto xmlPath = files.directory + "saved.xml";
	FileSystem::fileWrite( cssPath, "#fixture { width: 123px; }" );
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview untitled" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	Documents docs;
	auto css = std::make_shared<TextDocument>( false );
	ASSERT_EQ( css->loadFromFile( cssPath ), TextDocument::LoadStatus::Loaded );
	docs.publish( URI::fromFSPath( cssPath ), css );
	PreviewSession previewSession( preview, docs.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	controller.addStyleSheet( URI::fromFSPath( cssPath ) );
	auto xml = buffer( "<widget id='fixture'/>" );
	const URI base = URI::fromFSPath( files.directory );
	ASSERT_TRUE( controller.openDocument( xml, base ) );
	EXPECT_TRUE( preview->getPreviewScene()->getURI() == base );
	ASSERT_TRUE( css->save( newCSS ) );
	replaceText( *css, "#fixture { width: 333px; }" );
	// Publish the host's updated URI just as an editor document registry would.
	docs.publish( URI::fromFSPath( cssPath ), {} );
	docs.publish( URI::fromFSPath( newCSS ), css );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_TRUE( controller.getStyleSheetSources().front() == URI::fromFSPath( newCSS ) );
	EXPECT_EQ( width( preview ), 333.f );
	ASSERT_TRUE( xml->save( xmlPath ) );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_TRUE( preview->getPreviewScene()->getReferer() == URI::fromFSPath( xmlPath ) );
}

UTEST( DesignPreviewController,
	   InjectedServicesCancelAndLateWorkerSignalsNeverTouchDestroyedView ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview host bridge" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	DesignPreviewController::Changed documentsChanged;
	DesignPreviewController::FileChanged fileChanged;
	int subscriptions = 0;
	int cancellations = 0;
	DesignPreviewController::HostServices services;
	services.subscribeDocuments = [&]( DesignPreviewController::Changed callback ) {
		documentsChanged = std::move( callback );
		++subscriptions;
		return [&] { ++cancellations; };
	};
	services.subscribeFiles = [&]( const DesignPreviewController::WatchList&,
								   DesignPreviewController::FileChanged callback ) {
		fileChanged = std::move( callback );
		++subscriptions;
		return [&] { ++cancellations; };
	};

	auto doc = buffer( "<widget id='fixture'/>" );
	{
		PreviewSession previewSession( preview, std::move( services ) );
		auto& controller = preview->getController();
		ASSERT_TRUE( controller.openDocument( doc ) );
		controller.addStyleSheet( URI::fromFSPath( "missing.css" ) );
		auto lateFile = fileChanged;
		auto lateDocument = documentsChanged;
		previewSession.destroy();
		EXPECT_EQ( doc->clientOfTypeCount( TextDocument::Client::Auxiliary ), size_t( 0 ) );
		EXPECT_EQ( subscriptions, cancellations );
		std::thread worker( [&] {
			lateFile( URI::fromFSPath( "missing.css" ) );
			lateDocument();
		} );
		worker.join();
	}
	// Host may already have dequeued a callback when cancellation occurs. Its weak mailbox expires.
	fileChanged( URI::fromFSPath( "missing.css" ) );
	documentsChanged();
}

UTEST( DesignPreviewController, ResourceFolderChangesReloadOnlyPreviewOwnedAssets ) {
	SourceFiles files;
	const auto imagePath = files.directory + "asset.png";
	EE::Graphics::Image initial( 2, 3, 4, Color::Red );
	ASSERT_TRUE( initial.saveToFile( imagePath, EE::Graphics::Image::SaveType::PNG ) );
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview assets" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	Documents docs;
	docs.watcher = std::make_shared<uieditor::FileWatcher>( true, 10 );
	PreviewSession previewSession( preview, docs.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	controller.addImages( files.directory );
	auto xml = buffer( "<widget id='fixture'/>" );
	ASSERT_TRUE( controller.openDocument( xml ) );
	const auto& scope = preview->getPreviewScene()->getResourceScope();
	auto old = scope->findDrawableSource( "asset" );
	ASSERT_TRUE( old != nullptr );
	EXPECT_TRUE( old->getPixelsSize() == Sizef( 2, 3 ) );
	EXPECT_TRUE( app.getUI()->getResourceScope()->findDrawableSource( "asset" ) == nullptr );
	EE::Graphics::Image changed( 47, 59, 4, Color::Blue );
	ASSERT_TRUE( changed.saveToFile( imagePath, EE::Graphics::Image::SaveType::PNG ) );
	ASSERT_TRUE( waitFor( app, [&] {
		auto current = scope->findDrawableSource( "asset" );
		return current && current->getPixelsSize() == Sizef( 47, 59 );
	} ) );
	EXPECT_TRUE( scope->findDrawableSource( "asset" ).get() != old.get() );
	controller.close();
	EXPECT_TRUE( scope->findDrawableSource( "asset" ) == nullptr );
}

UTEST( DesignPreviewController, ProjectLayoutFoldersDiscoverExternalFiles ) {
	SourceFiles files;
	const auto folder = files.directory + "layouts" + FileSystem::getOSSlash();
	ASSERT_TRUE( FileSystem::makeDir( folder ) );
	FileSystem::fileWrite( folder + "first.xml", "<widget id='first'/>" );
	const auto projectPath = files.directory + "project.xml";
	FileSystem::fileWrite( projectPath,
						   "<uiproject><layout><path>layouts</path></layout></uiproject>" );
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview layout discovery" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	Documents docs;
	docs.watcher = std::make_shared<uieditor::FileWatcher>( true, 10 );
	PreviewSession previewSession( preview, docs.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	ASSERT_TRUE( controller.openProject( URI::fromFSPath( projectPath ) ) );
	EXPECT_EQ( controller.getLayouts().size(), size_t( 1 ) );
	const URI selected = controller.getLayoutSource();
	FileSystem::fileWrite( folder + "second.xml", "<widget id='second'/>" );
	EXPECT_TRUE( waitFor( app, [&] { return controller.getLayouts().size() == 2; } ) );
	EXPECT_TRUE( controller.getLayoutSource() == selected );
	EXPECT_TRUE( controller.selectLayout( URI::fromFSPath( folder + "second.xml" ) ) );
	EXPECT_TRUE( preview->getPreviewScene()->getRoot()->find( "second" ) != nullptr );
}

UTEST( DesignPreviewController, OpeningInvalidProjectOrLayoutPreservesLastValidView ) {
	SourceFiles files;
	const auto invalidManifest = files.directory + "invalid-project.xml";
	const auto project = files.directory + "project.xml";
	const auto layout = files.directory + "layout.xml";
	FileSystem::fileWrite( invalidManifest, "<uiproject>" );
	FileSystem::fileWrite( project,
						   "<uiproject><layout><path>layout.xml</path></layout></uiproject>" );
	FileSystem::fileWrite( layout, "<widget" );
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview transaction" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	Documents docs;
	docs.watcher = std::make_shared<uieditor::FileWatcher>( true, 10 );
	PreviewSession previewSession( preview, docs.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	auto source = buffer( "<widget id='initial'/>" );
	ASSERT_TRUE( controller.openDocument( source ) );
	auto* lastValid = preview->getPreviewScene()->getRoot()->find( "initial" );
	ASSERT_TRUE( lastValid != nullptr );
	EXPECT_FALSE( controller.openProject( URI::fromFSPath( invalidManifest ) ) );
	EXPECT_TRUE( controller.getProjectSource().empty() );
	EXPECT_EQ( preview->getPreviewScene()->getRoot()->find( "initial" ), lastValid );
	EXPECT_FALSE( controller.openProject( URI::fromFSPath( project ) ) );
	EXPECT_EQ( preview->getPreviewScene()->getRoot()->find( "initial" ), lastValid );
	// The new valid manifest is still observed, so fixing its incomplete layout needs no host glue.
	FileSystem::fileWrite( layout, "<widget id='fixed-project-layout'/>" );
	EXPECT_TRUE( waitFor( app, [&] {
		return preview->getPreviewScene()->getRoot()->find( "fixed-project-layout" );
	} ) );
}

namespace {

/** Project with an image folder and a layout folder, whose file events are sent by the test. */
struct ProjectFixture {
	static constexpr auto Manifest =
		"<uiproject><drawable><path>img</path></drawable><layout width='640' height='480'>"
		"<path>layouts</path></layout></uiproject>";
	SourceFiles files;
	DesignPreviewController::FileChanged fileChanged;
	int subscriptions{ 0 };
	int cancellations{ 0 };

	ProjectFixture() {
		FileSystem::makeDir( files.directory + "img" );
		FileSystem::makeDir( files.directory + "layouts" );
		write( "project.xml", Manifest );
		write( "layouts/main.xml", "<widget id='main'/>" );
		write( "other.xml", "<widget id='fixture'/>" );
	}

	DesignPreviewController::HostServices services() {
		DesignPreviewController::HostServices host;
		host.subscribeFiles = [this]( const DesignPreviewController::WatchList&,
									  DesignPreviewController::FileChanged callback ) {
			fileChanged = std::move( callback );
			++subscriptions;
			return [this] { ++cancellations; };
		};
		return host;
	}

	URI uri( const std::string& name ) const { return URI::fromFSPath( files.directory + name ); }

	void write( const std::string& name, const std::string& contents ) {
		FileSystem::fileWrite( files.directory + name, contents );
		if ( fileChanged )
			fileChanged( uri( name ) );
	}

	void writeImage( int width, int height ) {
		EE::Graphics::Image image( width, height, 4, Color::Red );
		image.saveToFile( files.directory + "img/asset.png", EE::Graphics::Image::SaveType::PNG );
		if ( fileChanged )
			fileChanged( uri( "img/asset.png" ) );
	}
};

} // namespace

UTEST( DesignPreviewController, BrokenManifestKeepsRenderingWithTheLastValidProject ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview broken manifest" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	ProjectFixture fixture;
	fixture.writeImage( 2, 3 );
	auto* preview = makePreview( app );
	PreviewSession session( preview, fixture.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	ASSERT_TRUE( controller.openProject( fixture.uri( "project.xml" ) ) );
	auto* root = preview->getPreviewScene()->getRoot();
	const auto& scope = preview->getPreviewScene()->getResourceScope();

	// The view has nothing new to show: its widgets are not recreated.
	auto* rendered = root->find( "main" );
	fixture.write( "project.xml", "<uiproject>" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_FALSE( controller.getLastError().empty() );
	EXPECT_EQ( root->find( "main" ), rendered );

	fixture.write( "layouts/main.xml", "<widget id='edited'/>" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_TRUE( root->find( "edited" ) != nullptr );
	EXPECT_FALSE( controller.getLastError().empty() );

	// Both changes happen with a broken manifest, and its later repair must not lose them.
	fixture.writeImage( 47, 59 );
	fixture.write( "layouts/added.xml", "<widget id='added'/>" );
	app.getUI()->update( Milliseconds( 16 ) );
	fixture.write( "project.xml", ProjectFixture::Manifest );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_TRUE( controller.getLastError().empty() );
	EXPECT_EQ( controller.getLayouts().size(), size_t( 2 ) );
	auto asset = scope->findDrawableSource( "asset" );
	ASSERT_TRUE( asset != nullptr );
	EXPECT_TRUE( asset->getPixelsSize() == Sizef( 47, 59 ) );
}

UTEST( DesignPreviewController, AssetChangesSurviveAnInvalidLayout ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview pending assets" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	ProjectFixture fixture;
	fixture.writeImage( 2, 3 );
	auto* preview = makePreview( app );
	PreviewSession session( preview, fixture.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	ASSERT_TRUE( controller.openProject( fixture.uri( "project.xml" ) ) );
	fixture.write( "layouts/main.xml", "<widget" );
	fixture.writeImage( 47, 59 );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_FALSE( controller.getLastError().empty() );
	// The layout returns to the contents already rendered, but the image did change.
	fixture.write( "layouts/main.xml", "<widget id='main'/>" );
	app.getUI()->update( Milliseconds( 16 ) );
	auto asset = preview->getPreviewScene()->getResourceScope()->findDrawableSource( "asset" );
	ASSERT_TRUE( asset != nullptr );
	EXPECT_TRUE( asset->getPixelsSize() == Sizef( 47, 59 ) );
}

UTEST( DesignPreviewController, ProjectChangesOnlyReplaceLayoutsTheProjectListed ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview selection" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	ProjectFixture fixture;
	auto* preview = makePreview( app );
	PreviewSession session( preview, fixture.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	ASSERT_TRUE( controller.openProject( fixture.uri( "project.xml" ) ) );
	ASSERT_TRUE( controller.openLayout( fixture.uri( "other.xml" ) ) );
	fixture.write( "layouts/added.xml", "<widget id='added'/>" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( controller.getLayouts().size(), size_t( 2 ) );
	EXPECT_TRUE( controller.getLayoutSource() == fixture.uri( "other.xml" ) );
	// A listed layout that disappears is replaced by the first one.
	ASSERT_TRUE( controller.selectLayout( fixture.uri( "layouts/main.xml" ) ) );
	FileSystem::fileRemove( fixture.files.directory + "layouts/main.xml" );
	fixture.fileChanged( fixture.uri( "layouts/main.xml" ) );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_TRUE( controller.getLayoutSource() == fixture.uri( "layouts/added.xml" ) );
}

UTEST( DesignPreviewController, MissingStyleSheetIsReportedWithoutBlockingThePreview ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview missing style" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	ProjectFixture fixture;
	fixture.write( "style.css", "#fixture { width: 123px; }" );
	auto* preview = makePreview( app );
	PreviewSession session( preview, fixture.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	controller.addStyleSheet( fixture.uri( "missing.css" ) );
	controller.addStyleSheet( fixture.uri( "style.css" ) );
	EXPECT_TRUE( controller.openLayout( fixture.uri( "other.xml" ) ) );
	EXPECT_EQ( width( preview ), 123.f );
	EXPECT_TRUE( controller.getLastError().find( "missing.css" ) != std::string::npos );
	fixture.write( "missing.css", "#fixture { height: 45px; }" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_TRUE( controller.getLastError().empty() );
	EXPECT_EQ(
		preview->getPreviewScene()->getRoot()->find<UIWidget>( "fixture" )->getPixelsSize().y,
		45.f );
}

UTEST( DesignPreviewController, StateIsNotifiedOnceWithTheWholeProjectUpdated ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview notifications" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	ProjectFixture fixture;
	auto* preview = makePreview( app );
	PreviewSession session( preview, fixture.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	int notifications = 0;
	Sizef viewport;
	URI layout;
	controller.setOnStateChanged( [&] {
		++notifications;
		viewport = controller.getViewportSize();
		layout = controller.getLayoutSource();
	} );
	ASSERT_TRUE( controller.openProject( fixture.uri( "project.xml" ) ) );
	EXPECT_EQ( notifications, 1 );
	EXPECT_TRUE( viewport == Sizef( 640, 480 ) );
	fixture.write( "project.xml", "<uiproject><layout width='800' height='600'>"
								  "<path>other.xml</path></layout></uiproject>" );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( notifications, 2 );
	EXPECT_TRUE( viewport == Sizef( 800, 600 ) );
	EXPECT_TRUE( layout == fixture.uri( "other.xml" ) );
	controller.close();
	EXPECT_EQ( notifications, 3 );
}

UTEST( DesignPreviewController, ClosingTheHostContainerEndsTheSession ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview ownership" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	ProjectFixture fixture;
	auto* tab = UIWidget::New();
	tab->setParent( app.getUI()->getRoot() );
	auto* preview = makePreview( app );
	preview->setParent( tab );
	preview->getController().setHostServices( fixture.services() );
	auto doc = buffer( "<widget id='fixture'/>" );
	ASSERT_TRUE( preview->getController().openProject( fixture.uri( "project.xml" ) ) );
	ASSERT_TRUE( preview->getController().openDocument( doc ) );
	EXPECT_GT( fixture.subscriptions, fixture.cancellations );
	tab->close();
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( fixture.subscriptions, fixture.cancellations );
	EXPECT_EQ( doc->clientOfTypeCount( TextDocument::Client::Auxiliary ), size_t( 0 ) );
}

UTEST( DesignPreviewController, AttachedStylesSurviveManifestChanges ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview attached styles" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	ProjectFixture fixture;
	for ( const auto* name : { "a.css", "b.css", "attached.css" } )
		fixture.write( name, "" );
	auto* preview = makePreview( app );
	PreviewSession session( preview, fixture.services() );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	fixture.write( "project.xml", "<uiproject><stylesheet path='a.css'/></uiproject>" );
	ASSERT_TRUE( controller.openProject( fixture.uri( "project.xml" ) ) );
	controller.addStyleSheet( fixture.uri( "attached.css" ) );
	fixture.write( "project.xml", "<uiproject><stylesheet path='b.css'/></uiproject>" );
	app.getUI()->update( Milliseconds( 16 ) );
	const auto styles = controller.getStyleSheetSources();
	ASSERT_EQ( styles.size(), size_t( 2 ) );
	EXPECT_TRUE( styles[0] == fixture.uri( "b.css" ) );
	EXPECT_TRUE( styles[1] == fixture.uri( "attached.css" ) );
}

UTEST( DesignPreviewController, BaseThemeSuppliesItsStyleSheet ) {
	UIApplication app(
		WindowSettings{ 480, 320, "Design preview theme stylesheet" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* preview = makePreview( app );
	auto& controller = preview->getController();
	controller.setRefreshDelay( Time::Zero );
	// Themes can be generated in memory: there is no file to read the styles from.
	auto makeTheme = []( const std::string& css ) {
		return UITheme::loadFromString( "generated", "generated", "", nullptr, css );
	};
	controller.setBaseTheme( makeTheme( "#fixture { width: 111px; }" ) );
	auto xml = buffer( "<widget id='fixture'/>" );
	ASSERT_TRUE( controller.openDocument( xml ) );
	EXPECT_EQ( width( preview ), 111.f );

	controller.setBaseTheme( makeTheme( "#fixture { width: 122px; }" ) );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( width( preview ), 122.f );

	controller.setUseBaseTheme( false );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_NE( width( preview ), 122.f );
	controller.setUseBaseTheme( true );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( width( preview ), 122.f );

	// Explicit sources replace it, and the project styles have precedence over both.
	SourceFiles files;
	const auto themePath = files.directory + "theme.css";
	const auto stylePath = files.directory + "style.css";
	FileSystem::fileWrite( themePath, "widget { height: 20px; }" );
	FileSystem::fileWrite( stylePath, "#fixture { width: 133px; }" );
	controller.setThemeSources( { URI::fromFSPath( themePath ) } );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_NE( width( preview ), 122.f );
	controller.setThemeSources( {} );
	controller.addStyleSheet( URI::fromFSPath( stylePath ) );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( width( preview ), 133.f );
	EXPECT_EQ( width( preview, "widget" ), 133.f );
}
