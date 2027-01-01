// Resources of the UI loaded from URI schemes other than http(s).

#include "utest.hpp"
#include "vfs_test_utils.hpp"

#include <eepp/graphics/fontfamily.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/texturedrawable.hpp>
#include <eepp/network/cookiemanager.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/zip.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/tools/htmlformatter.hpp>
#include <eepp/ui/uihtmlimage.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uimarkdownview.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwebview.hpp>
#include <eepp/ui/webresourcecache.hpp>
#include <eepp/vfs/ui/vfsresourceloaders.hpp>
#include <eepp/window/engine.hpp>
#include <functional>
#include <map>
#include <mutex>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Network;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::CSS;
using namespace EE::UI::Tools;
using namespace EE::VFS;
using namespace EE::Window;

namespace {

const char* const TestSvg = R"(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32">
<rect width="32" height="32" fill="#f00"/></svg>)";

std::string pngBytes( int width, int height ) {
	Image image( width, height, 4, Color::Red );
	const std::string path = Sys::getTempPath() + "eepp-scheme-image-" +
							 String::toString( Sys::getProcessID() ) + ".png";
	std::string bytes;
	if ( image.saveToFile( path, Image::SaveType::PNG ) )
		FileSystem::fileGet( path, bytes );
	FileSystem::fileRemove( path );
	return bytes;
}

// A scene whose cache gets everything from a map of files by their URI, from another thread.
struct SchemeFixture {
	std::map<std::string, std::string> files;
	std::mutex mutex;
	std::vector<WebResourceRequest> requests;
	WebResourceCachePtr cache{ WebResourceCache::New() };
	UISceneNode* scene{ nullptr };
	std::shared_ptr<ThreadPool> pool{ ThreadPool::createShared( 2 ) };

	SchemeFixture() {
		Engine::instance()->createWindow(
			WindowSettings( 640, 480, "Resource schemes", WindowStyle::Default,
							WindowBackend::Default, 32, {}, 1, false, true ) );
		FileSystem::changeWorkingDirectory( Sys::getProcessPath() );
		FontTrueType* font = FontTrueType::New( "NotoSans-Regular" ).get();
		font->loadFromFile( "../assets/fonts/NotoSans-Regular.ttf" );
		FontFamily::loadFromRegular( font );
		scene = UISceneNode::New();
		SceneManager::instance()->add( scene );
		scene->getUIThemeManager()->setDefaultFont( font );
		scene->setWebResourceCache( cache );
		for ( const char* scheme : { "x-test", "x-other", "https" } ) {
			cache->setSchemeFetcher( scheme, [this]( const WebResourceRequest& request,
													 WebResourceCache::FetchCompletion done ) {
				std::string body;
				bool found = false;
				{
					std::lock_guard<std::mutex> lock( mutex );
					requests.push_back( request );
					auto file = files.find( request.uri.toString() );
					found = file != files.end();
					if ( found )
						body = file->second;
				}
				pool->run( [done = std::move( done ), body = std::move( body ), found] {
					done( Http::Response::create(
						found ? Http::Response::Ok : Http::Response::NotFound, body ) );
				} );
			} );
		}
	}

	~SchemeFixture() {
		pool.reset();
		// It keeps textures, that can't outlive the engine.
		cache.reset();
		Engine::destroySingleton();
	}

	bool pumpUntil( const std::function<bool()>& done ) {
		Clock clock;
		while ( !done() ) {
			if ( clock.getElapsedTime() > Seconds( 5 ) )
				return false;
			Sys::sleep( Milliseconds( 2 ) );
			SceneManager::instance()->update( Milliseconds( 16 ) );
		}
		return true;
	}

	void pump( int frames = 20 ) {
		for ( int i = 0; i < frames; ++i ) {
			Sys::sleep( Milliseconds( 1 ) );
			SceneManager::instance()->update( Milliseconds( 16 ) );
		}
	}

	int requestsOf( const std::string& scheme ) {
		std::lock_guard<std::mutex> lock( mutex );
		return static_cast<int>(
			std::count_if( requests.begin(), requests.end(), [&scheme]( const auto& request ) {
				return request.uri.getScheme() == scheme;
			} ) );
	}

	static Sizef sizeOf( const DrawablePtr& drawable ) {
		if ( !drawable || drawable->getDrawableType() != Drawable::TEXTUREDRAWABLE )
			return {};
		const auto& texture = static_cast<TextureDrawable*>( drawable.get() )->getTexture();
		return texture ? texture->getPixelsSize() : Sizef{};
	}

	static DrawablePtr background( UIWidget* widget ) {
		auto* background = widget->getBackground();
		auto* layer = background ? background->getLayer( 0 ) : nullptr;
		return layer ? layer->getDrawable() : DrawablePtr{};
	}

	void loadHTML( const std::string& html ) {
		scene->loadLayoutFromString( HTMLFormatter::HTMLtoXML( html ) );
	}
};

const std::string AllResources = R"html(<html><head>
	<link rel="stylesheet" href="x-test://host/css/page.css">
	<style>
		@import url(x-test://host/css/imported.css);
		#back { width: 50px; height: 50px; background-image: url(x-test://host/img/back.png); }
	</style></head>
	<body><img id="image" src="x-test://host/img/image.png"><div id="back"></div>
	<div id="linked">linked</div><div id="imported">imported</div></body></html>)html";

} // namespace

UTEST( ResourceSchemes, ImagesOfOtherSchemes ) {
	SchemeFixture test;
	test.files["x-test://host/img/image.png"] = pngBytes( 20, 10 );
	test.files["x-test://host/img/back.png"] = pngBytes( 30, 10 );
	test.files["x-test://host/img/other.png"] = pngBytes( 40, 10 );
	test.loadHTML( AllResources );
	auto* image = UIImage::New();
	image->setParent( test.scene->getRoot() );
	image->setStyleSheetProperty( StyleSheetProperty( "src", "x-test://host/img/other.png" ) );

	auto* html = test.scene->getRoot()->find( "image" )->asType<UIHTMLImage>();
	auto* back = test.scene->getRoot()->find( "back" )->asType<UIWidget>();
	EXPECT_TRUE( test.pumpUntil( [&] {
		return SchemeFixture::sizeOf( html->getDrawable() ) == Sizef( 20, 10 ) &&
			   SchemeFixture::sizeOf( image->getDrawable() ) == Sizef( 40, 10 ) &&
			   SchemeFixture::sizeOf( SchemeFixture::background( back ) ) == Sizef( 30, 10 );
	} ) );

	// Any other drawable goes through the resolver.
	auto drawable = test.scene->getDrawableResolver().resolve( "x-test://host/img/other.png" );
	EXPECT_TRUE( SchemeFixture::sizeOf( drawable ) == Sizef( 40, 10 ) );
	EXPECT_TRUE( test.scene->getDrawableResolver().resolve( "x-unknown://host/a.png" ) == nullptr );

	// A missing one shows its alt text.
	html->setStyleSheetProperty( StyleSheetProperty( "src", "x-test://host/missing.png" ) );
	EXPECT_TRUE( test.pumpUntil( [&] { return html->getDrawable() == nullptr; } ) );
}

UTEST( ResourceSchemes, SvgSizesRasterizeFromOneRequest ) {
	SchemeFixture test;
	// Without authority: URI::toString() writes it with a single slash.
	test.files[URI( "x-test:///arrow.svg" ).toString()] = TestSvg;
	std::vector<UIImage*> images;
	for ( Float size : { 16.f, 48.f } ) {
		auto* image = UIImage::New();
		image->setParent( test.scene->getRoot() );
		image->setScaleType( UIScaleType::Expand );
		image->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		image->setStyleSheetProperty( StyleSheetProperty( "src", "x-test:///arrow.svg" ) );
		image->setSize( size, size );
		images.push_back( image );
	}
	EXPECT_TRUE( test.pumpUntil( [&] {
		SceneManager::instance()->draw();
		return std::all_of( images.begin(), images.end(), []( UIImage* image ) {
			return SchemeFixture::sizeOf( image->getDrawable() ) == image->getPixelsSize();
		} );
	} ) );
	EXPECT_EQ( test.requestsOf( "x-test" ), 1 );
}

UTEST( ResourceSchemes, StyleSheetsAndImports ) {
	SchemeFixture test;
	test.files["x-test://host/css/page.css"] =
		"@import url(nested.css);\n#linked { width: 111px; height: 5px; }";
	test.files["x-test://host/css/nested.css"] = "#linked { width: 1px; min-height: 77px; }";
	test.files["x-test://host/css/imported.css"] =
		"@import url(x-test://host/css/deep.css);\n@import url(x-test://host/css/missing.css);\n"
		"#imported { width: 122px; }";
	test.files["x-test://host/css/deep.css"] = "#imported { height: 33px; }";
	test.loadHTML( AllResources );
	auto* linked = test.scene->getRoot()->find( "linked" )->asType<UIWidget>();
	auto* imported = test.scene->getRoot()->find( "imported" )->asType<UIWidget>();
	EXPECT_TRUE( test.pumpUntil( [&] {
		return linked->getPropertyString( "width" ) == "111dp" &&
			   linked->getPropertyString( "min-height" ) == "77px" &&
			   imported->getPropertyString( "width" ) == "122dp" &&
			   imported->getPropertyString( "height" ) == "33dp";
	} ) );
	EXPECT_STDSTREQ( linked->getPropertyString( "width" ), "111dp" );
	EXPECT_STDSTREQ( linked->getPropertyString( "min-height" ), "77px" );
	EXPECT_STDSTREQ( imported->getPropertyString( "width" ), "122dp" );
	EXPECT_STDSTREQ( imported->getPropertyString( "height" ), "33dp" );
}

UTEST( ResourceSchemes, ImportsAcceptEverySyntaxAndDontBlock ) {
	SchemeFixture test;
	for ( const char* name : { "a", "b", "c", "d" } ) {
		test.files["https://web/" + std::string( name ) + ".css"] =
			"#target { min-height: 7px; } #" + std::string( name ) + " { width: 55px; }";
	}
	// The style sheet that imports others is after them in the cascade.
	test.loadHTML( R"html(<html><head><style>
		@import "https://web/a.css";
		@import 'https://web/b.css';
		@import url("https://web/c.css");
		@import url(https://web/d.css);
		#target { min-height: 9px; }
	</style></head><body><div id="target">t</div><div id="a">a</div><div id="b">b</div>
	<div id="c">c</div><div id="d">d</div></body></html>)html" );
	EXPECT_EQ( test.requestsOf( "https" ), 4 );
	const auto widthOf = [&]( const char* id ) {
		return test.scene->getRoot()->find( id )->asType<UIWidget>()->getPropertyString( "width" );
	};
	EXPECT_TRUE( test.pumpUntil( [&] { return widthOf( "a" ) == "55dp"; } ) );
	for ( const char* id : { "a", "b", "c", "d" } )
		EXPECT_STDSTREQ( widthOf( id ), "55dp" );
	EXPECT_STDSTREQ( test.scene->getRoot()
						 ->find( "target" )
						 ->asType<UIWidget>()
						 ->getPropertyString( "min-height" ),
					 "9px" );
}

UTEST( ResourceSchemes, ImportRulesOfAnyForm ) {
	const auto check = [&]( const std::string& rule, const std::string& url, bool active = true ) {
		StyleSheetParser parser;
		parser.setBaseURI( URI( "https://web/css/" ) );
		parser.setDeferRemoteImports( true );
		ASSERT_TRUE( parser.loadFromString( rule + "#own { width: 1px; }" ) );
		ASSERT_EQ_MSG( parser.getMissingImports().size(), (size_t)1, rule.c_str() );
		EXPECT_STDSTREQ( parser.getMissingImports()[0], url );
		EXPECT_TRUE_MSG( parser.getStyleSheet().getStyleFromSelector( "#own" ) != nullptr,
						 rule.c_str() );

		StyleSheetParser complete;
		complete.setBaseURI( URI( "https://web/css/" ) );
		complete.setImports( { { url, "#other { width: 1px; }" } } );
		ASSERT_TRUE( complete.loadFromString( rule + "#own { width: 1px; }" ) );
		auto other = complete.getStyleSheet().getStyleFromSelector( "#other" );
		ASSERT_TRUE_MSG( other != nullptr, rule.c_str() );
		EXPECT_EQ_MSG( other->getMediaQueryList() != nullptr, !active, rule.c_str() );
	};
	const std::string url( "https://web/css/a.css" );
	for ( const char* rule :
		  { "@import \"a.css\";", "@import\"a.css\";", "@import'a.css';", "@import\n\t\"a.css\";",
			"@import url(a.css);", "@import url( a.css );", "@import url( 'a.css' );",
			"@import URL(\"a.css\");", "/* a */ @import /* b; */ \"a.css\" /* c */;" } )
		check( rule, url );
	for ( const char* rule :
		  { "@import \"a.css\" print;", "@import \"a.css\"print;", "@import url(a.css)print;",
			"@import url( 'a.css' ) /* c */ print;" } )
		check( rule, url, false );
	check( "@import \"a b.css\";", "https://web/css/a%20b.css" );
}

UTEST( ResourceSchemes, NestedMediaQueriesMustAllMatch ) {
	bool valid = true;
	const auto activeRules = [&valid]( const std::string& css ) {
		StyleSheetParser parser;
		parser.setBaseURI( URI( "https://web/" ) );
		parser.setImports( {
			{ "https://web/a.css",
			  "#a { width: 1px; } @media (min-width: 100px) { #b { width: 1px; } } "
			  "@import \"b.css\" screen;" },
			{ "https://web/b.css", "#c { width: 1px; }" },
		} );
		valid &= parser.loadFromString( css );
		const auto active = []( StyleSheet& sheet ) {
			MediaFeatures features{};
			features.type = media_type_screen;
			features.width = 500;
			sheet.updateMediaLists( features );
			std::string names;
			for ( const auto& style : sheet.getStyles() ) {
				if ( sheet.isMediaValid( style->getMediaQueryList() ) )
					names += style->getSelector().getName();
			}
			return names;
		};
		const std::string names = active( parser.getStyleSheet() );
		// What print() writes means the same.
		StyleSheetParser printed;
		valid &= printed.loadFromString( parser.getStyleSheet().print() );
		valid &= active( printed.getStyleSheet() ).size() == names.size();
		return names;
	};
	EXPECT_STDSTREQ( activeRules( "@import \"a.css\";" ), "#a#b#c" );
	EXPECT_STDSTREQ( activeRules( "@import \"a.css\" screen;" ), "#a#b#c" );
	EXPECT_STDSTREQ( activeRules( "@import \"a.css\" print; #own { width: 1px; }" ), "#own" );
	EXPECT_STDSTREQ(
		activeRules( "@media print { #x { width: 1px; } @media screen { #y { width: 1px; } } "
					 "#z { width: 1px; } } #own { width: 1px; }" ),
		"#own" );
	EXPECT_STDSTREQ(
		activeRules( "@media print, (min-width: 400px) { @media (max-width: 600px) { "
					 "#in { width: 1px; } } @media (max-width: 450px) { #out { width: 1px; } } }" ),
		"#in" );
	EXPECT_TRUE( valid );
}

UTEST( ResourceSchemes, MalformedMediaQueries ) {
	for ( const char* query : { "@media (", "@media ()", "@media (not", "@media not(", "@media ,",
								"@media (:)", "@media (min-width:)", "@media )", "@media", "" } ) {
		MediaQueryList::parse( query );
		StyleSheetParser parser;
		EXPECT_TRUE( parser.loadFromString( std::string( query ) + " { #a { width: 1px; } }" ) );
	}
}

UTEST( ResourceSchemes, EndlessImportsStop ) {
	SchemeFixture test;
	std::atomic<int> count{ 0 };
	// A chain, and a tree.
	for ( int width : { 1, 3 } ) {
		count = 0;
		test.cache->setSchemeFetcher( "https", [&count,
												width]( const WebResourceRequest&,
														WebResourceCache::FetchCompletion done ) {
			std::string css;
			for ( int i = 0; i < width; ++i )
				css += "@import \"" + String::toString( ++count ) + ".css\";\n";
			done( Http::Response::create( Http::Response::Ok, css + "#own { min-height: 7px; }" ) );
		} );
		const std::string host = "https://web" + String::toString( width );
		test.loadHTML( "<html><head><style>@import \"" + host +
					   "/first.css\"; #own { width: 55px; }</style></head><body><div id=\"own\">o"
					   "</div></body></html>" );
		auto* own = test.scene->getRoot()->getLastChild()->find( "own" )->asType<UIWidget>();
		EXPECT_TRUE( test.pumpUntil( [&] {
			return own->getPropertyString( "width" ) == "55dp" &&
				   own->getPropertyString( "min-height" ) == "7px";
		} ) );
		EXPECT_LT( count.load(), 1000 );
	}
}

UTEST( ResourceSchemes, ImportsAreRelativeToTheirStyleSheet ) {
	SchemeFixture test;
	const std::string png = pngBytes( 20, 10 );
	test.files["https://web/css/a/first.css"] =
		"@import \"../b/second.css\";\n"
		"#first { width: 11px; height: 50px; background-image: url(img/a.png); }";
	// They import each other, and a URL can have semicolons.
	test.files["https://web/css/b/second.css"] =
		"@import url(../a/first.css);\n@import url(\"third.css?x;y\") screen;\n"
		"#second { width: 22px; height: 50px; background-image: url('img/b.png'); }";
	test.files["https://web/css/b/third.css?x;y"] = "#third { width: 33px; }";
	test.files["https://web/css/a/img/a.png"] = png;
	test.files["https://web/css/b/img/b.png"] = png;
	test.files["https://web/css/page.css"] = "@import \"a/first.css\";";
	const std::string body = "</head><body><div id=\"first\">1</div><div id=\"second\">2</div>"
							 "<div id=\"third\">3</div></body></html>";
	test.files["https://web/style"] =
		"<html><head><style>@import \"css/a/first.css\";</style>" + body;
	test.files["https://web/link"] =
		"<html><head><link rel=\"stylesheet\" href=\"css/page.css\">" + body;

	// The same with files.
	vfstest::TempDir dir;
	for ( const char* name : { "css/a/img/", "css/b/img/" } )
		ASSERT_TRUE( FileSystem::makeDir( dir.path + name, true ) );
	const std::string web( "https://web/" );
	for ( const auto& file : test.files ) {
		std::string name = file.first.substr( web.size() );
		if ( String::contains( name, "?" ) )
			continue;
		std::string data = file.second;
		String::replaceAll( data, "?x;y", "" );
		if ( name == "style" || name == "link" )
			name += ".html";
		ASSERT_TRUE( FileSystem::fileWrite( dir.path + name, data ) );
	}
	ASSERT_TRUE( FileSystem::fileWrite( dir.path + "css/b/third.css", "#third { width: 33px; }" ) );

	auto* view = UIWebView::New();
	view->setParent( test.scene->getRoot() );
	view->setPixelsSize( 300, 200 );
	view->setWebResourceCache( test.cache );
	for ( const URI& page : { URI( "https://web/style" ), URI( "https://web/link" ),
							  URI::fromFSPath( dir.path + "style.html" ),
							  URI::fromFSPath( dir.path + "link.html" ) } ) {
		int loaded = 0;
		const auto id = view->on( Event::OnNavigationCompleted, [&]( const Event* ) { ++loaded; } );
		view->loadURI( page );
		ASSERT_TRUE( test.pumpUntil( [&] { return loaded == 1; } ) );
		view->removeEventListener( id );
		const auto find = [&]( const char* name ) {
			return view->getDocumentSceneNode()->getRoot()->find( name )->asType<UIWidget>();
		};
		EXPECT_TRUE_MSG( test.pumpUntil( [&] {
			return find( "first" )->getPropertyString( "width" ) == "11dp" &&
				   find( "second" )->getPropertyString( "width" ) == "22dp" &&
				   find( "third" )->getPropertyString( "width" ) == "33dp" &&
				   SchemeFixture::sizeOf( SchemeFixture::background( find( "first" ) ) ) ==
					   Sizef( 20, 10 ) &&
				   SchemeFixture::sizeOf( SchemeFixture::background( find( "second" ) ) ) ==
					   Sizef( 20, 10 );
		} ),
						 page.toString().c_str() );
	}

	// The style sheets of an application can use the names of its drawables.
	ASSERT_TRUE( FileSystem::fileWrite( dir.path + "css/b/third.css",
										"#third { background-image: url(name); }" ) );
	StyleSheetParser parser;
	ASSERT_TRUE( parser.loadFromString( "@import \"" + dir.path + "css/a/first.css\";" ) );
	auto third = parser.getStyleSheet().getStyleFromSelector( "#third" );
	ASSERT_TRUE( third != nullptr );
	bool named = false;
	for ( const auto& property : third->getProperties() )
		named |= property.second.getValue() == "url(name)";
	EXPECT_TRUE( named );
}

UTEST( ResourceSchemes, OnlyLocalDocumentsLoadFiles ) {
	SchemeFixture test;
	vfstest::TempDir dir;
	std::string font;
	ASSERT_TRUE( FileSystem::fileGet( "../assets/fonts/DejaVuSansMono.ttf", font ) );
	ASSERT_TRUE( FileSystem::fileWrite( dir.path + "mono.ttf", font ) );
	ASSERT_TRUE( FileSystem::fileWrite( dir.path + "a.png", pngBytes( 20, 10 ) ) );
	ASSERT_TRUE( FileSystem::fileWrite( dir.path + "linked.css", "#linked { width: 111px; }" ) );
	ASSERT_TRUE(
		FileSystem::fileWrite( dir.path + "imported.css", "#imported { width: 122px; }" ) );
	std::string page = R"html(<html><head>
		<link rel="stylesheet" href="FILES/linked.css">
		<style>
			@import "FILES/imported.css";
			@font-face { font-family: "Local Mono"; src: url(FILES/mono.ttf); }
			#back { width: 50px; height: 50px; background-image: url(FILES/a.png); }
		</style></head>
		<body><img id="image" src="FILES/a.png"><div id="back"></div>
		<div id="inline" style="width:50px;height:50px;background-image:url(FILES/a.png)"></div>
		<div id="linked">linked</div><div id="imported">imported</div></body></html>)html";
	std::string files = URI::fromFSPath( dir.path ).toString();
	files.pop_back();
	String::replaceAll( page, "FILES", files );
	const std::string upperPage = [&] {
		std::string upper( page );
		String::replaceAll( upper, "file://", "FILE://" );
		return upper;
	}();
	test.files["https://web/"] = page;
	test.files["https://web/upper"] = upperPage;
	test.files["x-test://host/"] = page;
	ASSERT_TRUE( FileSystem::fileWrite( dir.path + "page.html", page ) );

	auto* view = UIWebView::New();
	view->setParent( test.scene->getRoot() );
	view->setPixelsSize( 300, 200 );
	view->setWebResourceCache( test.cache );
	int loaded = 0;
	int failed = 0;
	view->on( Event::OnNavigationCompleted, [&]( const Event* ) { ++loaded; } );
	view->on( Event::OnNavigationError, [&]( const Event* ) { ++failed; } );
	auto* scene = view->getDocumentSceneNode();
	const auto find = [&]( const char* id ) {
		return scene->getRoot()->find( id )->asType<UIWidget>();
	};
	const auto countLoaded = [&] {
		int count = 0;
		count += find( "linked" )->getPropertyString( "width" ) == "111dp";
		count += find( "imported" )->getPropertyString( "width" ) == "122dp";
		count += find( "image" )->asType<UIHTMLImage>()->getDrawable() != nullptr;
		count += SchemeFixture::background( find( "back" ) ) != nullptr;
		count += SchemeFixture::background( find( "inline" ) ) != nullptr;
		count += scene->getFontFromNamesList( "Local Mono" ) != nullptr;
		return count;
	};
	const URI local( URI::fromFSPath( dir.path + "page.html" ) );
	for ( const char* uri : { "https://web/", "https://web/upper", "x-test://host/" } ) {
		loaded = failed = 0;
		view->loadURI( URI( uri ) );
		ASSERT_TRUE( test.pumpUntil( [&] { return loaded == 1; } ) );
		test.pump();
		EXPECT_EQ_MSG( countLoaded(), 0, uri );
		scene->navigate( { local } );
		test.pump();
		EXPECT_EQ( loaded, 1 );
		EXPECT_EQ( failed, 1 );
	}

	loaded = failed = 0;
	view->loadURI( local );
	ASSERT_TRUE( test.pumpUntil( [&] { return loaded == 1; } ) );
	EXPECT_TRUE( test.pumpUntil( [&] { return countLoaded() == 6; } ) );
	scene->navigate( { local } );
	EXPECT_TRUE( test.pumpUntil( [&] { return loaded == 2; } ) );
	EXPECT_EQ( failed, 0 );

	// A document inside of the application's scene.
	auto* markdown = UIMarkdownView::New();
	markdown->setParent( test.scene->getRoot() );
	const std::string text = "![one](" + files + "/a.png)\n\n[link](" + files + "/page.md)";
	const auto image = [&] {
		return markdown->findByType<UIHTMLImage>( UI_TYPE_HTML_IMAGE )->getDrawable();
	};
	markdown->loadFromString( text, "https://host/page.md" );
	test.pump();
	EXPECT_TRUE( image() == nullptr );
	markdown->loadFromString( text, dir.path + "page.md" );
	EXPECT_TRUE( test.pumpUntil( [&] { return image() != nullptr; } ) );
}

UTEST( ResourceSchemes, FontsOfOtherSchemes ) {
	SchemeFixture test;
	std::string font;
	ASSERT_TRUE( FileSystem::fileGet( "../assets/fonts/DejaVuSansMono.ttf", font ) );
	test.files["x-test://host/mono.ttf"] = font;
	test.loadHTML( R"html(<html><head><style>
		@font-face { font-family: "Remote Mono"; src: url(x-test://host/mono.ttf); }
	</style></head><body>text</body></html>)html" );
	EXPECT_TRUE( test.pumpUntil(
		[&] { return test.scene->getFontFromNamesList( "Remote Mono" ) != nullptr; } ) );
}

UTEST( ResourceSchemes, DocumentsOnlyLoadWhatTheyCan ) {
	SchemeFixture test;
	auto& scene = *test.scene;
	const auto check = [&]( const char* document, const char* uri ) {
		return scene.canRequestResource( URI( uri ), URI( document ) );
	};
	for ( const char* document : { "", "file:///home/a.html", "https://host/", "http://host/",
								   "x-test://host/", "x-unknown://host/" } ) {
		EXPECT_TRUE( check( document, "https://any/a.png" ) );
		EXPECT_TRUE( check( document, "HTTP://any/a.png" ) );
		// These have their own loaders.
		EXPECT_FALSE( check( document, "file:///a.png" ) );
		EXPECT_FALSE( check( document, "data:image/png;base64,AAAA" ) );
		EXPECT_FALSE( check( document, "a.png" ) );
		EXPECT_FALSE( check( document, "x-unknown://host/a.png" ) );
	}
	for ( const char* document : { "", "file:///home/a.html" } ) {
		EXPECT_TRUE( check( document, "x-test://host/a.png" ) );
		EXPECT_TRUE( check( document, "x-other://any/a.png" ) );
	}
	for ( const char* document : { "http://host/", "https://host/" } ) {
		EXPECT_FALSE( check( document, "x-test://host/a.png" ) );
		EXPECT_FALSE( check( document, "X-TEST://host/a.png" ) );
	}
	const char* own = "x-test://user@host:22/docs/page.html";
	EXPECT_TRUE( check( own, "x-test://user@HOST:22/a.png" ) );
	EXPECT_FALSE( check( own, "x-test://user@other:22/a.png" ) );
	EXPECT_FALSE( check( own, "x-test://root@host:22/a.png" ) );
	EXPECT_FALSE( check( own, "x-test://user@host:23/a.png" ) );
	EXPECT_FALSE( check( own, "x-other://user@host:22/a.png" ) );
}

UTEST( ResourceSchemes, WebPagesCantReachOtherSchemes ) {
	SchemeFixture test;
	const std::string image = pngBytes( 20, 10 );
	for ( const char* name : { "image", "back", "icon", "linked" } )
		test.files["x-test://host/img/" + std::string( name ) + ".png"] = image;
	test.files["x-test://host/css/page.css"] = "#linked { width: 111px; }";
	test.files["x-test://host/css/imported.css"] = "#imported { width: 122px; }";
	test.files["https://web/page.css"] =
		"@import url(x-test://host/css/imported.css);\n"
		"@font-face { font-family: Remote; src: url(x-test://host/font.ttf); }\n"
		"#linked { background-image: url(x-test://host/img/linked.png); height: 9px; }";
	std::string page( AllResources );
	String::replaceAll( page, "<style>",
						"<link rel=\"icon\" href=\"x-test://host/img/icon.png\">"
						"<link rel=\"stylesheet\" href=\"page.css\"><style>" );
	test.files["https://web/"] = page;
	test.files["x-test://host/page.html"] = page;

	auto* view = UIWebView::New();
	view->setParent( test.scene->getRoot() );
	view->setPixelsSize( 300, 200 );
	view->setWebResourceCache( test.cache );
	int loaded = 0;
	std::string error;
	view->on( Event::OnNavigationCompleted, [&]( const Event* ) { ++loaded; } );
	view->on( Event::OnNavigationError, [&]( const Event* event ) {
		error = static_cast<const UIWebView::NavigationEvent*>( event )->error;
	} );
	view->loadURI( URI( "https://web/" ) );
	ASSERT_TRUE( test.pumpUntil( [&] { return loaded == 1; } ) );
	auto* document = view->getDocumentSceneNode();
	auto* linked = document->getRoot()->find( "linked" )->asType<UIWidget>();
	EXPECT_TRUE( test.pumpUntil( [&] { return linked->getPropertyString( "height" ) == "9dp"; } ) );
	test.pump();
	EXPECT_EQ( test.requestsOf( "x-test" ), 0 );
	EXPECT_TRUE( document->getRoot()->find( "image" )->asType<UIHTMLImage>()->getDrawable() ==
				 nullptr );

	// Nor with a link.
	document->navigate( { URI( "x-test://host/page.html" ) } );
	test.pump();
	EXPECT_EQ( test.requestsOf( "x-test" ), 0 );
	EXPECT_FALSE( error.empty() );
	EXPECT_EQ( loaded, 1 );

	// The user can open it, and then it loads its own resources.
	view->loadURI( URI( "x-test://host/page.html" ) );
	ASSERT_TRUE( test.pumpUntil( [&] { return loaded == 2; } ) );
	auto* own = document->getRoot()->find( "image" )->asType<UIHTMLImage>();
	EXPECT_TRUE( test.pumpUntil(
		[&] { return SchemeFixture::sizeOf( own->getDrawable() ) == Sizef( 20, 10 ); } ) );
}

UTEST( ResourceSchemes, HeadersAreOnlyForTheWeb ) {
	SchemeFixture test;
	test.scene->getCookieManager().storeCookiesFromHeader( "host", "id=1" );
	const auto headersOf = [&]( const char* document, const char* uri ) {
		test.scene->setURIFromURL( URI( document ) );
		WebResourceRequest request;
		request.uri = URI( uri );
		request.kind = WebResourceKind::StyleSheet;
		request.reuse = false;
		test.requests.clear();
		test.scene->requestWebResource( std::move( request ), {} );
		test.pump( 5 );
		std::lock_guard<std::mutex> lock( test.mutex );
		return test.requests.size() == 1 ? test.requests[0].headers : Http::Request::FieldTable{};
	};
	auto web = headersOf( "https://host/page", "https://host/a" );
	EXPECT_STDSTREQ( web["referer"], "https://host/page" );
	EXPECT_STDSTREQ( web["Cookie"], "id=1" );
	EXPECT_TRUE( headersOf( "x-test://host/page", "x-test://host/a" ).empty() );
	EXPECT_STDSTREQ(
		headersOf( "https://user:secret@host/page?a=1#part", "https://other/a" )["referer"],
		"https://host/page?a=1" );
	// Where a document that isn't from the web is only concerns the user.
	for ( const char* document : { "x-test://user@host/page", "file:///home/user/page.html" } ) {
		auto headers = headersOf( document, "https://host/a" );
		EXPECT_EQ( headers.count( "referer" ), 0u );
		EXPECT_EQ( headers.count( "Cookie" ), 1u );
	}
}

UTEST( ResourceSchemes, MarkdownDocuments ) {
	SchemeFixture test;
	test.files["x-test://host/docs/page.md"] = "![one](../img/a.png)\n\n[next](next.md#part)";
	test.files["x-test://host/docs/next.md"] = "next";
	test.files["x-test://host/img/a.png"] = pngBytes( 20, 10 );
	test.files[URI( "x-test:///local.md" ).toString()] = "local";
	auto* scroll = UIScrollableMarkdownView::New();
	scroll->setParent( test.scene->getRoot() );
	scroll->setHistoryNavigationEnabled( true );
	auto* view = scroll->getMarkdownView();
	int loaded = 0;
	int failed = 0;
	view->on( Event::OnNavigationCompleted, [&]( const Event* ) { ++loaded; } );
	view->on( Event::OnNavigationError, [&]( const Event* ) { ++failed; } );

	view->loadFromFile( "x-test://host/docs/page.md" );
	ASSERT_TRUE( test.pumpUntil( [&] { return loaded == 1; } ) );
	EXPECT_STDSTREQ( view->getDocumentPath(), "x-test://host/docs/page.md" );
	auto* image = view->findByType<UIHTMLImage>( UI_TYPE_HTML_IMAGE );
	ASSERT_TRUE( image != nullptr );
	EXPECT_TRUE( test.pumpUntil(
		[&] { return SchemeFixture::sizeOf( image->getDrawable() ) == Sizef( 20, 10 ); } ) );

	EXPECT_TRUE( view->navigate( { URI( "next.md#part" ) } ) );
	ASSERT_TRUE( test.pumpUntil( [&] { return loaded == 2; } ) );
	EXPECT_STDSTREQ( view->getDocumentPath(), "x-test://host/docs/next.md" );
	EXPECT_FALSE( view->navigate( { URI( "https://host/other.md" ) } ) );
	EXPECT_FALSE( view->navigate( { URI( "x-other://host/other.md" ) } ) );

	// Going back reads the document again.
	{
		std::lock_guard<std::mutex> lock( test.mutex );
		test.files["x-test://host/docs/page.md"] = "changed";
	}
	scroll->goHistoryBack();
	ASSERT_TRUE( test.pumpUntil( [&] { return loaded == 3; } ) );
	EXPECT_STDSTREQ( view->getDocumentPath(), "x-test://host/docs/page.md" );
	EXPECT_TRUE( view->findByType<UIHTMLImage>( UI_TYPE_HTML_IMAGE ) == nullptr );

	view->loadFromFile( URI( "x-test:///local.md" ).toString() );
	EXPECT_TRUE( test.pumpUntil( [&] { return loaded == 4; } ) );
	view->loadFromFile( "x-test://host/missing.md" );
	EXPECT_TRUE( test.pumpUntil( [&] { return failed == 1; } ) );

	// The policy is the one of the document, not the one of the scene that shows it.
	const int requests = test.requestsOf( "x-test" );
	view->loadFromString( "![one](x-test://host/img/a.png)\n\n"
						  "<div style=\"background-image: url(x-test://host/img/a.png)\">a</div>",
						  "https://host/page.md" );
	test.pump();
	EXPECT_EQ( test.requestsOf( "x-test" ), requests );
	EXPECT_FALSE( view->canRequestResource( URI( "x-test://host/img/a.png" ) ) );
}

UTEST( ResourceSchemes, FilesOfAVirtualFileSystem ) {
	vfstest::TempDir dir;
	const std::string archive = dir.path + "docs.zip";
	const std::string png = pngBytes( 20, 10 );
	{
		Zip zip;
		ASSERT_TRUE( zip.create( archive ) );
		const auto add = [&zip]( const std::string& name, const std::string& data ) {
			return zip.addFile( reinterpret_cast<const Uint8*>( data.data() ), data.size(), name );
		};
		ASSERT_TRUE( add( "docs/page.md", "![one](../img/a.png)\n\n![two](missing.png)" ) );
		ASSERT_TRUE( add( "img/a.png", png ) );
		ASSERT_TRUE( zip.close() );
	}
	SchemeFixture test;
	VirtualFileSystem vfs;
	VFSResourceLoaders::install( vfs );
	EXPECT_TRUE( test.cache->canFetch( URI( "zip:///a.zip!/a" ) ) );
	EXPECT_FALSE( test.cache->canFetch( URI( "file:///a" ) ) );

	const auto page = ZipProvider::makeURI( URI::fromFSPath( archive ), "/docs/page.md" );
	auto* view = UIMarkdownView::New();
	view->setParent( test.scene->getRoot() );
	int loaded = 0;
	view->on( Event::OnNavigationCompleted, [&]( const Event* ) { ++loaded; } );
	view->loadFromFile( page.toString() );
	ASSERT_TRUE( test.pumpUntil( [&] { return loaded == 1; } ) );
	auto images = view->findAllByType( UI_TYPE_HTML_IMAGE );
	ASSERT_EQ( images.size(), (size_t)2 );
	EXPECT_TRUE( test.pumpUntil( [&] {
		return SchemeFixture::sizeOf( images[0]->asType<UIHTMLImage>()->getDrawable() ) ==
				   Sizef( 20, 10 ) &&
			   images[1]->asType<UIHTMLImage>()->getDrawable() == nullptr;
	} ) );

	std::mutex mutex;
	std::optional<WebResourceResult> result;
	const auto request = [&]( const URI& uri ) {
		WebResourceRequest request;
		request.uri = uri;
		request.kind = WebResourceKind::Font;
		result.reset();
		test.scene->requestWebResource( std::move( request ),
										[&]( const WebResourceResult& received ) {
											std::lock_guard<std::mutex> lock( mutex );
											result = received;
										} );
		test.pumpUntil( [&] {
			std::lock_guard<std::mutex> lock( mutex );
			return result.has_value();
		} );
	};
	request( ZipProvider::makeURI( URI::fromFSPath( archive ), "/none" ) );
	ASSERT_TRUE( result.has_value() );
	EXPECT_FALSE( result->success );
	EXPECT_EQ( result->status, static_cast<int>( Http::Response::NotFound ) );
	EXPECT_TRUE( String::contains( result->error, "NotFound" ) );

	// A provider registered later.
	vfs.registerProvider( std::make_shared<MemoryProvider>( "x-memory" ) );
	EXPECT_FALSE( test.cache->canFetch( URI( "x-memory:///a" ) ) );
	VFSResourceLoaders::install( vfs );
	EXPECT_TRUE( test.cache->canFetch( URI( "x-memory:///a" ) ) );
	const URI small( "x-memory:///small.bin" );
	const URI large( "x-memory:///large.bin" );
	ASSERT_TRUE( static_cast<bool>(
		vfstest::waitFor( vfs.writeAll( small, std::string_view( "small" ) ) ) ) );
	// MSVC crashes evaluating the construction of a vector of this size at compile time.
	std::vector<Uint8> largeData;
	largeData.resize( VFSResourceLoaders::MaxResourceSize + 1, 'a' );
	ASSERT_TRUE(
		static_cast<bool>( vfstest::waitFor( vfs.writeAll( large, std::move( largeData ) ) ) ) );
	request( small );
	ASSERT_TRUE( result.has_value() );
	EXPECT_TRUE( result->success && result->data && *result->data == "small" );
	request( large );
	ASSERT_TRUE( result.has_value() );
	EXPECT_FALSE( result->success );
	EXPECT_TRUE( String::contains( result->error, "maximum" ) );

	VFSResourceLoaders::uninstall();
	EXPECT_FALSE( test.cache->canFetch( URI( "zip:///a.zip!/a" ) ) );
}

UTEST( ResourceSchemes, UninstallingCompletesWhatIsLoading ) {
	auto cache = WebResourceCache::New();
	auto session = cache->createSession();
	auto generation = cache->beginNavigation( session, URI() );
	std::atomic<int> completed{ 0 };
	for ( int round = 0; round < 20; ++round ) {
		VirtualFileSystem vfs;
		vfs.registerProvider( std::make_shared<MemoryProvider>( "x-memory" ) );
		vfstest::waitFor( vfs.writeAll( URI( "x-memory:///a" ), std::string_view( "a" ) ) );
		VFSResourceLoaders::install( vfs );
		for ( int i = 0; i < 20; ++i ) {
			WebResourceRequest request;
			request.uri = URI( String::format( "x-memory:///a?%d-%d", round, i ) );
			cache->requestData( session, generation, std::move( request ),
								[&completed]( const WebResourceResult& ) { ++completed; } );
		}
		VFSResourceLoaders::uninstall();
	}
	EXPECT_EQ( completed.load(), 400 );
	EXPECT_EQ( cache->getInFlightCount(), 0u );
}
