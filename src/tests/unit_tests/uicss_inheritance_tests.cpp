#include "../../eepp/ui/css/cssfunctionbounds.hpp"
#include "utest.hpp"
#include <eepp/graphics/font.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/resourcescope.hpp>
#include <eepp/scene/node.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/ui/css/stylesheet.hpp>
#include <eepp/ui/css/stylesheetlength.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/css/stylesheetpropertiesparser.hpp>
#include <eepp/ui/css/stylesheetproperty.hpp>
#include <eepp/ui/css/stylesheetpropertyanimation.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/models/itemlistmodel.hpp>
#include <eepp/ui/tools/htmlformatter.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiborderdrawable.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uicombobox.hpp>
#include <eepp/ui/uiconsole.hpp>
#include <eepp/ui/uidropdownlist.hpp>
#include <eepp/ui/uilistview.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uirichtext.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uislider.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uitextedit.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uitextspan.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uitooltip.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>
#include <eepp/window/input.hpp>
#include <random>

using namespace EE;
using namespace EE::UI;
using namespace EE::UI::CSS;
using namespace EE::Scene;
using namespace EE::Graphics;

namespace {

class ResolutionStorageTestStyle : public UIStyle {
  public:
	ResolutionStorageTestStyle() : UIStyle( nullptr ) {}

	struct Probe {
		const StyleSheetProperty* firstAddress{};
		const StyleSheetProperty* nestedAddress{};
		const StyleSheetProperty* reusedAddress{};
		std::string firstValueBeforeNested;
		std::string firstValueAfterNested;
		std::string nestedValue;
	};

	Probe probe( const StyleSheetProperty& first, const StyleSheetProperty& nested ) {
		Probe probe;
		{
			auto firstResolution = resolveProperty( &first );
			probe.firstAddress = firstResolution.get();
			probe.firstValueBeforeNested = firstResolution.get()->getValue();
			{
				auto nestedResolution = resolveProperty( &nested );
				probe.nestedAddress = nestedResolution.get();
				probe.nestedValue = nestedResolution.get()->getValue();
			}
			probe.firstValueAfterNested = firstResolution.get()->getValue();
		}
		{
			auto reusedResolution = resolveProperty( &first );
			probe.reusedAddress = reusedResolution.get();
		}
		return probe;
	}

	PropertyResolution resolveForTest( const StyleSheetProperty& property ) {
		return resolveProperty( &property );
	}

	// The resolved value of a property, or of its first layer when the property is indexed.
	std::string resolve( const StyleSheetProperty& property ) {
		auto resolution = resolveProperty( &property );
		const StyleSheetProperty* resolved = resolution.get();
		if ( resolved->getPropertyIndexCount() > 0 )
			return resolved->getPropertyIndex( 0 ).getValue();
		return resolved->getValue();
	}
};

} // namespace

UTEST( CSSParser, UnknownPropertiesKeepDistinctNameHashes ) {
	StyleSheetProperty first( "data-first", "one" );
	StyleSheetProperty second( "data-second", "two" );

	EXPECT_TRUE( first.getPropertyDefinition() == nullptr );
	EXPECT_TRUE( second.getPropertyDefinition() == nullptr );
	EXPECT_EQ( first.getId(), String::hash( "data-first" ) );
	EXPECT_EQ( second.getId(), String::hash( "data-second" ) );
	EXPECT_NE( first.getId(), second.getId() );
	EXPECT_TRUE( first.getPropertyId() == PropertyId::Invalid );
	EXPECT_TRUE( first.getShorthandId() == ShorthandId::Invalid );
}

UTEST( CSSParser, DefinitionBackedPropertiesUseCanonicalDefinitionName ) {
	auto* definition =
		StyleSheetSpecification::instance()->getProperty( PropertyId::BackgroundColor );
	ASSERT_TRUE( nullptr != definition );
	StyleSheetProperty property( definition, "#010203" );

	EXPECT_FALSE( property.isEmpty() );
	EXPECT_STDSTREQ( definition->getName(), property.getName() );
	EXPECT_EQ( definition->getId(), property.getNameHash() );
}

UTEST( CSSParser, SkipsEmptyAndIncompleteDeclarations ) {
	const auto count = []( std::string_view text ) {
		return StyleSheetPropertiesParser( text ).getProperties().size();
	};
	EXPECT_EQ( size_t( 1 ), count( ";width:5px" ) );
	EXPECT_EQ( size_t( 2 ), count( "width:5px;;height:6px;" ) );
	EXPECT_EQ( size_t( 1 ), count( "color red; width:5px" ) );
	EXPECT_EQ( size_t( 0 ), count( ";" ) );
	StyleSheetPropertiesParser parser( " ; width : 5px" );
	ASSERT_EQ( size_t( 1 ), parser.getProperties().size() );
	EXPECT_STDSTREQ( std::string( "width" ), parser.getProperties().begin()->second.getName() );
}

UTEST( CSSParser, CommentsPreserveDeclarationContext ) {
	StyleSheetPropertiesParser parser( R"css(
		color /* before colon */ : red;
		margin: 1px /* between values */ 2px;
		font-family: "A/* literal */B";
		/* between declarations */ width: 140px;
		line-height: 40px !important /* final declaration without semicolon */
	)css" );
	const auto& properties = parser.getProperties();

	auto lineHeight = properties.find(
		StyleSheetSpecification::instance()->getProperty( PropertyId::LineHeight )->getId() );
	auto color = properties.find(
		StyleSheetSpecification::instance()->getProperty( PropertyId::Color )->getId() );
	auto marginTop = properties.find(
		StyleSheetSpecification::instance()->getProperty( PropertyId::MarginTop )->getId() );
	auto marginRight = properties.find(
		StyleSheetSpecification::instance()->getProperty( PropertyId::MarginRight )->getId() );
	auto fontFamily = properties.find(
		StyleSheetSpecification::instance()->getProperty( PropertyId::FontFamily )->getId() );
	auto width = properties.find(
		StyleSheetSpecification::instance()->getProperty( PropertyId::Width )->getId() );

	ASSERT_TRUE( lineHeight != properties.end() );
	ASSERT_TRUE( color != properties.end() );
	ASSERT_TRUE( marginTop != properties.end() );
	ASSERT_TRUE( marginRight != properties.end() );
	ASSERT_TRUE( fontFamily != properties.end() );
	ASSERT_TRUE( width != properties.end() );
	EXPECT_TRUE( lineHeight->second.getValue() == "40px" );
	EXPECT_TRUE( color->second.getValue() == "red" );
	EXPECT_TRUE( marginTop->second.getValue() == "1px" );
	EXPECT_TRUE( marginRight->second.getValue() == "2px" );
	EXPECT_TRUE( fontFamily->second.getValue().find( "/* literal */" ) != std::string::npos );
	EXPECT_TRUE( width->second.getValue() == "140px" );
}

UTEST( CSSParser, StatementAtRuleDoesNotConsumeFollowingRule ) {
	StyleSheetParser parser;
	ASSERT_TRUE( parser.loadFromString( std::string_view{ R"css(
		@charset "UTF-8";
		:root { --color-bg: #0c0c0c; }
	)css" } ) );

	auto rootStyle = parser.getStyleSheet().getStyleFromSelector( ":root" );
	ASSERT_TRUE( rootStyle != nullptr );
	EXPECT_TRUE( rootStyle->getVariableByName( "--color-bg" ).getValue() == "#0c0c0c" );
}

UTEST( CSSInheritance, HtmlXmlLoadingInheritance ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Inheritance Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		body {
		  background-color: white;
		  color: #FF0000;
		}
		</style>
	</head>
<body>
	<div id="testdiv">This is not color black</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );

	// Check if the div inherited the color black (#FF0000) from body
	if ( Color( "#FF0000" ) != div->getFontColor() ) {
		printf( "div color is: %s\n", div->getFontColor().toHexString().c_str() );
	}
	EXPECT_TRUE( Color( "#FF0000" ) == div->getFontColor() );
}

UTEST( CSSInheritance, ComputedFontSize ) {
	for ( Float scale : { 1.f, 1.5f, 2.f, 2.5f } ) {
		UTEST_PRINT_STEP( String::format( "SCALE %.1f", scale ).c_str() );
		UIApplication app( WindowSettings( 800, 600, "eepp - CSS Inheritance Test",
										   WindowStyle::Default, WindowBackend::Default, 32 ),
						   UIApplication::Settings(
							   Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), scale ) );

		std::string xml = R"html(
<html>
	<head>
		<style>
		body {
		  font-size: 16px;
		}
		h1 {
		  font-size: 2em;
		}
		</style>
	</head>
<body>
	<h1 id="testh1">test text</h1>
</body>
</html>
    )html";

		UIWidget* root = app.getUI()->loadLayoutFromString( xml );
		EXPECT_TRUE( root != nullptr );

		UIRichText* h1 = root->querySelector( "#testh1" )->asType<UIRichText>();
		EXPECT_TRUE( h1 != nullptr );

		EXPECT_NEAR( 32u * scale, h1->getFontSize(), 1.f );

		Node* child = h1->getFirstChild();
		EXPECT_TRUE( child != nullptr );
		EXPECT_TRUE( child->isWidget() );

		UIWidget* childWidget = child->asType<UIWidget>();
		std::string pxStr = childWidget->getPropertyString(
			StyleSheetSpecification::instance()->getProperty( PropertyId::FontSize ) );
		EXPECT_FALSE( pxStr.empty() );
		EXPECT_NEAR( 32u * scale,
					 childWidget->lengthFromValue( StyleSheetProperty( "font-size", pxStr ) ),
					 1.f );
	}
}

UTEST( CSSInheritance, ComputedFontSizePercentageAndRem ) {
	for ( Float scale : { 1.f, 1.5f, 2.f, 2.5f } ) {
		UTEST_PRINT_STEP( String::format( "SCALE %.1f", scale ).c_str() );
		UIApplication app( WindowSettings( 800, 600, "eepp - CSS Inheritance Test 2",
										   WindowStyle::Default, WindowBackend::Default, 32 ),
						   UIApplication::Settings(
							   Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), scale ) );

		std::string xml = R"html(
	<html>
	<head>
		<style>
		html {
		  font-size: 20px;
		}
		body {
		  font-size: 10px;
		}
		#parent {
		  font-size: 1.5rem; /* 1.5 * 20 = 30px */
		}
		.child {
		  font-size: 200%; /* 200% of 30px = 60px */
		}
		.generic {
		  font-size: 0.5em; /* 0.5 * 60px = 30px */
		}
		</style>
	</head>
	<body>
	<div id="parent">
		<div class="child">
			<div class="generic">
				<span id="targetspan">target</span>
			</div>
		</div>
	</div>
	</body>
	</html>
	)html";

		UIWidget* root = app.getUI()->loadLayoutFromString( xml );
		EXPECT_TRUE( root != nullptr );

		UIWidget* targetSpan = root->querySelector( "#targetspan" );
		EXPECT_TRUE( targetSpan != nullptr );

		EXPECT_NEAR( 30u * scale, targetSpan->asType<UITextSpan>()->getFontSize(), 1.f );
	}
}

UTEST( CSSInheritance, ExplicitColorInherit ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Color Inherit Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		body {
			color: #FF0000;
		}
		#child {
			color: inherit;
		}
		</style>
	</head>
<body>
	<div>color set on body<div id="child">should be red via inherit</div></div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* child = root->querySelector( "#child" )->asType<UIRichText>();
	EXPECT_TRUE( child != nullptr );

	EXPECT_TRUE( Color( "#FF0000" ) == child->getFontColor() );
}

UTEST( CSSInheritance, ExplicitFontSizeInherit ) {
	for ( Float scale : { 1.f, 1.5f, 2.f } ) {
		UTEST_PRINT_STEP( String::format( "SCALE %.1f", scale ).c_str() );
		UIApplication app( WindowSettings( 800, 600, "eepp - CSS FontSize Inherit Test",
										   WindowStyle::Default, WindowBackend::Default, 32 ),
						   UIApplication::Settings(
							   Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), scale ) );

		std::string xml = R"html(
<html>
	<head>
		<style>
		body {
			font-size: 16px;
		}
		#parent {
			font-size: 24px;
		}
		#child {
			font-size: inherit;
		}
		</style>
	</head>
<body>
	<div id="parent">parent<div id="child">child with inherit</div></div>
</body>
</html>
    )html";

		UIWidget* root = app.getUI()->loadLayoutFromString( xml );
		EXPECT_TRUE( root != nullptr );

		UIRichText* child = root->querySelector( "#child" )->asType<UIRichText>();
		EXPECT_TRUE( child != nullptr );
		EXPECT_NEAR( 24u * scale, child->getFontSize(), 1.f );
	}
}

UTEST( CSSInheritance, ExplicitFontSizeInheritEm ) {
	for ( Float scale : { 1.f, 1.5f, 2.f } ) {
		UTEST_PRINT_STEP( String::format( "SCALE %.1f", scale ).c_str() );
		UIApplication app( WindowSettings( 800, 600, "eepp - CSS FontSize Inherit Em Test",
										   WindowStyle::Default, WindowBackend::Default, 32 ),
						   UIApplication::Settings(
							   Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), scale ) );

		std::string xml = R"html(
<html>
	<head>
		<style>
		body {
			font-size: 24px;
		}
		#parent {
			font-size: 1.5em;
		}
		#child {
			font-size: inherit;
		}
		</style>
	</head>
<body>
	<div id="parent">parent (1.5em = 36px)<div id="child">inherit should be 36px</div></div>
</body>
</html>
    )html";

		UIWidget* root = app.getUI()->loadLayoutFromString( xml );
		EXPECT_TRUE( root != nullptr );

		UIRichText* child = root->querySelector( "#child" )->asType<UIRichText>();
		EXPECT_TRUE( child != nullptr );
		// 1.5 * 24 = 36px; inherit resolves to parent's computed 36px, not 1.5em
		EXPECT_NEAR( 36u * scale, child->getFontSize(), 1.f );
	}
}

UTEST( CSSInheritance, ExplicitFontFamilyInherit ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS FontFamily Inherit Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		#parent {
			font-family: monospace;
		}
		#child {
			font-family: inherit;
		}
		</style>
	</head>
<body>
	<div id="parent"><div id="child">child with font-family: inherit</div></div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* parent = root->querySelector( "#parent" )->asType<UIRichText>();
	EXPECT_TRUE( parent != nullptr );
	UIRichText* child = root->querySelector( "#child" )->asType<UIRichText>();
	EXPECT_TRUE( child != nullptr );

	if ( parent->getFont() && child->getFont() ) {
		EXPECT_TRUE( parent->getFont() == child->getFont() );
	}
}

UTEST( CSSInheritance, ExplicitBackgroundColorInherit ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS BGColor Inherit Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		body {
			background-color: #00FF00;
		}
		#child {
			background-color: inherit;
		}
		</style>
	</head>
<body>
	<div id="child">child with background-color: inherit</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* child = root->querySelector( "#child" )->asType<UIRichText>();
	EXPECT_TRUE( child != nullptr );

	EXPECT_TRUE( Color( "#00FF00" ) == child->getBackgroundColor() );
}

UTEST( CSSUnits, ExFallback ) {
	StyleSheetLength len( "100ex" );
	Float result = len.asPixels( 0, Sizef::Zero, 96, 16, 16 );
	EXPECT_EQ( Math::round( 100.f * 16.f * 0.5f ), result );
}

UTEST( CSSUnits, ChFallback ) {
	StyleSheetLength len( "100ch" );
	Float result = len.asPixels( 0, Sizef::Zero, 96, 16, 16 );
	EXPECT_EQ( Math::round( 100.f * 16.f * 0.5f ), result );
}

UTEST( CSSUnits, ExChWithFont ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Units Ex/Ch Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	Graphics::Font* font = app.getUI()->getUIThemeManager()->getDefaultFont();
	EXPECT_TRUE( font != nullptr );

	Float elFontSize = 24.f;

	Float resultEx = StyleSheetLength( "1ex" ).asPixels( 0, Sizef::Zero, 96, elFontSize, 16, font );
	Float resultCh = StyleSheetLength( "1ch" ).asPixels( 0, Sizef::Zero, 96, elFontSize, 16, font );
	Float resultEm = StyleSheetLength( "1em" ).asPixels( 0, Sizef::Zero, 96, elFontSize, 16, font );
	Float fallback = Math::round( elFontSize * 0.5f );

	EXPECT_GT( resultEx, 0.f );
	EXPECT_GT( resultCh, 0.f );
	EXPECT_EQ( elFontSize, resultEm );
	EXPECT_LE( resultEx, resultEm );
	EXPECT_LE( resultCh, resultEm );
	EXPECT_NE( fallback, resultEx );
	EXPECT_NE( fallback, resultCh );
}

UTEST( CSSVariables, VariableReferencesSimple ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Var Ref Test 1", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		body {
			--primary: #FF0000;
			--text-color: var(--primary);
			color: var(--text-color);
		}
		</style>
	</head>
<body>
	<div id="testdiv">Test text</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );

	EXPECT_TRUE( Color( "#FF0000" ) == div->getFontColor() );
}

// As in CSS, --primaryColor and --primarycolor are different variables.
UTEST( CSSVariables, NamesAreCaseSensitive ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Var Case Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<html>
	<head>
		<style>
		body {
			--primaryColor: #FF0000;
			--primarycolor: #0000FF;
			--textColor: var(--primaryColor);
			--textcolor: var(--primarycolor);
		}
		#camel { COLOR: var(--primaryColor); }
		#lower { color: var(--primarycolor); }
		#nestedcamel { color: var(--textColor); }
		#nestedlower { color: var(--textcolor); }
		#fallback { color: var(--PrimaryColor, var(--primaryColor)); }
		</style>
	</head>
<body>
	<div id="camel">Text</div>
	<div id="lower">Text</div>
	<div id="nestedcamel">Text</div>
	<div id="nestedlower">Text</div>
	<div id="fallback">Text</div>
	<div id="inline" style="--inlineColor: #00FF00; --inlinecolor: #FF0000; color: var(--inlineColor)">Text</div>
</body>
</html>
    )html" );
	ASSERT_TRUE( root != nullptr );

	const auto fontColor = [root]( const char* selector ) {
		return root->querySelector( selector )->asType<UIRichText>()->getFontColor();
	};
	EXPECT_TRUE( Color( "#FF0000" ) == fontColor( "#camel" ) );
	EXPECT_TRUE( Color( "#0000FF" ) == fontColor( "#lower" ) );
	EXPECT_TRUE( Color( "#FF0000" ) == fontColor( "#nestedcamel" ) );
	EXPECT_TRUE( Color( "#0000FF" ) == fontColor( "#nestedlower" ) );
	EXPECT_TRUE( Color( "#FF0000" ) == fontColor( "#fallback" ) );
	EXPECT_TRUE( Color( "#00FF00" ) == fontColor( "#inline" ) );

	UIStyle* style = root->querySelector( "#camel" )->getUIStyle();
	EXPECT_STDSTREQ( std::string( "#FF0000" ), style->getVariable( "--primaryColor" ).getValue() );
	EXPECT_STDSTREQ( std::string( "#0000FF" ), style->getVariable( "--primarycolor" ).getValue() );
	EXPECT_TRUE( style->getVariable( "--PrimaryColor" ).isEmpty() );

	StyleSheetStyle rule;
	rule.setVariable( StyleSheetVariable( " --primaryColor ", "red" ) );
	EXPECT_STDSTREQ( std::string( "red" ), rule.getVariableByName( "--primaryColor" ).getValue() );
	EXPECT_FALSE( rule.hasVariable( "--primarycolor" ) );
}

UTEST( CSSVariables, StyleSheetPropertyNeedsValueSubstitution ) {
	EXPECT_FALSE( StyleSheetProperty( "width", "42dp" ).needsValueSubstitution() );
	EXPECT_TRUE( StyleSheetProperty( "color", "var(--text)" ).needsValueSubstitution() );
	EXPECT_TRUE( StyleSheetProperty( "color", "light-dark(#000, #fff)" ).needsValueSubstitution() );
	EXPECT_FALSE( StyleSheetProperty( "width", "calc(100% - 2dp)" ).needsValueSubstitution() );
	EXPECT_FALSE(
		StyleSheetProperty( "width", "min(100%, max(20dp, 10vw))" ).needsValueSubstitution() );
	EXPECT_FALSE( StyleSheetProperty( "width", "clamp(10dp, calc(50% - 1dp), 100dp)" )
					  .needsValueSubstitution() );
}

// Elements matching the same rules share resolved values: each must still get its own.
UTEST( CSSVariables, SharedResolutionFollowsEachElementsVariables ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS shared variable resolution", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	scene->setColorSchemePreference( ColorSchemePreference::Light );
	UIWidget* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
			.red { --tone: #FF0000; }
			.blue { --tone: #0000FF; }
			.scheme { --tone: light-dark(#111111, #EEEEEE); }
			.item { background-color: var(--missing, var(--tone)); }
			</style>
			<vbox class="red"><widget id="a" class="item" /><widget id="b" class="item" /></vbox>
			<vbox class="blue"><widget id="c" class="item" /></vbox>
			<vbox class="scheme"><widget id="d" class="item" /></vbox>
			<vbox class="red"><widget id="e" class="item" /></vbox>
		</vbox>
	)xml" );
	scene->flushDirtyStyleAndLayout();
	const auto color = [root]( const char* selector ) {
		return root->querySelector( selector )->getBackgroundColor().toHexString();
	};
	EXPECT_STDSTREQ( "#ff0000", color( "#a" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#b" ) );
	EXPECT_STDSTREQ( "#0000ff", color( "#c" ) );
	EXPECT_STDSTREQ( "#111111", color( "#d" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#e" ) );

	scene->setColorSchemePreference( ColorSchemePreference::Dark );
	scene->flushDirtyStyleAndLayout();
	EXPECT_STDSTREQ( "#eeeeee", color( "#d" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#a" ) );

	root->querySelector( "#a" )->getParent()->asType<UIWidget>()->setClass( "blue" );
	scene->flushDirtyStyleAndLayout();
	EXPECT_STDSTREQ( "#0000ff", color( "#a" ) );
	EXPECT_STDSTREQ( "#0000ff", color( "#b" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#e" ) );
}

UTEST( CSSVariables, NestedVariableChangesReachEveryElement ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS nested variable changes", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	UIWidget* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
			.level { --own: #FF0000; }
			.blue .level { --own: #0000FF; }
			.item { background-color: var(--own); }
			</style>
			<vbox id="first"><vbox class="level"><vbox class="level">
				<widget id="a" class="item" /><widget id="b" style="background-color: var(--own)" />
			</vbox></vbox></vbox>
		</vbox>
	)xml" );
	scene->flushDirtyStyleAndLayout();
	const auto color = [root]( const char* selector ) {
		return root->querySelector( selector )->getBackgroundColor().toHexString();
	};
	EXPECT_STDSTREQ( "#ff0000", color( "#a" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#b" ) );
	root->querySelector( "#first" )->setClass( "blue" );
	scene->flushDirtyStyleAndLayout();
	EXPECT_STDSTREQ( "#0000ff", color( "#a" ) );
	EXPECT_STDSTREQ( "#0000ff", color( "#b" ) );
}

UTEST( CSSVariables, ResolutionStorageIsReentrantAndReusable ) {
	ResolutionStorageTestStyle style;
	style.setStyleSheetVariable( StyleSheetVariable( "--first", "#123456" ) );
	style.setStyleSheetVariable( StyleSheetVariable( "--nested", "#ABCDEF" ) );

	const auto probe = style.probe( StyleSheetProperty( "color", "var(--first)" ),
									StyleSheetProperty( "background-color", "var(--nested)" ) );

	EXPECT_TRUE( nullptr != probe.firstAddress );
	EXPECT_TRUE( nullptr != probe.nestedAddress );
	EXPECT_NE( probe.firstAddress, probe.nestedAddress );
	EXPECT_EQ( probe.firstAddress, probe.reusedAddress );
	EXPECT_STDSTREQ( "#123456", probe.firstValueBeforeNested );
	EXPECT_STDSTREQ( "#123456", probe.firstValueAfterNested );
	EXPECT_STDSTREQ( "#ABCDEF", probe.nestedValue );
}

// A var() fallback applies when the variable is undefined: another var(), a nested chain or a
// literal. The fallback's own var() also appears on its own in the value, and resolving that copy
// must not break the enclosing var().
UTEST( CSSVariables, FallbacksResolveNestedVariablesAndLiterals ) {
	ResolutionStorageTestStyle style;
	style.setStyleSheetVariable( StyleSheetVariable( "--primary", "#123456" ) );
	style.setStyleSheetVariable( StyleSheetVariable( "--alt", "#ABCDEF" ) );

	const auto resolve = [&style]( const char* name, const char* value ) {
		return style.resolve( StyleSheetProperty( name, value ) );
	};

	EXPECT_STDSTREQ( "#123456", resolve( "color", "var(--missing, var(--primary))" ) );
	EXPECT_STDSTREQ( "#102030", resolve( "color", "var(--missing, #102030)" ) );
	EXPECT_STDSTREQ( "#ABCDEF", resolve( "color", "var(--alt, #102030)" ) );
	EXPECT_STDSTREQ( "#102030",
					 resolve( "color", "var(--missing, var(--also-missing, #102030))" ) );
	EXPECT_STDSTREQ(
		"linear-gradient( to right, #123456, #123456 )",
		resolve( "foreground-image",
				 "linear-gradient( to right, var(--primary), var(--missing, var(--primary)) )" ) );
	EXPECT_STDSTREQ(
		"linear-gradient( to right, #123456, #ABCDEF )",
		resolve( "foreground-image",
				 "linear-gradient( to right, var(--primary), var(--alt, var(--primary)) )" ) );
}

UTEST( CSSVariables, FallbacksResolveInStyleSheets ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - var fallback test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				:root { --fb-primary: #123456; }
				#fb_widget {
					foreground-image: linear-gradient( to right, var(--fb-primary), var(--fb-missing, var(--fb-primary)) );
				}
			</style>
			<Widget id="fb_widget" layout_width="20dp" layout_height="20dp" />
		</vbox>
	)xml" );
	auto* widget = ui->find<UIWidget>( "fb_widget" );
	ASSERT_TRUE( widget != nullptr );
	EXPECT_STDSTREQ( "linear-gradient( to right, #123456, #123456 )",
					 widget->getPropertyString( "foreground-image" ) );
	// Reading an image property must not create the drawable it reads.
	EXPECT_STDSTREQ( "none", widget->getPropertyString( "background-image" ) );
	EXPECT_FALSE( widget->hasBackground() );
}

// A variable can hold several layers of a layered property: substitution comes before the value is
// split into layers, as in CSS.
UTEST( CSSVariables, VariableHoldsSeveralLayers ) {
	ResolutionStorageTestStyle style;
	style.setStyleSheetVariable( StyleSheetVariable( "--line", "#123456" ) );
	style.setStyleSheetVariable( StyleSheetVariable(
		"--layers", "rectangle(solid, var(--line)), linear-gradient(#000, #fff)" ) );
	style.setStyleSheetVariable( StyleSheetVariable( "--positions", "1dp, right 2dp" ) );

	const StyleSheetProperty layers( "background-image", "var(--layers), circle(solid, red)" );
	auto resolution = style.resolveForTest( layers );
	const StyleSheetProperty* resolved = resolution.get();
	ASSERT_EQ( (size_t)3, resolved->getPropertyIndexCount() );
	EXPECT_STDSTREQ( "rectangle(solid, #123456)", resolved->getPropertyIndex( 0 ).getValue() );
	EXPECT_STDSTREQ( "linear-gradient(#000, #fff)", resolved->getPropertyIndex( 1 ).getValue() );
	EXPECT_STDSTREQ( "circle(solid, red)", resolved->getPropertyIndex( 2 ).getValue() );
	EXPECT_EQ( (Uint32)2, resolved->getPropertyIndex( 2 ).getIndex() );

	// A fallback runs to the end of var(), commas included: here two layers.
	auto fallback = style.resolveForTest( StyleSheetProperty(
		"background-image",
		"var(--missing, rectangle(solid, red), rectangle(solid, blue)), circle(solid, green)" ) );
	ASSERT_EQ( (size_t)3, fallback.get()->getPropertyIndexCount() );
	EXPECT_STDSTREQ( "rectangle(solid, red)", fallback.get()->getPropertyIndex( 0 ).getValue() );
	EXPECT_STDSTREQ( "rectangle(solid, blue)", fallback.get()->getPropertyIndex( 1 ).getValue() );
	EXPECT_STDSTREQ( "circle(solid, green)", fallback.get()->getPropertyIndex( 2 ).getValue() );
	// A fallback that is another var() offers that one's value, then its fallback.
	auto nested = style.resolveForTest(
		StyleSheetProperty( "background-position-x", "var(--missing, var(--positions))" ) );
	ASSERT_EQ( (size_t)2, nested.get()->getPropertyIndexCount() );
	EXPECT_STDSTREQ( "1dp", nested.get()->getPropertyIndex( 0 ).getValue() );
	auto nestedFallback = style.resolveForTest(
		StyleSheetProperty( "background-position-x", "var(--missing, var(--absent, 3dp, 4dp))" ) );
	ASSERT_EQ( (size_t)2, nestedFallback.get()->getPropertyIndexCount() );
	EXPECT_STDSTREQ( "4dp", nestedFallback.get()->getPropertyIndex( 1 ).getValue() );
	// A quoted fallback is given without its quotes, its escapes resolved.
	auto quoted =
		style.resolveForTest( StyleSheetProperty( "text", R"(var(--missing, "Say \"hi\""))" ) );
	EXPECT_STDSTREQ( R"(Say "hi")", quoted.get()->getValue() );
	auto plainQuoted =
		style.resolveForTest( StyleSheetProperty( "text", "var(--missing, 'plain')" ) );
	EXPECT_STDSTREQ( "plain", plainQuoted.get()->getValue() );
	// A parenthesis inside quotes does not end the function.
	auto parenthesis =
		style.resolveForTest( StyleSheetProperty( "text", R"(var(--missing, "A)B"))" ) );
	EXPECT_STDSTREQ( "A)B", parenthesis.get()->getValue() );
	auto quotedUrl = style.resolveForTest(
		StyleSheetProperty( "background-image", R"(var(--missing, url("a)b.png")))" ) );
	EXPECT_STDSTREQ( R"(url("a)b.png"))", quotedUrl.get()->getValue() );

	auto positions =
		style.resolveForTest( StyleSheetProperty( "background-position-x", "var(--positions)" ) );
	ASSERT_EQ( (size_t)2, positions.get()->getPropertyIndexCount() );
	EXPECT_STDSTREQ( "right 2dp", positions.get()->getPropertyIndex( 1 ).getValue() );
}

UTEST( CSSVariables, VariableHoldsSeveralLayersInStyleSheets ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - var layers test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				:root {
					--vl-line: #123456;
					--vl-layers: rectangle(solid, var(--vl-line)),
						linear-gradient(#000000, #ffffff);
					--vl-layers-on: rectangle(solid, #abcdef), linear-gradient(#ffffff, #000000);
					--vl-x: right 1dp, 0;
				}
				#vl_widget {
					background-image: var(--vl-layers);
					background-position-x: var(--vl-x);
					background-size: 1dp 100%, 100% 100%;
				}
				#vl_widget.on {
					background-image: var(--vl-layers-on);
				}
			</style>
			<Widget id="vl_widget" layout_width="20dp" layout_height="20dp" />
		</vbox>
	)xml" );
	auto* widget = ui->find<UIWidget>( "vl_widget" );
	ASSERT_TRUE( widget != nullptr );
	const PropertyDefinition* image =
		StyleSheetSpecification::instance()->getProperty( "background-image" );
	const auto layer = [widget, image]( Uint32 index ) {
		return widget->getPropertyString( image, index );
	};
	ASSERT_TRUE( widget->hasBackground() );
	ASSERT_TRUE( widget->getBackground()->layerExists( 1 ) );
	EXPECT_FALSE( widget->getBackground()->layerExists( 2 ) );
	EXPECT_STDSTREQ( "rectangle(solid, #123456)", layer( 0 ) );
	EXPECT_STDSTREQ( "linear-gradient(#000000, #ffffff)", layer( 1 ) );
	EXPECT_STDSTREQ( "right 1dp", widget->getBackground()->getLayer( 0 )->getPositionX() );
	EXPECT_STDSTREQ( "0", widget->getBackground()->getLayer( 1 )->getPositionX() );

	widget->addClass( "on" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "rectangle(solid, #abcdef)", layer( 0 ) );
	EXPECT_STDSTREQ( "linear-gradient(#ffffff, #000000)", layer( 1 ) );

	widget->removeClass( "on" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "rectangle(solid, #123456)", layer( 0 ) );
}

// color-mix() mixes colors held in variables, as eefm derives its inactive pane from the theme.
UTEST( CSSVariables, ColorMixResolvesVariables ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - color-mix test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				:root { --cm-back: #232629; --cm-dim: 10%; }
				#cm_widget {
					background-color: var(--cm-missing, color-mix(in srgb, var(--cm-back), black var(--cm-dim)));
				}
			</style>
			<Widget id="cm_widget" layout_width="20dp" layout_height="20dp" />
		</vbox>
	)xml" );
	auto* widget = ui->find<UIWidget>( "cm_widget" );
	ASSERT_TRUE( widget != nullptr );
	EXPECT_EQ( Color( 0x20, 0x22, 0x25, 255 ).getValue(), widget->getBackgroundColor().getValue() );
}

// Shorthands split their value into longhands before var() is resolved, so a function argument
// that holds a delimiter, such as a var() fallback, must stay one value.
UTEST( CSSVariables, ShorthandsKeepFunctionArgumentsTogether ) {
	const auto expand = []( const char* shorthand, const char* value ) {
		std::vector<std::string> values;
		for ( const auto& property :
			  StyleSheetSpecification::instance()->getShorthand( shorthand )->parse( value ) )
			values.emplace_back( property.getValue() );
		return values;
	};
	const std::string fallback = "var(--missing, var(--radius))";

	auto radius = expand( "border-radius", "var(--missing, var(--radius))" );
	ASSERT_EQ( 4u, radius.size() );
	for ( const auto& value : radius )
		EXPECT_STDSTREQ( fallback, value );

	auto ellipse = expand( "border-radius", "calc(4dp / 2) 2dp / 3dp" );
	ASSERT_EQ( 4u, ellipse.size() );
	EXPECT_STDSTREQ( "calc(4dp / 2) 3dp", ellipse[0] );
	EXPECT_STDSTREQ( "2dp 3dp", ellipse[1] );

	auto padding = expand( "padding", "var(--missing, 3dp) 5dp" );
	ASSERT_EQ( 4u, padding.size() );
	EXPECT_STDSTREQ( "var(--missing, 3dp)", padding[0] );
	EXPECT_STDSTREQ( "5dp", padding[1] );
	EXPECT_STDSTREQ( "var(--missing, 3dp)", padding[2] );
	EXPECT_STDSTREQ( "5dp", padding[3] );

	auto borderColor = expand( "border-color", "var(--missing, #fff) red" );
	ASSERT_EQ( 4u, borderColor.size() );
	EXPECT_STDSTREQ( "var(--missing, #fff)", borderColor[0] );
	EXPECT_STDSTREQ( "red", borderColor[1] );
}

UTEST( CSSVariables, StyleSheetPropertyReusesVariableCacheStorage ) {
	StyleSheetProperty property( "color", "var(--a-variable-name-long-enough-to-allocate)" );
	auto firstCache = property.getVarCache();
	ASSERT_EQ( 1u, firstCache.size() );
	const auto* cacheAddress = &*firstCache.begin();
	const auto* variableStorage = firstCache.begin()->variableList.data();

	property.setValue( "#123456" );
	EXPECT_TRUE( property.getVarCache().empty() );

	property.setValue( "var(--a-variable-name-long-enough-to-allocate)" );
	auto reusedCache = property.getVarCache();
	ASSERT_EQ( 1u, reusedCache.size() );
	EXPECT_EQ( cacheAddress, &*reusedCache.begin() );
	EXPECT_EQ( variableStorage, reusedCache.begin()->variableList.data() );
}

UTEST( CSSVariables, StyleAttributeVarOnRichTextAndTextSpan ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Style Attribute Var Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<!doctype html>
<html>
	<head>
		<style>
		:root{--astro-code-background:#1a1714;--astro-code-foreground:#F0EEEC;--astro-code-token-keyword:#F59E0B;--astro-code-token-function:#FDE68A}*,*:before,*:after{margin:0;padding:0;box-sizing:border-box}
		body{background:var(--astro-code-background);color:var(--astro-code-foreground)}
		</style>
	</head>
<body>
	<pre id="code" style="background-color: var(--astro-code-background); color: var(--astro-code-foreground);">
		<code><span class="line"><span id="keyword" style="color:var(--astro-code-token-keyword)">async</span><span id="function" style="color:var(--astro-code-token-function)"> loadDashboard</span><span id="foreground" style="color:var(--astro-code-foreground)">()</span></span></code>
	</pre>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( Tools::HTMLFormatter::HTMLtoXML( xml ) );
	EXPECT_TRUE( root != nullptr );

	UIRichText* code = root->querySelector( "#code" )->asType<UIRichText>();
	EXPECT_TRUE( code != nullptr );

	UITextSpan* keyword = root->querySelector( "#keyword" )->asType<UITextSpan>();
	EXPECT_TRUE( keyword != nullptr );
	UITextSpan* function = root->querySelector( "#function" )->asType<UITextSpan>();
	EXPECT_TRUE( function != nullptr );
	UITextSpan* foreground = root->querySelector( "#foreground" )->asType<UITextSpan>();
	EXPECT_TRUE( foreground != nullptr );
	UIRichText* body = root->querySelector( "body" )->asType<UIRichText>();
	EXPECT_TRUE( body != nullptr );
	UIRichText* html = root->querySelector( "html" )->asType<UIRichText>();
	EXPECT_TRUE( html != nullptr );

	EXPECT_TRUE( Color( "#1a1714" ) == html->getBackgroundColor() );
	EXPECT_TRUE( Color( "#F0EEEC" ) == body->getFontColor() );
	EXPECT_TRUE( Color( "#1a1714" ) == code->getBackgroundColor() );
	EXPECT_TRUE( Color( "#F0EEEC" ) == code->getFontColor() );
	EXPECT_TRUE( Color( "#F59E0B" ) == keyword->getFontColor() );
	EXPECT_TRUE( Color( "#FDE68A" ) == function->getFontColor() );
	EXPECT_TRUE( Color( "#F0EEEC" ) == foreground->getFontColor() );
}

UTEST( CSSVariables, StyleAttributeDeclaresAndInheritsCustomProperty ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Inline Custom Property Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<body>
		<div id="parent" style="--inline-color: #13579B; color: var(--inline-color);">
			<span id="child" style="color: var(--inline-color)">Child</span>
		</div>
	</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* parent = root->querySelector( "#parent" )->asType<UIRichText>();
	EXPECT_TRUE( parent != nullptr );

	UITextSpan* child = root->querySelector( "#child" )->asType<UITextSpan>();
	EXPECT_TRUE( child != nullptr );

	EXPECT_TRUE( Color( "#13579B" ) == parent->getFontColor() );
	EXPECT_TRUE( Color( "#13579B" ) == child->getFontColor() );
}

UTEST( CSSVariables, InheritedPropertyResolvesVarFromParent ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Inherited Var Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<html>
	<head>
		<style>
			:root { --inherited-color: #0EA5E9; }
			#parent { color: var(--inherited-color); }
			#explicit { color: inherit; }
		</style>
	</head>
	<body>
		<div id="parent">
			<span id="implicit">Implicit</span>
			<span id="explicit">Explicit</span>
			<div id="middle"><span id="deep">Deep</span></div>
		</div>
	</body>
</html>
    )html" );
	EXPECT_TRUE( root != nullptr );

	UITextSpan* implicit = root->querySelector( "#implicit" )->asType<UITextSpan>();
	EXPECT_TRUE( implicit != nullptr );
	UITextSpan* explicitInherit = root->querySelector( "#explicit" )->asType<UITextSpan>();
	EXPECT_TRUE( explicitInherit != nullptr );
	UIRichText* middle = root->querySelector( "#middle" )->asType<UIRichText>();
	EXPECT_TRUE( middle != nullptr );
	UITextSpan* deep = root->querySelector( "#deep" )->asType<UITextSpan>();
	EXPECT_TRUE( deep != nullptr );

	EXPECT_TRUE( Color( "#0EA5E9" ) == implicit->getFontColor() );
	EXPECT_TRUE( Color( "#0EA5E9" ) == explicitInherit->getFontColor() );
	EXPECT_TRUE( Color( "#0EA5E9" ) == middle->getFontColor() );
	EXPECT_TRUE( Color( "#0EA5E9" ) == deep->getFontColor() );
}

UTEST( CSSVariables, ParentStateChildOpacityReverts ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Parent State Child Opacity Test",
						WindowStyle::Default, WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		#parent > #child {
			opacity: 0;
		}
		#parent:selected > #child {
			opacity: 1;
		}
	</style>
	<div id="parent">
		<div id="child"></div>
	</div>
</vbox>
    )html" );
	EXPECT_TRUE( root != nullptr );

	UIWidget* parent = root->querySelector( "#parent" );
	EXPECT_TRUE( parent != nullptr );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );

	EXPECT_EQ( child->getAlpha(), 0.f );
	parent->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 255.f );
	parent->popState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 0.f );
}

UTEST( CSSVariables, NativeFallbackSurvivesMultipleStates ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Native Fallback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		#child:selected { opacity: 0.5; }
		#child:pressed { opacity: 0.25; }
	</style>
	<div id="child"></div>
</vbox>
	)html" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );
	EXPECT_EQ( child->getAlpha(), 255.f );
	for ( int cycle = 0; cycle < 32; ++cycle ) {
		child->pushState( UIState::StateSelected );
		EXPECT_EQ( child->getAlpha(), 127.5f );
		child->pushState( UIState::StatePressed );
		EXPECT_EQ( child->getAlpha(), 63.75f );
		child->popState( UIState::StatePressed );
		EXPECT_EQ( child->getAlpha(), 127.5f );
		child->popState( UIState::StateSelected );
		EXPECT_EQ( child->getAlpha(), 255.f );
		EXPECT_FALSE( child->getUIStyle()->hasLocalProperty( PropertyId::Opacity ) );
	}
}

UTEST( CSSVariables, NativeFallbackFirstAppearsOutsideNormalState ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Late Native Fallback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		#child:selected { opacity: 0.5; }
		#child:pressed { background-color: blue; }
	</style>
	<div id="child"></div>
</vbox>
	)html" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );
	const Color nativeBackground = child->getBackgroundColor();
	child->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	child->pushState( UIState::StatePressed );
	EXPECT_TRUE( child->getBackgroundColor() == Color::Blue );
	child->popState( UIState::StatePressed );
	EXPECT_TRUE( child->getBackgroundColor() == nativeBackground );
	child->popState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 255.f );
}

UTEST( CSSVariables, InlineLowerWinnerSurvivesStateRollback ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Inline State Rollback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>#child:selected { opacity: 0.5 !important; }</style>
	<div id="child" style="opacity: 0.75;"></div>
</vbox>
	)html" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );
	EXPECT_EQ( child->getAlpha(), 191.25f );
	child->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	child->popState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 191.25f );
	EXPECT_TRUE( child->getUIStyle()->hasLocalProperty( PropertyId::Opacity ) );
}

UTEST( CSSVariables, VariableLowerWinnerUpdatesWhileOverridden ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Variable State Rollback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		:root { --base-opacity: 0.75; }
		#child { opacity: var(--base-opacity); }
		#child:selected { opacity: 0.5; }
	</style>
	<div id="child"></div>
</vbox>
	)html" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );
	EXPECT_EQ( child->getAlpha(), 191.25f );
	child->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	app.getUI()->combineStyleSheet( ":root { --base-opacity: 0.25; }" );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	child->popState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 63.75f );
}

UTEST( CSSVariables, LightDarkLowerWinnerUpdatesWhileOverridden ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Light Dark State Rollback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* sceneNode = app.getUI();
	sceneNode->setColorSchemePreference( ColorSchemePreference::Light );
	UIWidget* root = sceneNode->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		#child { opacity: light-dark(0.75, 0.25); }
		#child:selected { opacity: 0.5; }
	</style>
	<div id="child"></div>
</vbox>
	)html" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );
	EXPECT_EQ( child->getAlpha(), 191.25f );
	child->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	sceneNode->setColorSchemePreference( ColorSchemePreference::Dark );
	child->popState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 63.75f );
}

UTEST( CSSVariables, ColorSchemeSwitchKeepsLayoutOwnedChildGeometry ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Color Scheme Splitter Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* sceneNode = app.getUI();
	sceneNode->setColorSchemePreference( ColorSchemePreference::Dark );
	// The splitter assigns its panes' sizes; their literal lw="0" lh="0" must not be re-applied
	// by the forced style reload of a color scheme switch.
	UIWidget* root = sceneNode->loadLayoutFromString( R"html(
<Splitter id="splitter" lw="mp" lh="mp" orientation="horizontal" splitter-partition="200dp">
	<style>
		@media (prefers-color-scheme: light) { #first { background-color: white; } }
	</style>
	<vbox id="first" lw="0" lh="0" />
	<vbox id="last" lw="0" lh="0" />
</Splitter>
	)html" );
	UIWidget* first = root->querySelector( "#first" );
	UIWidget* last = root->querySelector( "#last" );
	ASSERT_TRUE( first != nullptr && last != nullptr );
	sceneNode->update( Time::Zero );
	const Sizef firstSize = first->getPixelsSize();
	const Sizef lastSize = last->getPixelsSize();
	EXPECT_GT( firstSize.getWidth(), 0.f );
	EXPECT_GT( firstSize.getHeight(), 0.f );
	EXPECT_GT( lastSize.getWidth(), 0.f );

	sceneNode->setColorSchemePreference( ColorSchemePreference::Light );
	sceneNode->update( Time::Zero );
	EXPECT_TRUE( first->getBackgroundColor() == Color::White );
	EXPECT_TRUE( first->getPixelsSize() == firstSize );
	EXPECT_TRUE( last->getPixelsSize() == lastSize );
}

UTEST( CSSVariables, StylesheetReloadUsesNewLowerWinner ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Reload State Rollback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* sceneNode = app.getUI();
	sceneNode->setStyleSheet( R"css(
		#child { opacity: 0.75; }
		#child:selected { opacity: 0.5; }
	)css" );
	UIWidget* child = UIWidget::New();
	child->setId( "child" );
	child->setParent( sceneNode->getRoot() );
	sceneNode->update( Time::Zero );
	EXPECT_EQ( child->getAlpha(), 191.25f );
	child->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	sceneNode->setStyleSheet( R"css(
		#child { opacity: 0.25; }
		#child:selected { opacity: 0.5; }
	)css" );
	sceneNode->update( Time::Zero );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	child->popState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 63.75f );
}

UTEST( CSSVariables, NativeFallbackSurvivesLowerRuleReloads ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Reload Native Fallback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* sceneNode = app.getUI();
	sceneNode->setStyleSheet( "#child:selected { opacity: 0.5; }" );
	UIWidget* child = UIWidget::New();
	child->setId( "child" );
	child->setParent( sceneNode->getRoot() );
	sceneNode->update( Time::Zero );
	child->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	sceneNode->setStyleSheet( "#child { opacity: 0.25; } #child:selected { opacity: 0.5; }" );
	sceneNode->update( Time::Zero );
	sceneNode->setStyleSheet( "#child:selected { opacity: 0.5; }" );
	sceneNode->update( Time::Zero );
	child->popState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 255.f );
}

UTEST( CSSVariables, InheritedFallbackUsesCurrentParentValue ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Inherited Fallback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<html>
	<head><style>
		#parent { color: white; }
		#child:selected { color: red; }
	</style></head>
	<body><div id="parent"><span id="child">Text</span></div></body>
</html>
	)html" );
	UIWidget* parent = root->querySelector( "#parent" );
	UITextSpan* child = root->querySelector( "#child" )->asType<UITextSpan>();
	EXPECT_TRUE( parent != nullptr );
	EXPECT_TRUE( child != nullptr );
	EXPECT_TRUE( child->getFontColor() == Color::White );
	child->pushState( UIState::StateSelected );
	EXPECT_TRUE( child->getFontColor() == Color::Red );
	parent->setStyleSheetInlineProperty( "color", "#00ff00" );
	parent->reloadStyle( true, false, true, true );
	child->popState( UIState::StateSelected );
	EXPECT_TRUE( child->getFontColor() == Color( "#00ff00" ) );
}

UTEST( CSSVariables, InheritedFallbackRestoresWhenSourceDisappears ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Inherited Source Removal Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* sceneNode = app.getUI();
	sceneNode->setStyleSheet( "#parent { color: white; } #child:selected { color: red; }" );
	UIWidget* root = sceneNode->loadLayoutFromString(
		"<html><body><div id=\"parent\"><span id=\"child\">Text</span></div></body></html>" );
	UITextSpan* child = root->querySelector( "#child" )->asType<UITextSpan>();
	EXPECT_TRUE( child != nullptr );
	EXPECT_TRUE( child->getFontColor() == Color::White );
	child->pushState( UIState::StateSelected );
	EXPECT_TRUE( child->getFontColor() == Color::Red );
	sceneNode->setStyleSheet( "#child:selected { color: red; }" );
	sceneNode->update( Time::Zero );
	child->popState( UIState::StateSelected );
	EXPECT_TRUE( child->getFontColor() == Color::White );
}

// Widgets with values of their own, under stylesheets that declare random properties and are then
// replaced: a property no longer declared goes back to the widget's own value, whichever others
// were saved with it, and in whatever order they return.
UTEST( UIStyle, OwnValuesReturnWhenRandomRulesAreReplaced ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Own Values Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* sceneNode = app.getUI();
	struct Declared {
		const char* name;
		std::vector<std::string> values;
	};
	const std::vector<std::string> lengths{ "0dp", "3dp", "7.5dp", "120dp", "4px" };
	const std::vector<std::string> colors{ "#ff0000", "#00ff0080", "#12345678", "#ffffff" };
	// Without tint: the opacity of an image is the alpha of its color, so each changes the other.
	const std::vector<Declared> properties{
		{ "padding-left", lengths },
		{ "padding-top", lengths },
		{ "padding-right", lengths },
		{ "padding-bottom", lengths },
		{ "margin-left", lengths },
		{ "margin-top", lengths },
		{ "margin-right", lengths },
		{ "margin-bottom", lengths },
		{ "min-width", { "10dp", "33dp", "250dp" } },
		{ "min-height", { "12dp", "44dp" } },
		{ "background-color", colors },
		{ "color", colors },
		{ "opacity", { "0.25", "0.5", "1" } },
		{ "text-transform", { "none", "uppercase", "lowercase" } },
		{ "tooltip",
		  { "short", "a much longer tooltip, which does not fit in a small string at all",
			"with !important" } },
	};
	std::mt19937 random( 20261230 );
	const auto pick = [&random]( const std::vector<std::string>& values ) {
		return values[random() % values.size()];
	};
	std::vector<UIPushButton*> buttons;
	std::vector<std::vector<std::string>> own;
	const auto read = [&]( UIWidget* widget, const Declared& property ) {
		return widget->getPropertyString(
			StyleSheetSpecification::instance()->getProperty( std::string( property.name ) ) );
	};
	for ( int i = 0; i < 6; ++i ) {
		auto* button = UIPushButton::New();
		button->setParent( sceneNode->getRoot() );
		button->setId( "own" + String::toString( i ) );
		// Some keep the initial values.
		for ( const auto& property : properties ) {
			if ( i > 0 && random() % 3 )
				button->applyProperty(
					StyleSheetProperty( StyleSheetSpecification::instance()->getProperty(
											std::string( property.name ) ),
										property.name == std::string( "tooltip" )
											? "\"" + pick( property.values ) + "\""
											: pick( property.values ) ) );
		}
		buttons.push_back( button );
		own.emplace_back();
		for ( const auto& property : properties )
			own.back().push_back( read( button, property ) );
	}
	for ( int round = 0; round < 60; ++round ) {
		std::string css;
		std::vector<std::vector<bool>> declared( buttons.size() );
		for ( size_t i = 0; i < buttons.size(); ++i ) {
			// Every few rounds no rule is left.
			const Uint32 share = round % 5 == 4 ? 0 : random() % 4;
			css += "#own" + String::toString( static_cast<Uint32>( i ) ) + " { ";
			for ( const auto& property : properties ) {
				declared[i].push_back( random() % 3 < share );
				if ( declared[i].back() )
					css += std::string( property.name ) + ": " +
						   ( property.name == std::string( "tooltip" )
								 ? "\"" + pick( property.values ) + "\""
								 : pick( property.values ) ) +
						   "; ";
			}
			css += "} ";
		}
		sceneNode->setStyleSheet( css );
		sceneNode->flushDirtyStyleAndLayout();
		for ( size_t i = 0; i < buttons.size(); ++i ) {
			for ( size_t p = 0; p < properties.size(); ++p ) {
				if ( !declared[i][p] )
					ASSERT_STDSTREQ( own[i][p], read( buttons[i], properties[p] ) );
			}
		}
	}
}

UTEST( CSSVariables, VolatileNativeFallbackRestores ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Volatile Fallback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>#parent:selected > #child { opacity: 0.5; }</style>
	<div id="parent"><div id="child"></div></div>
</vbox>
	)html" );
	UIWidget* parent = root->querySelector( "#parent" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( parent != nullptr );
	EXPECT_TRUE( child != nullptr );
	EXPECT_EQ( child->getAlpha(), 255.f );
	parent->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	parent->popState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 255.f );
}

UTEST( CSSVariables, SiblingStateNativeFallbackRestores ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Sibling Fallback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>#source:selected + #child { opacity: 0.5; }</style>
	<div id="source"></div><div id="child"></div>
</vbox>
	)html" );
	UIWidget* source = root->querySelector( "#source" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( source != nullptr );
	EXPECT_TRUE( child != nullptr );
	EXPECT_EQ( child->getAlpha(), 255.f );
	source->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	source->popState( UIState::StateSelected );
	EXPECT_EQ( child->getAlpha(), 255.f );
}

UTEST( CSSVariables, IndexedNativeFallbackRestoresEachLayer ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Indexed Fallback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>#child:selected { background-tint: red, blue; }</style>
	<div id="child"></div>
</vbox>
	)html" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );
	child->setBackgroundTint( Color( "#112233" ), 0 );
	child->setBackgroundTint( Color( "#445566" ), 1 );
	EXPECT_STDSTREQ( "#112233", child->getBackgroundTint( 0 ).toHexString() );
	EXPECT_STDSTREQ( "#445566", child->getBackgroundTint( 1 ).toHexString() );
	for ( int cycle = 0; cycle < 8; ++cycle ) {
		child->pushState( UIState::StateSelected );
		EXPECT_TRUE( child->getBackgroundTint( 0 ) == Color::Red );
		EXPECT_TRUE( child->getBackgroundTint( 1 ) == Color::Blue );
		child->popState( UIState::StateSelected );
		EXPECT_TRUE( child->getBackgroundTint( 0 ) == Color( "#112233" ) );
		const std::string secondTint = child->getBackgroundTint( 1 ).toHexString();
		EXPECT_STDSTREQ( Color( "#445566" ).toHexString(), secondTint );
		EXPECT_FALSE( child->getUIStyle()->hasLocalProperty( PropertyId::BackgroundTint ) );
	}
}

UTEST( CSSVariables, IndexedFallbackRestoresLayerWhileAnotherStateRemains ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Indexed State Rollback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		#child:selected { background-tint: red, blue; }
		#child:pressed { background-tint: green; }
	</style>
	<div id="child"></div>
</vbox>
	)html" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );
	const Color originalTint( "#445566" );
	child->setBackgroundTint( originalTint, 1 );
	child->pushState( UIState::StateSelected );
	EXPECT_TRUE( child->getBackgroundTint( 1 ) == Color::Blue );
	child->pushState( UIState::StatePressed );
	child->popState( UIState::StateSelected );
	EXPECT_TRUE( child->getBackgroundTint( 0 ) == Color::Green );
	EXPECT_TRUE( child->getBackgroundTint( 1 ) == originalTint );
	child->popState( UIState::StatePressed );
	EXPECT_TRUE( child->getBackgroundTint( 1 ) == originalTint );
}

UTEST( CSSVariables, IndexedFallbackRestoresUncoveredLayer ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Partial Indexed Fallback Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		#child { background-tint: #112233; }
		#child:selected { background-tint: red, blue; }
	</style>
	<div id="child"></div>
</vbox>
	)html" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );
	child->setBackgroundTint( Color( "#445566" ), 1 );
	child->pushState( UIState::StateSelected );
	EXPECT_TRUE( child->getBackgroundTint( 0 ) == Color::Red );
	EXPECT_TRUE( child->getBackgroundTint( 1 ) == Color::Blue );
	child->popState( UIState::StateSelected );
	EXPECT_TRUE( child->getBackgroundTint( 0 ) == Color( "#112233" ) );
	EXPECT_TRUE( child->getBackgroundTint( 1 ) == Color( "#445566" ) );
}

UTEST( CSSVariables, HTMLTableIndexedPropertyGetterForwardsIndex ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Table Indexed Getter Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<html><body><table id="table"><tr><td id="cell">Text</td></tr></table></body></html>
	)html" );
	const PropertyDefinition* tint =
		StyleSheetSpecification::instance()->getProperty( PropertyId::BackgroundTint );
	for ( const char* selector : { "#table", "#cell" } ) {
		UIWidget* widget = root->querySelector( selector );
		EXPECT_TRUE( widget != nullptr );
		widget->setBackgroundTint( Color( "#112233" ), 0 );
		widget->setBackgroundTint( Color( "#445566" ), 1 );
		EXPECT_STDSTREQ( "#445566", widget->getPropertyString( tint, 1 ) );
	}
}

UTEST( CSSVariables, NativeFallbackTransitionsInBothDirections ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Native Fallback Transition Test",
						WindowStyle::Default, WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* sceneNode = app.getUI();
	UIWidget* root = sceneNode->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		#child { transition: opacity 0.1s; }
		#child:selected { opacity: 0.5; }
	</style>
	<div id="child"></div>
</vbox>
	)html" );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );
	const PropertyDefinition* opacity =
		StyleSheetSpecification::instance()->getProperty( PropertyId::Opacity );
	child->pushState( UIState::StateSelected );
	EXPECT_EQ( child->getActionsByTag( opacity->getId() ).size(), 1UL );
	sceneNode->update( Seconds( 0.2f ) );
	EXPECT_EQ( child->getAlpha(), 127.5f );
	child->popState( UIState::StateSelected );
	EXPECT_EQ( child->getActionsByTag( opacity->getId() ).size(), 1UL );
	sceneNode->update( Seconds( 0.2f ) );
	EXPECT_EQ( child->getAlpha(), 255.f );
}

UTEST( CSSVariables, ParentStateChildOpacityTransitionReverts ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Parent State Child Opacity Transition Test",
						WindowStyle::Default, WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UISceneNode* sceneNode = app.getUI();
	UIWidget* root = sceneNode->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		#parent > #child {
			opacity: 0;
			transition: all 0.15s;
		}
		#parent:selected > #child {
			opacity: 1;
		}
	</style>
	<div id="parent">
		<div id="child"></div>
	</div>
</vbox>
    )html" );
	EXPECT_TRUE( root != nullptr );

	UIWidget* parent = root->querySelector( "#parent" );
	EXPECT_TRUE( parent != nullptr );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );

	EXPECT_EQ( child->getAlpha(), 0.f );
	parent->pushState( UIState::StateSelected );
	sceneNode->update( Seconds( 0.2f ) );
	EXPECT_EQ( child->getAlpha(), 255.f );
	parent->popState( UIState::StateSelected );
	sceneNode->update( Seconds( 0.2f ) );
	EXPECT_EQ( child->getAlpha(), 0.f );
}

UTEST( CSSVariables, ParentHoverChildOpacityReverts ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Parent Hover Child Opacity Test",
						WindowStyle::Default, WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UISceneNode* sceneNode = app.getUI();
	UIWidget* root = sceneNode->loadLayoutFromString( R"html(
<vbox id="root">
	<style>
		#parent {
			width: 100dp;
			height: 40dp;
		}
		#child {
			width: 20dp;
			height: 20dp;
		}
		#parent > #child {
			opacity: 0;
			transition: all 0.15s;
		}
		#parent:hover > #child {
			opacity: 1;
		}
	</style>
	<div id="parent">
		<div id="child"></div>
	</div>
</vbox>
    )html" );
	EXPECT_TRUE( root != nullptr );

	UIWidget* parent = root->querySelector( "#parent" );
	EXPECT_TRUE( parent != nullptr );
	UIWidget* child = root->querySelector( "#child" );
	EXPECT_TRUE( child != nullptr );

	sceneNode->update( Time::Zero );
	EXPECT_EQ( child->getAlpha(), 0.f );

	Vector2f hoverPos = parent->convertToWorldSpace( { 1.f, 1.f } );
	EXPECT_EQ( sceneNode->overFind( hoverPos ), child );
	sceneNode->getEventDispatcher()->getInput()->setMousePos( hoverPos.asInt() );
	sceneNode->update( Time::Zero );
	sceneNode->update( Seconds( 0.2f ) );
	EXPECT_EQ( child->getAlpha(), 255.f );

	Vector2f leavePos = parent->convertToWorldSpace(
		{ parent->getPixelsSize().getWidth() + 10.f, parent->getPixelsSize().getHeight() + 10.f } );
	sceneNode->getEventDispatcher()->getInput()->setMousePos( leavePos.asInt() );
	sceneNode->update( Time::Zero );
	sceneNode->update( Seconds( 0.2f ) );
	EXPECT_EQ( child->getAlpha(), 0.f );
}

UTEST( CSSVariables, TabWidgetCloseOpacityRevertsOnHoverLeave ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS TabWidget Close Opacity Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UISceneNode* sceneNode = app.getUI();
	UIWidget* container = UIWidget::New();
	container->addClass( "tab_widget_cont" );
	container->setPixelsSize( 400, 120 );
	container->setParent( sceneNode->getRoot() );

	sceneNode->setStyleSheet( R"css(
		:root {
			--tab-close: #909396;
			--tab-close-hover: #863d47;
		}
		Tab::close {
			width: 10dp;
			height: 10dp;
			foreground-image: url("data:image/svg,<svg width='16' height='16' viewBox='0 0 16 16'><path fill='#ffffff' d='M2 2h12v12H2z' /></svg>");
			foreground-tint: var(--tab-close);
			foreground-size: 10dp 10dp;
			margin-right: 4dp;
			transition: all 0.15s;
		}
		Tab::close:hover {
			foreground-tint: var(--tab-close-hover);
		}
		TabWidget {
			tab-height: 24dp;
		}
		Tab {
			width: 120dp;
			height: 24dp;
		}
		Tab::Text {
			height: 24dp;
		}
		.tab_widget_cont TabWidget {
			max-tab-width: 200dp;
		}
		.tab_widget_cont Tab > Tab::Text {
			text-overflow: ellipsis;
		}
		.tab_widget_cont Tab > Tab::close {
			opacity: 0;
		}
		.tab_widget_cont Tab:selected > Tab::close,
		.tab_widget_cont Tab:hover > Tab::close {
			opacity: 1;
		}
	)css" );

	UITabWidget* tabWidget = UITabWidget::New();
	tabWidget->setPixelsSize( 300, 80 );
	tabWidget->setTabsClosable( true );
	tabWidget->setParent( container );

	UIWidget* ownedWidget0 = UIWidget::New();
	ownedWidget0->setPixelsSize( 300, 60 );
	UITab* tab = tabWidget->add( "Test", ownedWidget0 );
	EXPECT_TRUE( tab != nullptr );
	UIWidget* close = tab->getCloseButton();
	EXPECT_TRUE( close != nullptr );
	EXPECT_TRUE( close->isVisible() );

	UIWidget* ownedWidget1 = UIWidget::New();
	ownedWidget1->setPixelsSize( 300, 60 );
	UITab* selectedTab = tabWidget->add( "Selected", ownedWidget1 );
	EXPECT_TRUE( selectedTab != nullptr );
	tabWidget->setTabSelected( selectedTab );

	sceneNode->update( Time::Zero );
	sceneNode->update( Seconds( 0.2f ) );
	EXPECT_EQ( close->getAlpha(), 0.f );

	Vector2f hoverPos =
		tab->convertToWorldSpace( { 4.f, tab->getPixelsSize().getHeight() * 0.5f } );
	Node* hitNode = sceneNode->overFind( hoverPos );
	EXPECT_NE( hitNode, close );
	EXPECT_EQ( hitNode, tab );
	sceneNode->getEventDispatcher()->getInput()->setMousePos( hoverPos.asInt() );
	sceneNode->update( Time::Zero );
	sceneNode->update( Seconds( 0.2f ) );
	EXPECT_EQ( close->getAlpha(), 255.f );

	Vector2f leavePos = tab->convertToWorldSpace(
		{ tab->getPixelsSize().getWidth() + 10.f, tab->getPixelsSize().getHeight() + 10.f } );
	sceneNode->getEventDispatcher()->getInput()->setMousePos( leavePos.asInt() );
	sceneNode->update( Time::Zero );
	sceneNode->update( Seconds( 0.2f ) );
	EXPECT_EQ( close->getAlpha(), 0.f );
}

UTEST( CSSVariables, DropDownForegroundTintVarTransitionKeepsImageStable ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS DropDown Tint Var Transition Test",
						WindowStyle::Default, WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UISceneNode* sceneNode = app.getUI();
	sceneNode->setStyleSheet( R"css(
		:root {
			--icon: #b6bbc2;
			--icon-active: #ffffff;
		}
		DropDownList {
			width: 160dp;
			height: 24dp;
			transition: all 0.125s;
			foreground-image: url("data:image/svg,<svg viewBox='0 0 24 24' fill='white'><path d='M12 15.6315L20.9679 10.8838L20.0321 9.11619L12 13.3685L3.96788 9.11619L3.0321 10.8838L12 15.6315Z'></path></svg>");
			foreground-position-x: right 6dp;
			foreground-position-y: center 1dp;
			foreground-size: 12dp 16dp;
			foreground-tint: var(--icon);
		}
		DropDownList:hover {
			foreground-tint: var(--icon-active);
		}
	)css" );

	UIDropDownList* dropdown = UIDropDownList::New();
	dropdown->setPixelsSize( 160, 24 );
	dropdown->setParent( sceneNode->getRoot() );

	const std::string iconColor = Color( "#b6bbc2" ).toHexString();
	const std::string activeIconColor = Color( "#ffffff" ).toHexString();

	sceneNode->update( Time::Zero );
	EXPECT_TRUE( dropdown->getForeground() != nullptr );
	std::string currentTint = dropdown->getForegroundTint( 0 ).toHexString();
	EXPECT_STREQ( currentTint.c_str(), iconColor.c_str() );
	const std::string foregroundImage = dropdown->getForeground()->getLayer( 0 )->getDrawableRef();
	EXPECT_FALSE( foregroundImage.empty() );

	Vector2f hoverPos = dropdown->convertToWorldSpace( { 4.f, 4.f } );
	EXPECT_EQ( sceneNode->overFind( hoverPos ), dropdown );
	sceneNode->getEventDispatcher()->getInput()->setMousePos( hoverPos.asInt() );
	sceneNode->update( Time::Zero );

	const PropertyDefinition* foregroundTint =
		StyleSheetSpecification::instance()->getProperty( PropertyId::ForegroundTint );
	auto transitions = dropdown->getActionsByTag( foregroundTint->getId() );
	EXPECT_EQ( transitions.size(), 1UL );
	auto* transition = static_cast<StyleSheetPropertyAnimation*>( transitions.front() );
	EXPECT_FALSE( String::startsWith( transition->getStartValue(), "var(" ) );
	EXPECT_FALSE( String::startsWith( transition->getEndValue(), "var(" ) );
	EXPECT_STREQ( transition->getStartValue().c_str(), iconColor.c_str() );
	EXPECT_STREQ( transition->getEndValue().c_str(), activeIconColor.c_str() );
	std::string currentForegroundImage = dropdown->getForeground()->getLayer( 0 )->getDrawableRef();
	EXPECT_STREQ( currentForegroundImage.c_str(), foregroundImage.c_str() );

	sceneNode->update( Seconds( 0.2f ) );
	currentTint = dropdown->getForegroundTint( 0 ).toHexString();
	EXPECT_STREQ( currentTint.c_str(), activeIconColor.c_str() );
	currentForegroundImage = dropdown->getForeground()->getLayer( 0 )->getDrawableRef();
	EXPECT_STREQ( currentForegroundImage.c_str(), foregroundImage.c_str() );

	Vector2f leavePos =
		dropdown->convertToWorldSpace( { dropdown->getPixelsSize().getWidth() + 10.f,
										 dropdown->getPixelsSize().getHeight() + 10.f } );
	sceneNode->getEventDispatcher()->getInput()->setMousePos( leavePos.asInt() );
	sceneNode->update( Time::Zero );
	sceneNode->update( Seconds( 0.2f ) );
	currentTint = dropdown->getForegroundTint( 0 ).toHexString();
	EXPECT_STREQ( currentTint.c_str(), iconColor.c_str() );
	currentForegroundImage = dropdown->getForeground()->getLayer( 0 )->getDrawableRef();
	EXPECT_STREQ( currentForegroundImage.c_str(), foregroundImage.c_str() );
}

UTEST( CSSVariables, StyleAttributeVarResolvesAfterLateStylesheet ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Late Style Attribute Var Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<html>
	<body>
		<pre id="code" style="background-color: var(--late-bg); color: var(--late-fg);">
			<code><span id="keyword" style="color:var(--late-keyword)">async</span></code>
		</pre>
	</body>
</html>
    )html" );
	EXPECT_TRUE( root != nullptr );

	UIRichText* code = root->querySelector( "#code" )->asType<UIRichText>();
	EXPECT_TRUE( code != nullptr );
	UITextSpan* keyword = root->querySelector( "#keyword" )->asType<UITextSpan>();
	EXPECT_TRUE( keyword != nullptr );

	app.getUI()->combineStyleSheet( R"css(
		:root {
			--late-bg: #1a1714;
			--late-fg: #F0EEEC;
			--late-keyword: #F59E0B;
		}
	)css" );

	EXPECT_TRUE( Color( "#1a1714" ) == code->getBackgroundColor() );
	EXPECT_TRUE( Color( "#F0EEEC" ) == code->getFontColor() );
	EXPECT_TRUE( Color( "#F59E0B" ) == keyword->getFontColor() );
}

UTEST( CSSVariables, StyleAttributeVarUpdatesAfterLaterStylesheetOverride ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Style Attribute Var Override Test",
						WindowStyle::Default, WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UIWidget* root = app.getUI()->loadLayoutFromString( Tools::HTMLFormatter::HTMLtoXML( R"html(
<html>
	<head>
		<style>:root{--inline-color:#13579B}</style>
	</head>
	<body>
		<span id="child" style="color: var(--inline-color)">Child</span>
	</body>
</html>
    )html" ) );
	EXPECT_TRUE( root != nullptr );

	UITextSpan* child = root->querySelector( "#child" )->asType<UITextSpan>();
	EXPECT_TRUE( child != nullptr );
	EXPECT_TRUE( Color( "#13579B" ) == child->getFontColor() );

	app.getUI()->combineStyleSheet( ":root{--inline-color:#F59E0B}" );

	EXPECT_TRUE( Color( "#F59E0B" ) == child->getFontColor() );
}

UTEST( CSSVariables, VariableReferencesChain ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Var Ref Test 2", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		body {
			--a: #00FF00;
			--b: var(--a);
			--c: var(--b);
			color: var(--c);
		}
		</style>
	</head>
<body>
	<div id="testdiv">Test text</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );

	EXPECT_TRUE( Color( "#00FF00" ) == div->getFontColor() );
}

UTEST( CSSVariables, VariableReferencesWithPadding ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Var Ref Test 3", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		#testdiv {
			--base: 20px;
			--spacing: var(--base);
			padding: var(--spacing);
		}
		</style>
	</head>
<body>
	<div id="testdiv">Test text</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIWidget* div = root->querySelector( "#testdiv" );
	EXPECT_TRUE( div != nullptr );

	Float padding = PixelDensity::dpToPx( div->getPadding().Left );
	EXPECT_NEAR( 20.f, padding, 1.f );
}

UTEST( CSSVariables, VariableReferencesMultiple ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Var Ref Test 4", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		#testdiv {
			--color1: #0000FF;
			--color2: var(--color1);
			--color3: var(--color2);
			color: var(--color3);
		}
		</style>
	</head>
<body>
	<div id="testdiv">Test text</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );

	EXPECT_TRUE( Color( "#0000FF" ) == div->getFontColor() );
}

UTEST( CSSVariables, ReferencesResolveWhereTheVariableIsDeclared ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS variable declaring element", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	UIWidget* root = scene->loadLayoutFromString( R"xml(
		<vbox class="top">
			<style>
			.top { --base: #FF0000; --mixed: var(--base); --chain: var(--mixed); --late: var(--inner);
				   --loop: var(--pool); --pool: var(--loop); --name: "a, b"; --alias: var(--name); }
			.top.green { --base: #00FF00; }
			.sub { --base: #0000FF; --inner: #0000FF; }
			.own { --mixed: var(--base); }
			.middle { --cross: var(--base); }
			.cross { background-color: var(--cross); }
			.mixed { background-color: var(--mixed); }
			.chain { background-color: var(--chain); }
			.late { background-color: var(--late, #111111); }
			.loop { background-color: var(--loop, #222222); }
			.named { tooltip: var(--alias); }
			</style>
			<widget id="top" class="mixed" />
			<vbox class="sub">
				<widget id="mixed" class="mixed" /><widget id="chain" class="chain" />
				<widget id="late" class="late" /><widget id="loop" class="loop" />
				<widget id="named" class="named" />
				<widget id="inline" style="background-color: var(--mixed)" />
				<vbox class="own"><widget id="own" class="mixed" /></vbox>
			</vbox>
			<vbox class="middle"><vbox class="sub">
				<widget id="cross" class="cross" />
				<widget id="cross-inline" style="background-color: var(--cross)" />
			</vbox></vbox>
		</vbox>
	)xml" );
	scene->flushDirtyStyleAndLayout();
	const auto color = [root]( const char* selector ) {
		return root->querySelector( selector )->getBackgroundColor().toHexString();
	};
	EXPECT_STDSTREQ( "#ff0000", color( "#top" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#mixed" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#chain" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#inline" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#cross" ) );
	EXPECT_STDSTREQ( "#ff0000", color( "#cross-inline" ) );
	// Declared again below the override, it refers to the new value.
	EXPECT_STDSTREQ( "#0000ff", color( "#own" ) );
	// What it refers to is only declared below, or refers back to it: it has no value.
	EXPECT_STDSTREQ( "#111111", color( "#late" ) );
	EXPECT_STDSTREQ( "#222222", color( "#loop" ) );
	EXPECT_STDSTREQ( "a, b", root->querySelector( "#named" )->getTooltipText().toUtf8() );

	root->querySelector( ".top" )->addClass( "green" );
	scene->flushDirtyStyleAndLayout();
	EXPECT_STDSTREQ( "#00ff00", color( "#mixed" ) );
	EXPECT_STDSTREQ( "#00ff00", color( "#chain" ) );
	EXPECT_STDSTREQ( "#00ff00", color( "#inline" ) );
	EXPECT_STDSTREQ( "#00ff00", color( "#cross" ) );
	EXPECT_STDSTREQ( "#00ff00", color( "#cross-inline" ) );
	EXPECT_STDSTREQ( "#0000ff", color( "#own" ) );
}

UTEST( CSSVariables, VariableReferencesCircular ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Var Ref Test 5", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		body {
			--x: var(--y);
			--y: var(--x);
			color: var(--x, #FF0000);
		}
		</style>
	</head>
<body>
	<div id="testdiv">Test text</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );
}

UTEST( CSSVariables, VarInRgbMixedSyntax ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Var In Rgb Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	// Test rgb(var(--ch) / var(--alpha)) where the variable holds
	// comma-separated channel values. After substitution this becomes
	// rgb(255, 0, 0 / 0.5) — mixed comma + slash syntax.
	std::string xml = R"html(
<html>
	<head>
		<style>
		#testdiv {
			--ch: 255, 0, 0;
			--alpha: 0.5;
			color: rgb(var(--ch) / var(--alpha));
		}
		</style>
	</head>
<body>
	<div id="testdiv">Test text</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );

	Color result = div->getFontColor();
	EXPECT_EQ( 255, result.r );
	EXPECT_EQ( 0, result.g );
	EXPECT_EQ( 0, result.b );
	EXPECT_EQ( 128, result.a );
}

UTEST( CSSVariables, VarInRgbMixedSyntaxBackground ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Var In Rgb Bg Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	std::string xml = R"html(
<html>
	<head>
		<style>
		#testdiv {
			--ch: 0, 128, 255;
			--alpha: 0.75;
			background-color: rgb(var(--ch) / var(--alpha));
		}
		</style>
	</head>
<body>
	<div id="testdiv">Test text</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );

	Color result = div->getBackgroundColor();
	EXPECT_EQ( 0, result.r );
	EXPECT_EQ( 128, result.g );
	EXPECT_EQ( 255, result.b );
	EXPECT_EQ( 191, result.a );
}

UTEST( CSSVariables, VarInRgbModernSpaceSyntax ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Var In Rgb Space Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	// Space-separated channel values: after substitution the result is
	// rgb(255 128 0 / 0.8) which maps to the modern syntax path.
	std::string xml = R"html(
<html>
	<head>
		<style>
		#testdiv {
			--ch: 255 128 0;
			--alpha: 0.8;
			background-color: rgb(var(--ch) / var(--alpha));
		}
		</style>
	</head>
<body>
	<div id="testdiv">Test text</div>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	UIRichText* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );

	Color result = div->getBackgroundColor();
	EXPECT_EQ( 255, result.r );
	EXPECT_EQ( 128, result.g );
	EXPECT_EQ( 0, result.b );
	EXPECT_EQ( 204, result.a );
}

UTEST( CSSVariables, VarInRgbAnchorColor ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Var In Rgb Anchor Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	// Test that anchor (<a>) elements resolve color with rgb(var()) syntax.
	// This verifies that anchors (which start in Link state) go through the
	// same var resolution pipeline as other elements.
	std::string xml = R"html(
<html>
	<head>
		<style>
		:root {
			--ch: 255, 0, 128;
			--alpha: 0.6;
		}
		a {
			color: rgb(var(--ch) / var(--alpha));
		}
		</style>
	</head>
<body>
	<a id="testlink" href="/">Test link</a>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	auto* link = root->querySelector( "#testlink" );
	EXPECT_TRUE( link != nullptr );

	// Anchor should be a UITextSpan (or UIAnchorSpan which extends it)
	EXPECT_TRUE( link->isType( UI_TYPE_TEXTSPAN ) );

	Color result = link->asType<UITextSpan>()->getFontColor();
	EXPECT_EQ( 255, result.r );
	EXPECT_EQ( 0, result.g );
	EXPECT_EQ( 128, result.b );
	EXPECT_EQ( 153, result.a ); // 0.6 * 255 = 153
}

UTEST( CSSVariables, VarInRgbViaIntermediateVar ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Var In Rgb Indirect Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	// Test variable that references another variable which contains
	// rgb(var()) - requiring recursive var resolution.
	std::string xml = R"html(
<html>
	<head>
		<style>
		:root {
			--r: 0;
			--g: 128;
			--b: 255;
			--a: 0.75;
			--link-color: rgb(var(--r) var(--g) var(--b) / var(--a));
		}
		a {
			color: var(--link-color);
		}
		</style>
	</head>
<body>
	<a id="testlink" href="/">Indirect test link</a>
</body>
</html>
    )html";

	UIWidget* root = app.getUI()->loadLayoutFromString( xml );
	EXPECT_TRUE( root != nullptr );

	auto* link = root->querySelector( "#testlink" );
	EXPECT_TRUE( link != nullptr );

	Color result = link->asType<UITextSpan>()->getFontColor();
	EXPECT_EQ( 0, result.r );
	EXPECT_EQ( 128, result.g );
	EXPECT_EQ( 255, result.b );
	EXPECT_EQ( 191, result.a ); // 0.75 * 255 = 191
}

UTEST( CSSMediaQuery, NegatedFeatureExpression ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Negated Media Feature Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	MediaFeatures features;
	features.prefersColorScheme = "dark";
	features.prefersContrast = "no-preference";
	auto darkNormal =
		MediaQuery::parse( "(prefers-color-scheme: dark) and (not (prefers-contrast: more))" );
	ASSERT_TRUE( darkNormal != nullptr );
	EXPECT_TRUE( darkNormal->check( features ) );

	features.prefersContrast = "more";
	EXPECT_FALSE( darkNormal->check( features ) );

	auto lightHigh =
		MediaQuery::parse( "(not (prefers-color-scheme: dark)) and (prefers-contrast: more)" );
	ASSERT_TRUE( lightHigh != nullptr );
	features.prefersColorScheme = "light";
	EXPECT_TRUE( lightHigh->check( features ) );
	features.prefersColorScheme = "dark";
	EXPECT_FALSE( lightHigh->check( features ) );
}

UTEST( CSSVariables, LightDarkBasic ) {
	// Light scheme: picks first parameter of light-dark()
	UIApplication lightApp(
		WindowSettings( 800, 600, "eepp - LightDark Basic Light", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	lightApp.getUI()->setColorSchemePreference( ColorSchemePreference::Light );
	UIWidget* lightRoot = lightApp.getUI()->loadLayoutFromString( R"html(
<html><head><style>
	#testdiv { color: light-dark(#FF0000, #00FF00); }
</style></head><body>
	<div id="testdiv">Test</div>
</body></html>
    )html" );

	auto* lightDiv = lightRoot->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( lightDiv != nullptr );
	Color lightResult = lightDiv->getFontColor();
	EXPECT_EQ( 255, lightResult.r );
	EXPECT_EQ( 0, lightResult.g );
	EXPECT_EQ( 0, lightResult.b );

	// Dark scheme: picks second parameter
	UIApplication darkApp(
		WindowSettings( 800, 600, "eepp - LightDark Basic Dark", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	darkApp.getUI()->setColorSchemePreference( ColorSchemePreference::Dark );
	UIWidget* darkRoot = darkApp.getUI()->loadLayoutFromString( R"html(
<html><head><style>
	#testdiv { color: light-dark(#FF0000, #00FF00); }
</style></head><body>
	<div id="testdiv">Test</div>
</body></html>
    )html" );

	auto* darkDiv = darkRoot->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( darkDiv != nullptr );
	Color darkResult = darkDiv->getFontColor();
	EXPECT_EQ( 0, darkResult.r );
	EXPECT_EQ( 255, darkResult.g );
	EXPECT_EQ( 0, darkResult.b );
}

UTEST( CSSVariables, LightDarkWithVars ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - LightDark Var Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	app.getUI()->setColorSchemePreference( ColorSchemePreference::Light );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<html><head><style>
	:root {
		--light: #0000FF;
		--dark: #FF8800;
	}
	#testdiv {
		color: light-dark(var(--light), var(--dark));
	}
</style></head><body>
	<div id="testdiv">Test</div>
</body></html>
    )html" );

	auto* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );
	Color result = div->getFontColor();
	EXPECT_EQ( 0, result.r );
	EXPECT_EQ( 0, result.g );
	EXPECT_EQ( 255, result.b );
}

UTEST( CSSVariables, LightDarkWithVarRgb ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - LightDark Rgb Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	app.getUI()->setColorSchemePreference( ColorSchemePreference::Light );
	UIWidget* root = app.getUI()->loadLayoutFromString( R"html(
<html><head><style>
	:root {
		--l-ch: 255, 0, 0;
		--d-ch: 0, 128, 0;
	}
	#testdiv {
		color: light-dark(rgb(var(--l-ch) / 1), rgb(var(--d-ch) / 1));
	}
</style></head><body>
	<div id="testdiv">Test</div>
</body></html>
    )html" );

	auto* div = root->querySelector( "#testdiv" )->asType<UIRichText>();
	EXPECT_TRUE( div != nullptr );
	Color result = div->getFontColor();
	EXPECT_EQ( 255, result.r );
	EXPECT_EQ( 0, result.g );
	EXPECT_EQ( 0, result.b );
}

UTEST( CSSFunctions, ClampResolvesPixels ) {
	auto len = StyleSheetLength::fromString( "clamp(10px, 50px, 100px)" );
	EXPECT_EQ( StyleSheetLength::Unit::Clamp, len.getUnit() );
	EXPECT_EQ( 3u, (size_t)len.getArgs().size() );
	EXPECT_STREQ( "10px", len.getArgs()[0].c_str() );
	EXPECT_STREQ( "50px", len.getArgs()[1].c_str() );
	EXPECT_STREQ( "100px", len.getArgs()[2].c_str() );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 50, resolved );
}

UTEST( CSSLength, ScalarParsing ) {
	auto expectLength = [&]( const std::string& value, Float expectedValue,
							 StyleSheetLength::Unit expectedUnit ) {
		const auto length = StyleSheetLength::fromString( value );
		EXPECT_NEAR( expectedValue, length.getValue(), 0.0001f );
		EXPECT_EQ( expectedUnit, length.getUnit() );
	};

	expectLength( "12px", 12, StyleSheetLength::Unit::Px );
	expectLength( "-1.5em", -1.5f, StyleSheetLength::Unit::Em );
	expectLength( "+24dp", 24, StyleSheetLength::Unit::Dp );
	expectLength( ".75rem", 0.75f, StyleSheetLength::Unit::Rem );
	expectLength( "1e3px", 1000, StyleSheetLength::Unit::Px );
	expectLength( " 50% ", 50, StyleSheetLength::Unit::Percentage );
	expectLength( " center ", 50, StyleSheetLength::Unit::Percentage );
	expectLength( "left", 0, StyleSheetLength::Unit::Percentage );
	expectLength( "bottom", 100, StyleSheetLength::Unit::Percentage );
	expectLength( "10", 10, StyleSheetLength::Unit::Dp );
	expectLength( "10unknown", 10, StyleSheetLength::Unit::Dp );
	const auto invalid = StyleSheetLength::fromString( "invalid", 7 );
	EXPECT_EQ( 7, invalid.getValue() );
	EXPECT_EQ( StyleSheetLength::Unit::Px, invalid.getUnit() );

	const auto pxAsDp = StyleSheetLength::fromString( "12px", 0, true );
	EXPECT_EQ( StyleSheetLength::Unit::Dp, pxAsDp.getUnit() );
}

UTEST( CSSFunctions, ClampHonorsMinimum ) {
	auto len = StyleSheetLength::fromString( "clamp(40px, 30px, 100px)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 40, resolved );
}

UTEST( CSSFunctions, ClampHonorsMaximum ) {
	auto len = StyleSheetLength::fromString( "clamp(10px, 150px, 100px)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 100, resolved );
}

UTEST( CSSFunctions, ClampWithPercentage ) {
	auto len = StyleSheetLength::fromString( "clamp(10px, 50%, 100px)" );
	Float resolved = len.asPixels( 200, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 100, resolved );
}

UTEST( CSSFunctions, MinBasic ) {
	auto len = StyleSheetLength::fromString( "min(100px, 50px)" );
	EXPECT_EQ( StyleSheetLength::Unit::Min, len.getUnit() );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 50, resolved );
}

UTEST( CSSFunctions, MinThreeArgs ) {
	auto len = StyleSheetLength::fromString( "min(100px, 50px, 75px)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 50, resolved );
}

UTEST( CSSFunctions, MaxBasic ) {
	auto len = StyleSheetLength::fromString( "max(10px, 50px)" );
	EXPECT_EQ( StyleSheetLength::Unit::Max, len.getUnit() );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 50, resolved );
}

UTEST( CSSFunctions, CaseInsensitive ) {
	auto len = StyleSheetLength::fromString( "CLAMP(10px, 50px, 100px)" );
	EXPECT_EQ( StyleSheetLength::Unit::Clamp, len.getUnit() );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 50, resolved );
}

UTEST( CSSFunctions, WhitespaceTolerance ) {
	auto len = StyleSheetLength::fromString( "clamp( 10px , 50% , 100px )" );
	EXPECT_EQ( 3u, (size_t)len.getArgs().size() );
	EXPECT_STREQ( "10px", len.getArgs()[0].c_str() );
	EXPECT_STREQ( "50%", len.getArgs()[1].c_str() );
	EXPECT_STREQ( "100px", len.getArgs()[2].c_str() );
}

UTEST( CSSFunctions, NestedClampInMin ) {
	auto len = StyleSheetLength::fromString( "min(clamp(10px, 50px, 100px), 200px)" );
	EXPECT_EQ( StyleSheetLength::Unit::Min, len.getUnit() );
	EXPECT_EQ( 2u, (size_t)len.getArgs().size() );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 50, resolved );
}

UTEST( CSSFunctions, IsLengthRecognizesFunctions ) {
	EXPECT_TRUE( StyleSheetLength::isLength( "clamp(10px, 50%, 100px)" ) );
	EXPECT_TRUE( StyleSheetLength::isLength( "min(10px, 50px)" ) );
	EXPECT_TRUE( StyleSheetLength::isLength( "max(10px, 50px)" ) );
	EXPECT_TRUE( StyleSheetLength::isLength( "calc(10px + 20px)" ) );
}

UTEST( CSSFunctions, CalcBasicAddition ) {
	auto len = StyleSheetLength::fromString( "calc(10px + 20px)" );
	EXPECT_EQ( StyleSheetLength::Unit::Calc, len.getUnit() );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 30, resolved );
}

UTEST( CSSFunctions, CalcSubtraction ) {
	auto len = StyleSheetLength::fromString( "calc(100px - 30px)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 70, resolved );
}

UTEST( CSSFunctions, CalcMultiplication ) {
	auto len = StyleSheetLength::fromString( "calc(10px * 5)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 50, resolved );
}

UTEST( CSSFunctions, CalcDivision ) {
	auto len = StyleSheetLength::fromString( "calc(100px / 4)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 25, resolved );
}

UTEST( CSSFunctions, CalcOperatorPrecedence ) {
	auto len = StyleSheetLength::fromString( "calc(10px + 20px * 3)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 70, resolved );
}

UTEST( CSSFunctions, CalcParentheses ) {
	auto len = StyleSheetLength::fromString( "calc((10px + 20px) * 3)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 90, resolved );
}

UTEST( CSSFunctions, CalcWithPercentage ) {
	auto len = StyleSheetLength::fromString( "calc(50% + 10px)" );
	Float resolved = len.asPixels( 200, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 110, resolved );
}

UTEST( CSSFunctions, CalcWithEm ) {
	auto len = StyleSheetLength::fromString( "calc(2em + 10px)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 16, 16, nullptr );
	EXPECT_EQ( 42, resolved );
}

UTEST( CSSFunctions, CalcNegativeValues ) {
	auto len = StyleSheetLength::fromString( "calc(10px + -5px)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 5, resolved );
}

UTEST( CSSFunctions, CalcUnaryMinus ) {
	auto len = StyleSheetLength::fromString( "calc(-10px + 30px)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 20, resolved );
}

UTEST( CSSFunctions, CalcNestedInClamp ) {
	auto len = StyleSheetLength::fromString( "clamp(10px, calc(50% + 20px), 200px)" );
	EXPECT_EQ( StyleSheetLength::Unit::Clamp, len.getUnit() );
	Float resolved = len.asPixels( 100, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 70, resolved );
}

UTEST( CSSFunctions, CalcNestedInMin ) {
	auto len = StyleSheetLength::fromString( "min(calc(100px - 20px), 50px)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 50, resolved );
}

UTEST( CSSFunctions, CalcComplexExpression ) {
	auto len = StyleSheetLength::fromString( "calc((100px + 20px) / 2 - 10px)" );
	Float resolved = len.asPixels( 0, Sizef::Zero, 96, 12, 12, nullptr );
	EXPECT_EQ( 50, resolved );
}

UTEST( CSSFunctions, NotAFunctionReturnsDefault ) {
	auto len = StyleSheetLength::fromString( "notaclamp(10px, 50px, 100px)" );
	EXPECT_EQ( StyleSheetLength::Unit::Px, len.getUnit() );
	EXPECT_EQ( 0, len.getValue() );
}

UTEST( CSSUnits, StrokeRoundTripAndTransitionAtHighDensity ) {
	UIApplication app( WindowSettings( 800, 600, "eepp - CSS Units Test", WindowStyle::Default,
									   WindowBackend::Default, 32, {}, 1, false, true ),
					   UIApplication::Settings( System::Sys::getProcessPath() + ".." +
													System::FileSystem::getOSSlash(),
												1 ) );
	const Float previousDensity = PixelDensity::getPixelDensity();
	PixelDensity::setPixelDensity( 2.f );
	auto* definition =
		StyleSheetSpecification::instance()->getProperty( PropertyId::TextStrokeWidth );
	UIWidget* widgets[] = { UITextView::New(),	UITextSpan::New(), UIRichText::New(),
							UITooltip::New(),	UIConsole::New(),  UICodeEditor::New(),
							UITextInput::New(), UITextEdit::New() };
	for ( auto* widget : widgets ) {
		widget->setParent( app.getUI() );
		definition = StyleSheetSpecification::instance()->getProperty(
			widget->isType( UI_TYPE_TEXTINPUT ) || widget->isType( UI_TYPE_TEXTEDIT )
				? PropertyId::HintStrokeWidth
				: PropertyId::TextStrokeWidth );
		for ( bool html : { false, true } ) {
			if ( html )
				widget->setFlags( UI_HTML_ELEMENT );
			else
				widget->unsetFlags( UI_HTML_ELEMENT );
			for ( const char* source : { "2px", "2dp" } ) {
				widget->applyProperty( StyleSheetProperty( definition, source ) );
				const Float expected = html || std::string_view( source ) == "2dp" ? 4.f : 2.f;
				std::string serialized = widget->getPropertyString( definition );
				EXPECT_EQ( widget->lengthFromValue( serialized, PropertyRelativeTarget::None, 0 ),
						   expected );
				widget->applyProperty( StyleSheetProperty( definition, serialized ) );
				EXPECT_TRUE( widget->getPropertyString( definition ) == serialized );
				StyleSheetPropertyAnimation::tweenProperty( widget, 0.5f, definition, serialized,
															"6dp", Ease::Interpolation::Linear, {},
															0, false );
				EXPECT_EQ( widget->lengthFromValue( widget->getPropertyString( definition ),
													PropertyRelativeTarget::None, 0 ),
						   ( expected + 12.f ) / 2.f );
			}
		}
	}
	PixelDensity::setPixelDensity( previousDensity );
}

UTEST( CSSSelectors, PseudoClassChainedWithNot ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Pseudo Class With Not Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* sceneNode = app.getUI();
	UIWidget* root = sceneNode->loadLayoutFromString( R"html(
<vbox lw="mp" lh="mp">
	<style>
		.box:disabled:not(.skip) > TextView { color: #FF0000; }
		.self:disabled:not(.skip) { color: #00FF00; }
		.deep:disabled:not(.skip) TextView:selected { color: #0000FF; }
	</style>
	<vbox id="deep" class="deep"><vbox><TextView id="deep_text" text="e" /></vbox></vbox>
	<vbox id="plain" class="box"><TextView id="plain_text" text="a" /></vbox>
	<vbox id="skipped" class="box skip"><TextView id="skipped_text" text="b" /></vbox>
	<TextView id="self" class="self" text="c" />
	<TextView id="self_skipped" class="self skip" text="d" />
</vbox>
	)html" );
	ASSERT_TRUE( root != nullptr );
	const Color red( "#FF0000" );
	const Color green( "#00FF00" );
	auto color = [&]( const char* id ) { return root->find<UITextView>( id )->getFontColor(); };
	sceneNode->update( Time::Zero );
	EXPECT_TRUE( color( "plain_text" ) != red );
	EXPECT_TRUE( color( "self" ) != green );

	root->find( "deep_text" )->asType<UIWidget>()->pushState( UIState::StateSelected );
	for ( const char* id : { "plain", "skipped", "self", "self_skipped", "deep" } )
		root->find( id )->setEnabled( false );
	sceneNode->update( Time::Zero );

	EXPECT_TRUE( color( "plain_text" ) == red );
	EXPECT_TRUE( color( "skipped_text" ) != red );
	EXPECT_TRUE( color( "self" ) == green );
	EXPECT_TRUE( color( "self_skipped" ) != green );
	EXPECT_TRUE( color( "deep_text" ) == Color( "#0000FF" ) );
}

UTEST( CSSSelectors, DisabledViewNotSelectionTypeColorsSelectedRow ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - CSS Disabled View Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* sceneNode = app.getUI();
	sceneNode->combineStyleSheet( R"css(
		listview::row:selected { background-color: #0000FF; }
		listview:disabled:not(.selection_type_cell) listview::row:selected {
			background-color: #FF0000;
		}
	)css" );
	auto* list = UIListView::New();
	list->setParent( sceneNode->getRoot() );
	list->setPixelsSize( 200, 200 );
	auto model = ItemListOwnerModel<std::string>::create( { "a", "b", "c" } );
	list->setModel( model );
	list->setSelection( model->index( 1, 0 ) );
	sceneNode->update( Time::Zero );
	sceneNode->draw();

	auto selectedRow = [&]() -> UIWidget* {
		for ( auto* row : list->querySelectorAll( "listview::row" ) )
			if ( row->hasPseudoClass( "selected" ) )
				return row;
		return nullptr;
	};
	ASSERT_TRUE( selectedRow() != nullptr );
	EXPECT_TRUE( selectedRow()->getBackgroundColor() == Color( "#0000FF" ) );

	list->setEnabled( false );
	sceneNode->update( Time::Zero );
	sceneNode->draw();
	EXPECT_TRUE( selectedRow()->getBackgroundColor() == Color( "#FF0000" ) );
}

// Replacing the stylesheet at runtime, as a theme switch does, must drop the image layers that the
// new winning declaration no longer lists. Leftover layers kept drawing the previous theme.
UTEST( CSSInheritance, ReplacedStyleSheetDropsUndeclaredImageLayers ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - CSS image layers test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* ui = app.getUI();

	ui->setStyleSheet( ".layers { background-image: rectangle(solid, red), rectangle(solid, blue); "
					   "foreground-image: rectangle(solid, red), rectangle(solid, blue); }" );
	UIWidget* widget = UIWidget::New();
	widget->setParent( ui );
	widget->setPixelsSize( 32, 32 );
	widget->addClass( "layers" );
	ui->update( Milliseconds( 16 ) );

	ASSERT_TRUE( widget->hasBackground() );
	ASSERT_TRUE( widget->hasForeground() );
	ASSERT_TRUE( widget->getBackground()->layerExists( 1 ) );
	ASSERT_TRUE( widget->getForeground()->layerExists( 1 ) );

	ui->setStyleSheet(
		".layers { background-image: none; foreground-image: rectangle(solid, green); }" );
	ui->reloadStyle( true, true, true );
	ui->update( Milliseconds( 16 ) );

	EXPECT_TRUE( widget->getBackground()->layerExists( 0 ) );
	EXPECT_FALSE( widget->getBackground()->layerExists( 1 ) );
	EXPECT_TRUE( widget->getForeground()->layerExists( 0 ) );
	EXPECT_FALSE( widget->getForeground()->layerExists( 1 ) );

	// A stylesheet that declares no image at all, as Breeze for a widget Nocturne gives a
	// gradient, leaves no layer behind.
	ui->setStyleSheet( ".layers { background-color: red; }" );
	ui->reloadStyle( true, true, true );
	ui->update( Milliseconds( 16 ) );

	EXPECT_FALSE( widget->getBackground()->layerExists( 0 ) );
	EXPECT_FALSE( widget->getForeground()->layerExists( 0 ) );
}

// UIApplication::setUITheme follows ecode's theme rules for every application, whatever the working
// directory is: it keeps the application's own styles, including unmarked layout styles, and a
// theme that fixes its color scheme overrides the user's preference only while it is applied.
UTEST( CSSInheritance, ApplicationThemeKeepsAppStylesAndFixedColorScheme ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - application theme test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString( R"xml(
		<vbox>
			<style>#app_label { color: #123456; }</style>
			<TextView id="app_label" text="Label" />
		</vbox>
	)xml" );
	auto* label = ui->find<UITextView>( "app_label" );
	ASSERT_TRUE( label != nullptr );
	const auto rootVariable = [ui]( const std::string& name ) {
		auto root = ui->getStyleSheet().getStyleFromSelector( ":root" );
		return root ? root->getVariableByName( name ).getValue() : std::string();
	};

	// Applications may leave the resources directory after startup, as eterm does to follow the
	// shell's working directory; the bundled themes must still be found.
	const std::string resourcesDirectory = FileSystem::getCurrentWorkingDirectory();
	ScopedOp restoreDirectory(
		[] { FileSystem::changeWorkingDirectory( Sys::getTempPath() ); },
		[&resourcesDirectory] { FileSystem::changeWorkingDirectory( resourcesDirectory ); } );

	const auto themes = app.getUIThemes();
	ASSERT_TRUE( std::find( themes.begin(), themes.end(), "Nocturne" ) != themes.end() );

	app.setColorSchemePreference( ColorSchemeExtPreference::Dark );
	EXPECT_TRUE( app.setUITheme( "Nocturne" ) );
	EXPECT_STREQ( "Nocturne", app.getUITheme().c_str() );
	EXPECT_FALSE( rootVariable( "--primary-fill-end" ).empty() );
	EXPECT_TRUE( ui->getColorSchemePreference() == ColorSchemePreference::Dark );
	EXPECT_TRUE( label->getFontColor() == Color( "#123456" ) );

	app.setColorSchemePreference( ColorSchemeExtPreference::Light );
	EXPECT_TRUE( ui->getColorSchemePreference() == ColorSchemePreference::Light );

	// Catppuccin Latte inherits Breeze and fixes the light scheme.
	app.setColorSchemePreference( ColorSchemeExtPreference::Dark );
	EXPECT_TRUE( app.setUITheme( "Catppuccin Latte" ) );
	EXPECT_TRUE( ui->getColorSchemePreference() == ColorSchemePreference::Light );
	// Inherited from Breeze: Latte leaves it undefined.
	EXPECT_FALSE( rootVariable( "--check-disabled-border" ).empty() );
	EXPECT_TRUE( label->getFontColor() == Color( "#123456" ) );

	// An unknown theme falls back to the default one and to the user's preference.
	EXPECT_FALSE( app.setUITheme( "No Such Theme" ) );
	EXPECT_TRUE( app.getUITheme().empty() );
	EXPECT_TRUE( rootVariable( "--primary-fill-end" ).empty() );
	EXPECT_TRUE( ui->getColorSchemePreference() == ColorSchemePreference::Dark );
	EXPECT_TRUE( label->getFontColor() == Color( "#123456" ) );
}

namespace {

// Replaces the scene's stylesheet the way a theme switch does and lets the scene settle.
void switchStyleSheet( UISceneNode* ui, const std::string& css ) {
	// In the scene's own density, as its window applies a theme.
	auto context = ui->makeCurrent();
	ui->setStyleSheet( css );
	ui->reloadStyle( true, true, true );
	ui->update( Milliseconds( 16 ) );
	ui->update( Milliseconds( 16 ) );
}

UIApplication::Settings themeSwitchSettings() {
	return UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
}

WindowSettings themeSwitchWindow() {
	return WindowSettings( 320, 240, "eepp - theme switch test", WindowStyle::Default,
						   WindowBackend::Default, 32 );
}

} // namespace

UTEST( ThemeSwitch, StateLayerOfReplacedStyleSheetIsRemoved ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	// As a theme does: no image unless selected, then several layers held by a variable.
	ui->setStyleSheet( R"css(
		:root { --ts-layers: rectangle(solid, #ff0000), rectangle(solid, #0000ff); }
		#ts_item { background-color: transparent; background-image: none; }
		#ts_item:selected { background-color: #0000ff; background-image: var(--ts-layers); }
	)css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_item" layout_width="20dp" layout_height="20dp" /></vbox>)xml" );
	auto* item = ui->find<UIWidget>( "ts_item" );
	ASSERT_TRUE( item != nullptr );
	item->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	const PropertyDefinition* image =
		StyleSheetSpecification::instance()->getProperty( "background-image" );
	EXPECT_STDSTREQ( "rectangle(solid, #ff0000)", item->getPropertyString( image, 0 ) );

	// The new theme styles the state with a color alone: the old theme's image must not linger.
	switchStyleSheet( ui, R"css(
		#ts_item:selected { background-color: #00ff00; }
	)css" );
	EXPECT_STDSTREQ( "none", item->getPropertyString( image, 0 ) );
	EXPECT_FALSE( item->hasBackground() && item->getBackground()->layerExists( 1 ) );
	EXPECT_TRUE( item->getBackgroundColor() == Color( "#00ff00" ) );
}

UTEST( ThemeSwitch, UndeclaredBoxPropertiesReturnToTheWidgetsOwn ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet(
		R"css( #ts_box { padding: 3dp; border-width: 2dp; border-color: #ff0000; } )css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_box" layout_width="20dp" layout_height="20dp" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* box = ui->find<UIWidget>( "ts_box" );
	ASSERT_TRUE( box != nullptr );
	EXPECT_NEAR( 3.f, box->getPadding().Left, 0.01f );
	EXPECT_NEAR( 2.f, box->getBorder()->getBorders().left.width, 0.01f );

	switchStyleSheet( ui, R"css( #ts_box { background-color: #00ff00; } )css" );
	EXPECT_NEAR( 0.f, box->getPadding().Left, 0.01f );
	EXPECT_NEAR( 0.f, box->getPadding().Top, 0.01f );
	EXPECT_TRUE( !box->hasBorder() || box->getBorder()->getBorders().left.width == 0.f );
}

// A stylesheet width or height is applied as an important inline layout size. It must leave
// with the stylesheet: a new theme's layout size applies, and markup's own size comes back.
UTEST( ThemeSwitch, StyleSheetSizeLeavesWithItsTheme ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ts_part { width: 30dp; height: 16dp; }
		#ts_marked { height: 16dp; }
	)css" );
	ui->loadLayoutFromString( R"xml(
		<RelativeLayout layout_width="200dp" layout_height="100dp">
			<Widget id="ts_part" />
			<Widget id="ts_marked" layout_width="10dp" layout_height="24dp" />
		</RelativeLayout>
	)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* part = ui->find<UIWidget>( "ts_part" );
	auto* marked = ui->find<UIWidget>( "ts_marked" );
	ASSERT_TRUE( part != nullptr && marked != nullptr );
	EXPECT_NEAR( 16.f, part->getSize().getHeight(), 0.01f );
	EXPECT_NEAR( 16.f, marked->getSize().getHeight(), 0.01f );

	switchStyleSheet( ui, R"css(
		#ts_part { layout-width: match_parent; layout-height: match_parent; }
	)css" );
	EXPECT_TRUE( part->getLayoutWidthPolicy() == SizePolicy::MatchParent );
	EXPECT_TRUE( part->getLayoutHeightPolicy() == SizePolicy::MatchParent );
	EXPECT_NEAR( 200.f, part->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 100.f, part->getSize().getHeight(), 0.01f );
	EXPECT_NEAR( 24.f, marked->getSize().getHeight(), 0.01f );
	EXPECT_NEAR( 10.f, marked->getSize().getWidth(), 0.01f );
}

// Reading a foreground property must not need a foreground: one with only a background has none.
UTEST( ThemeSwitch, ForegroundSmoothReadsWithoutAForeground ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css( #ts_back { background-smooth: true; } )css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_back" layout_width="20dp" layout_height="20dp" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* widget = ui->find<UIWidget>( "ts_back" );
	ASSERT_TRUE( widget != nullptr );
	ASSERT_TRUE( widget->hasBackground() );
	ASSERT_FALSE( widget->hasForeground() );
	const PropertyDefinition* smooth =
		StyleSheetSpecification::instance()->getProperty( "foreground-smooth" );
	EXPECT_STDSTREQ( "false", widget->getPropertyString( smooth, 0 ) );
	EXPECT_FALSE( widget->hasForeground() );
}

// However a theme gave a size, through a variable, a layout size alone or a transition, the widget
// returns to its own once the theme is gone: its markup size, or wrapping its content.
UTEST( ThemeSwitch, ThemeSizeOfAnyKindLeavesWithItsTheme ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		:root { --ts-w: 70dp; }
		#ts_marked { width: var(--ts-w); }
		#ts_wrapped { width: 70dp; }
		#ts_laid { layout-width: 70dp; }
		#ts_growing { width: 20dp; transition: width 1s; }
		#ts_growing.on { width: 80dp; }
	)css" );
	ui->loadLayoutFromString( R"xml(
		<RelativeLayout layout_width="300dp" layout_height="200dp">
			<Widget id="ts_marked" layout_width="30dp" layout_height="10dp" />
			<TextView id="ts_wrapped" text="ab" />
			<TextView id="ts_laid" text="ab" />
			<Widget id="ts_growing" layout_width="50dp" layout_height="10dp" />
		</RelativeLayout>
	)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* marked = ui->find<UIWidget>( "ts_marked" );
	auto* wrapped = ui->find<UITextView>( "ts_wrapped" );
	auto* laid = ui->find<UITextView>( "ts_laid" );
	auto* growing = ui->find<UIWidget>( "ts_growing" );
	ASSERT_TRUE( marked && wrapped && laid && growing );
	EXPECT_NEAR( 70.f, marked->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 70.f, wrapped->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 70.f, laid->getSize().getWidth(), 0.01f );
	growing->addClass( "on" );
	ui->update( Milliseconds( 100 ) );
	ui->update( Milliseconds( 100 ) );
	EXPECT_GT( growing->getSize().getWidth(), 20.f );
	EXPECT_LT( growing->getSize().getWidth(), 80.f );

	switchStyleSheet( ui, R"css( #ts_other { width: 40dp; } )css" );
	for ( int i = 0; i < 15; i++ )
		ui->update( Milliseconds( 100 ) );
	EXPECT_NEAR( 30.f, marked->getSize().getWidth(), 0.01f );
	EXPECT_TRUE( wrapped->getLayoutWidthPolicy() == SizePolicy::WrapContent );
	EXPECT_LT( wrapped->getSize().getWidth(), 40.f );
	EXPECT_TRUE( laid->getLayoutWidthPolicy() == SizePolicy::WrapContent );
	EXPECT_LT( laid->getSize().getWidth(), 40.f );
	EXPECT_NEAR( 50.f, growing->getSize().getWidth(), 0.01f );
}

// Layers a theme no longer has stay gone, even while transitions ran on them.
UTEST( ThemeSwitch, LayerTransitionsLeaveWithTheirLayers ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ts_tinted {
			background-image: rectangle(solid, white), rectangle(solid, white);
			background-tint: #000000, #000000;
			transition: background-tint 1s;
		}
		#ts_tinted.on { background-tint: #ff0000, #ff0000; }
	)css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_tinted" layout_width="20dp" layout_height="20dp" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* tinted = ui->find<UIWidget>( "ts_tinted" );
	ASSERT_TRUE( tinted != nullptr );
	tinted->addClass( "on" );
	ui->update( Milliseconds( 100 ) );
	ASSERT_TRUE( tinted->getBackground()->layerExists( 1 ) );

	switchStyleSheet( ui, R"css(
		#ts_tinted { background-image: rectangle(solid, white); background-tint: #00ff00; }
	)css" );
	for ( int i = 0; i < 15; i++ )
		ui->update( Milliseconds( 100 ) );
	EXPECT_FALSE( tinted->getBackground()->layerExists( 1 ) );
}

// When one of two active states ends, the remaining state's image shows alone: the layers only the
// ended state had go.
UTEST( ThemeSwitch, EndedStateTakesItsExtraLayers ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ts_states:selected {
			background-image: rectangle(solid, #ff0000), rectangle(solid, #0000ff);
		}
		#ts_states:focus { background-image: rectangle(solid, #00ff00); }
	)css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_states" layout_width="20dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_states" );
	ASSERT_TRUE( widget != nullptr );
	const PropertyDefinition* image =
		StyleSheetSpecification::instance()->getProperty( "background-image" );
	widget->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	ASSERT_TRUE( widget->getBackground()->layerExists( 1 ) );
	widget->pushState( UIState::StateFocus );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "rectangle(solid, #00ff00)", widget->getPropertyString( image, 0 ) );

	widget->popState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "rectangle(solid, #00ff00)", widget->getPropertyString( image, 0 ) );
	EXPECT_FALSE( widget->getBackground()->layerExists( 1 ) );
}

// A state's inherited value that a new theme drops gives way to the widget's own value, in the
// widget and in the descendants that inherited it.
UTEST( ThemeSwitch, DroppedStateValueLeavesDescendants ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css( #ts_parent:selected { color: #ff0000; } )css" );
	ui->loadLayoutFromString( R"xml(
		<vbox><TextView id="ts_parent" text="parent"><TextView id="ts_child" text="child" /></TextView></vbox>
	)xml" );
	auto* parent = ui->find<UITextView>( "ts_parent" );
	auto* child = ui->find<UITextView>( "ts_child" );
	ASSERT_TRUE( parent != nullptr && child != nullptr );
	parent->setFontColor( Color( "#0000ff" ) );
	parent->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_TRUE( parent->getFontColor() == Color( "#ff0000" ) );
	EXPECT_TRUE( child->getFontColor() == Color( "#ff0000" ) );

	switchStyleSheet( ui, R"css( #ts_other { color: #00ff00; } )css" );
	EXPECT_TRUE( parent->getFontColor() == Color( "#0000ff" ) );
	EXPECT_TRUE( child->getFontColor() == Color( "#0000ff" ) );
}

UTEST( ThemeSwitch, UndeclaredInheritedPropertyWithoutAncestorReturnsToTheWidgetsOwn ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet(
		R"css( #ts_text { text-stroke-width: 1dp; text-stroke-color: #ff0000; } )css" );
	ui->loadLayoutFromString( R"xml(<vbox><TextView id="ts_text" text="65%" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* text = ui->find<UITextView>( "ts_text" );
	ASSERT_TRUE( text != nullptr );
	EXPECT_NEAR( 1.f, text->getOutlineThickness(), 0.01f );

	// No rule and no ancestor declares the stroke any longer: the text loses it.
	switchStyleSheet( ui, R"css( #ts_text { color: #00ff00; } )css" );
	EXPECT_NEAR( 0.f, text->getOutlineThickness(), 0.01f );
}

// A descendant that inherited a value from a rule the new theme lacks loses it with its ancestor.
UTEST( ThemeSwitch, UndeclaredInheritedPropertyLeavesDescendants ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet(
		R"css( #ts_outer { text-stroke-width: 1dp; text-stroke-color: #ff0000; } )css" );
	ui->loadLayoutFromString( R"xml(
		<vbox><TextView id="ts_outer" text="outer"><TextView id="ts_inner" text="inner" /></TextView></vbox>
	)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* outer = ui->find<UITextView>( "ts_outer" );
	auto* inner = ui->find<UITextView>( "ts_inner" );
	ASSERT_TRUE( outer != nullptr && inner != nullptr );
	EXPECT_NEAR( 1.f, outer->getOutlineThickness(), 0.01f );
	EXPECT_NEAR( 1.f, inner->getOutlineThickness(), 0.01f );

	switchStyleSheet( ui, R"css( #ts_outer { color: #00ff00; } )css" );
	EXPECT_NEAR( 0.f, outer->getOutlineThickness(), 0.01f );
	EXPECT_NEAR( 0.f, inner->getOutlineThickness(), 0.01f );
}

// A value inherited from a new ancestor rule is applied at once: a transition still running
// toward the old theme's value must not overwrite it.
UTEST( ThemeSwitch, InheritedValueOutlivesARunningTransition ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ts_child { color: #000000; transition: color 1s; }
		#ts_child.on { color: #ff0000; }
	)css" );
	ui->loadLayoutFromString( R"xml(
		<vbox id="ts_parent"><TextView id="ts_child" text="child" /></vbox>
	)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* child = ui->find<UITextView>( "ts_child" );
	ASSERT_TRUE( child != nullptr );
	child->addClass( "on" );
	ui->update( Milliseconds( 100 ) );
	ui->update( Milliseconds( 100 ) );
	EXPECT_GT( (int)child->getFontColor().r, 0 );
	EXPECT_LT( (int)child->getFontColor().r, 255 );

	switchStyleSheet( ui, R"css( #ts_parent { color: #00ff00; } )css" );
	EXPECT_TRUE( child->getFontColor() == Color( "#00ff00" ) );
	for ( int i = 0; i < 15; i++ )
		ui->update( Milliseconds( 100 ) );
	EXPECT_TRUE( child->getFontColor() == Color( "#00ff00" ) );
}

// A button forwards its text color to its label, which inherits it too: while the button's color
// transitions, the label must never show the destination early. Checked before the clock advances.
UTEST( CSSTransitions, PushButtonLabelStartsAtTheTransitionStart ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	const Color dim( "#202020" );
	const Color bright( "#e0e0e0" );
	ui->setStyleSheet( R"css(
		PushButton { color: #e0e0e0; }
		PushButton:disabled { color: #202020; }
		#instant { transition: color 1s; }
		#delayed { transition: color 1s 1s; }
	)css" );
	ui->loadLayoutFromString( R"xml(
		<vbox>
			<PushButton id="instant" text="instant" enabled="false" />
			<PushButton id="delayed" text="delayed" enabled="false" />
		</vbox>
	)xml" );
	ui->update( Seconds( 3 ) );
	ui->update( Seconds( 3 ) );
	auto* instant = ui->find<UIPushButton>( "instant" );
	auto* delayed = ui->find<UIPushButton>( "delayed" );
	ASSERT_TRUE( instant != nullptr && delayed != nullptr );
	const auto labelColor = []( UIPushButton* button ) {
		return button->getTextView()->getFontColor();
	};
	ASSERT_TRUE( labelColor( instant ) == dim );
	ASSERT_TRUE( labelColor( delayed ) == dim );

	instant->setEnabled( true );
	delayed->setEnabled( true );
	EXPECT_TRUE( labelColor( instant ) == dim );
	EXPECT_TRUE( labelColor( delayed ) == dim );

	ui->update( Milliseconds( 500 ) );
	const Color middle = labelColor( instant );
	EXPECT_GT( (int)middle.r, (int)dim.r );
	EXPECT_LT( (int)middle.r, (int)bright.r );
	EXPECT_TRUE( labelColor( delayed ) == dim );

	// Reversed halfway: it goes back from where it was.
	instant->setEnabled( false );
	EXPECT_NEAR( (int)middle.r, (int)labelColor( instant ).r, 2 );

	ui->update( Seconds( 3 ) );
	ui->update( Seconds( 3 ) );
	EXPECT_TRUE( labelColor( instant ) == dim );
	EXPECT_TRUE( labelColor( delayed ) == bright );
}

// An action removed while the actions update stays listed until the update ends: a transition
// stopped by a value applied at once must not write its own value back over it.
UTEST( CSSTransitions, StoppedTransitionDoesNotOverwriteTheLabel ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#button { color: #00ff00; }
		#button:disabled { color: #e0e0e0; transition: color 1s; }
	)css" );
	ui->loadLayoutFromString( R"xml(<vbox><PushButton id="button" text="button" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* button = ui->find<UIPushButton>( "button" );
	ASSERT_TRUE( button != nullptr );
	button->setEnabled( false );
	ui->update( Milliseconds( 500 ) );
	EXPECT_FALSE( button->getTextView()->getFontColor() == Color( "#00ff00" ) );

	bool ran = false;
	Color applied;
	ui->runOnMainThread( [&] {
		button->setEnabled( true );
		applied = button->getTextView()->getFontColor();
		ran = true;
	} );
	ui->update( Milliseconds( 16 ) );
	ASSERT_TRUE( ran );
	EXPECT_TRUE( applied == Color( "#00ff00" ) );
	ui->update( Milliseconds( 500 ) );
	EXPECT_TRUE( button->getTextView()->getFontColor() == Color( "#00ff00" ) );
}

// The widget's own value, which a theme without the property returns to, is the latest one: one
// the application set while no rule declared it, at the density the widget keeps it in.
UTEST( ThemeSwitch, OwnValueIsTheLatestAtAnyDensity ) {
	UIApplication app(
		themeSwitchWindow(),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 2.f ) );
	UISceneNode* ui = app.getUI();
	const std::string declaring( R"css( #ts_own { padding-left: 3dp; min-width: 50dp; } )css" );
	const std::string omitting( R"css( #ts_own { background-color: #00ff00; } )css" );
	ui->setStyleSheet( omitting );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_own" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* own = ui->find<UIWidget>( "ts_own" );
	ASSERT_TRUE( own != nullptr );
	own->setMinWidth( 20 );
	ui->update( Milliseconds( 16 ) );

	switchStyleSheet( ui, declaring );
	EXPECT_NEAR( 3.f, own->getPadding().Left, 0.01f );
	switchStyleSheet( ui, omitting );
	EXPECT_NEAR( 0.f, own->getPadding().Left, 0.01f );
	const PropertyDefinition* minWidth =
		StyleSheetSpecification::instance()->getProperty( "min-width" );
	EXPECT_NEAR( 20.f,
				 own->lengthFromValueAsDp( own->getPropertyString( minWidth, 0 ),
										   PropertyRelativeTarget::ContainingBlockWidth ),
				 0.01f );

	// Set while no rule declares it: the next theme without it must not bring back the old one.
	own->setPadding( Rectf( 5, 5, 5, 5 ) );
	switchStyleSheet( ui, declaring );
	EXPECT_NEAR( 3.f, own->getPadding().Left, 0.01f );
	switchStyleSheet( ui, omitting );
	EXPECT_NEAR( 5.f, own->getPadding().Left, 0.01f );
}

// A state that replaces only the image of a layer the application made gives back just the image:
// the layer keeps the size and position the application gave it.
UTEST( ThemeSwitch, StateImageLeavesTheLayersOwnGeometry ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet(
		R"css( #ts_layer:selected { background-image: rectangle(solid, #ff0000); } )css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_layer" layout_width="40dp" layout_height="40dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_layer" );
	ASSERT_TRUE( widget != nullptr );
	widget->getBackground()->setDrawable( 0, "rectangle(solid, #0000ff)" );
	widget->getBackground()->getLayer( 0 )->setSizeEq( "10dp 12dp" );
	widget->getBackground()->getLayer( 0 )->setPositionX( "7dp" );
	ui->update( Milliseconds( 16 ) );
	const PropertyDefinition* image =
		StyleSheetSpecification::instance()->getProperty( "background-image" );

	widget->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "rectangle(solid, #ff0000)", widget->getPropertyString( image, 0 ) );

	widget->popState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "rectangle(solid, #0000ff)", widget->getPropertyString( image, 0 ) );
	EXPECT_STDSTREQ( "10dp 12dp", widget->getBackground()->getLayer( 0 )->getSizeEq() );
	EXPECT_STDSTREQ( "7dp", widget->getBackground()->getLayer( 0 )->getPositionX() );
}

// The widget's own edges come back as they were given: an auto margin stays auto, and padding
// given in pixels stays in pixels when the density changes afterwards.
UTEST( ThemeSwitch, OwnEdgesComeBackAsGiven ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	const std::string declaring( R"css( #ts_edges { margin-left: 3dp; padding-right: 2dp; } )css" );
	const std::string omitting( R"css( #ts_edges { background-color: #00ff00; } )css" );
	ui->setStyleSheet( omitting );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_edges" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* edges = ui->find<UIWidget>( "ts_edges" );
	ASSERT_TRUE( edges != nullptr );
	edges->setLayoutMarginLeftAuto( true );
	edges->setPaddingPixelsRight( 8 );
	edges->setStyleSheetInlineProperty( "margin-top", "-3px" );
	ui->update( Milliseconds( 16 ) );

	EXPECT_STDSTREQ( "-3px",
					 edges->getPropertyString(
						 StyleSheetSpecification::instance()->getProperty( "margin-top" ), 0 ) );
	switchStyleSheet( ui, declaring );
	EXPECT_FALSE( edges->hasLayoutMarginLeftAuto() );
	EXPECT_NEAR( 2.f, edges->getPixelsPadding().Right, 0.01f );
	switchStyleSheet( ui, omitting );
	EXPECT_TRUE( edges->hasLayoutMarginLeftAuto() );
	EXPECT_NEAR( 8.f, edges->getPixelsPadding().Right, 0.01f );
	ui->setPixelDensity( 1.5f );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 8.f, edges->getPixelsPadding().Right, 0.01f );
	EXPECT_TRUE( edges->hasLayoutMarginLeftAuto() );
}

// An inline declaration set in code applies at once, unless a declaration that outranks it wins.
UTEST( ThemeSwitch, InlinePropertyFromCodeAppliesWhenItWins ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css( #ts_inline_b { padding-left: 3dp !important; } )css" );
	ui->loadLayoutFromString( R"xml(<vbox>
		<Widget id="ts_inline_a" layout_width="80dp" layout_height="20dp" />
		<Widget id="ts_inline_b" layout_width="80dp" layout_height="20dp" />
	</vbox>)xml" );
	auto* a = ui->find<UIWidget>( "ts_inline_a" );
	auto* b = ui->find<UIWidget>( "ts_inline_b" );
	ASSERT_TRUE( a != nullptr && b != nullptr );
	ui->update( Milliseconds( 16 ) );

	a->setStyleSheetInlineProperty( "padding-left", "7dp" );
	a->setStyleSheetInlineProperty( "width", "50dp" );
	EXPECT_NEAR( 7.f, a->getPadding().Left, 0.01f );
	EXPECT_NEAR( 50.f, a->getSize().getWidth(), 0.01f );
	b->setStyleSheetInlineProperty( "padding-left", "7dp" );
	EXPECT_NEAR( 3.f, b->getPadding().Left, 0.01f );
	// An !important inline declaration outranks it.
	b->setStyleSheetInlineProperty( "padding-left", "9dp !important" );
	EXPECT_NEAR( 9.f, b->getPadding().Left, 0.01f );

	// So does a rule of the widget's current state.
	ui->setStyleSheet( R"css( #ts_inline_a:selected { padding-right: 4dp !important; } )css" );
	a->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 4.f, a->getPadding().Right, 0.01f );
	a->setStyleSheetInlineProperty( "padding-right", "8dp" );
	EXPECT_NEAR( 4.f, a->getPadding().Right, 0.01f );
	a->popState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 8.f, a->getPadding().Right, 0.01f );
	// Out of that state, the rule does not keep it from applying.
	a->setStyleSheetInlineProperty( "padding-right", "6dp" );
	EXPECT_NEAR( 6.f, a->getPadding().Right, 0.01f );

	// A transition toward the state's value is over once the inline value wins.
	ui->setStyleSheet( R"css(
		#ts_inline_a { padding-top: 0dp; transition: padding-top 1s; }
		#ts_inline_a:selected { padding-top: 20dp; }
	)css" );
	ui->update( Milliseconds( 16 ) );
	a->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 300 ) );
	EXPECT_GT( a->getPadding().Top, 0.5f );
	EXPECT_LT( a->getPadding().Top, 19.5f );
	a->setStyleSheetInlineProperty( "padding-top", "7dp" );
	EXPECT_NEAR( 7.f, a->getPadding().Top, 0.01f );
	for ( int i = 0; i < 5; ++i )
		ui->update( Milliseconds( 400 ) );
	EXPECT_NEAR( 7.f, a->getPadding().Top, 0.01f );
}

// A theme's width: auto only changes the size policy; once no theme declares it, the widget's own
// layout size applies again, given in markup or in code.
UTEST( ThemeSwitch, AutoSizeLeavesWithItsTheme ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	const std::string declaring(
		R"css( #ts_auto_a, #ts_auto_b { width: auto; height: auto; } )css" );
	const std::string omitting( R"css( #ts_auto_a { background-color: #00ff00; } )css" );
	ui->setStyleSheet( omitting );
	ui->loadLayoutFromString( R"xml(<vbox>
		<Widget id="ts_auto_a" layout_width="80dp" layout_height="20dp" />
		<Widget id="ts_auto_b" />
	</vbox>)xml" );
	auto* a = ui->find<UIWidget>( "ts_auto_a" );
	auto* b = ui->find<UIWidget>( "ts_auto_b" );
	ASSERT_TRUE( a != nullptr && b != nullptr );
	b->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	b->setSize( 60, 30 );
	ui->update( Milliseconds( 16 ) );

	switchStyleSheet( ui, declaring );
	EXPECT_EQ( SizePolicy::WrapContent, a->getLayoutWidthPolicy() );
	EXPECT_EQ( SizePolicy::WrapContent, b->getLayoutHeightPolicy() );
	switchStyleSheet( ui, omitting );
	EXPECT_EQ( SizePolicy::Fixed, a->getLayoutWidthPolicy() );
	EXPECT_EQ( SizePolicy::Fixed, a->getLayoutHeightPolicy() );
	EXPECT_NEAR( 80.f, a->getSize().getWidth(), 0.01f );
	EXPECT_EQ( SizePolicy::Fixed, b->getLayoutWidthPolicy() );
	EXPECT_EQ( SizePolicy::Fixed, b->getLayoutHeightPolicy() );
	EXPECT_NEAR( 60.f, b->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 30.f, b->getSize().getHeight(), 0.01f );
}

// A layer's geometry and tint leave with the theme that declared them, also when the next theme
// declares an image for the same layer.
UTEST( ThemeSwitch, LayerGeometryLeavesWithItsTheme ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	const std::string sized( R"css( #ts_geom {
		background-image: rectangle(solid, red); background-size: 8px 8px;
		background-position-x: left; background-tint: #ff000080; } )css" );
	const std::string plain( R"css( #ts_geom { background-image: rectangle(solid, blue); } )css" );
	ui->setStyleSheet( sized );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_geom" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_geom" );
	ASSERT_TRUE( widget != nullptr );
	ui->update( Milliseconds( 16 ) );
	const auto* size = StyleSheetSpecification::instance()->getProperty( "background-size" );
	const auto* x = StyleSheetSpecification::instance()->getProperty( "background-position-x" );
	const auto* tint = StyleSheetSpecification::instance()->getProperty( "background-tint" );
	EXPECT_STDSTREQ( "8px 8px", widget->getPropertyString( size, 0 ) );

	switchStyleSheet( ui, plain );
	ASSERT_TRUE( widget->getBackground()->layerExists( 0 ) );
	EXPECT_STDSTREQ( "auto", widget->getPropertyString( size, 0 ) );
	EXPECT_STDSTREQ( "center", widget->getPropertyString( x, 0 ) );
	EXPECT_STDSTREQ( Color::White.toHexString(), widget->getPropertyString( tint, 0 ) );
}

// A parenthesis inside a quoted light-dark() or var() argument does not end the function.
UTEST( ThemeSwitch, QuotedParenthesisStaysInsideItsFunction ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setColorSchemePreference( ColorSchemePreference::Light );
	ui->setStyleSheet( R"css(
		:root { --label: "From (var)"; }
		#ts_ld { text: light-dark("A)B", "C(D"); }
		#ts_var { text: var(--label); }
		#ts_fallback { text: var(--missing, "E)F"); }
		#ts_chain { --b: "Chained"; --a: var(--b, ")"); text: var(--a); }
		#ts_literal { --accent: red; text: light-dark("Use var(--accent)", "Dark"); }
		#ts_literal_ld { text: "Say light-dark(a, b)"; }
		#ts_literal_both { --accent: red; text: light-dark("Use var(--accent)", var(--accent)); }
		#ts_literal_fallback { --accent: red; text: var(--missing, "var(--accent)"); }
		#ts_comma_fallback { text: light-dark(var(--missing, "A,B"), "Dark"); }
		#ts_escaped { text: "Bob's \"file\""; }
		#ts_escaped_ld { text: light-dark("Bob's \"file\"", "Dark"); }
		#ts_hex_ld { text: light-dark("A\20 B", "Dark"); }
		#ts_hex { text: "A\20 B"; }
	)css" );
	ui->loadLayoutFromString( R"xml(<vbox>
		<TextView id="ts_ld" /><TextView id="ts_var" /><TextView id="ts_fallback" />
		<TextView id="ts_chain" /><TextView id="ts_literal" /><TextView id="ts_literal_ld" />
		<TextView id="ts_literal_both" /><TextView id="ts_literal_fallback" />
		<TextView id="ts_comma_fallback" /><TextView id="ts_escaped" />
		<TextView id="ts_escaped_ld" /><TextView id="ts_code_text" />
		<TextView id="ts_hex_ld" /><TextView id="ts_hex" />
	</vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "A)B", ui->find<UITextView>( "ts_ld" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "From (var)", ui->find<UITextView>( "ts_var" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "E)F", ui->find<UITextView>( "ts_fallback" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "Chained", ui->find<UITextView>( "ts_chain" )->getText().toUtf8() );
	// Function names inside a string are text.
	EXPECT_STDSTREQ( "Use var(--accent)",
					 ui->find<UITextView>( "ts_literal" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "Say light-dark(a, b)",
					 ui->find<UITextView>( "ts_literal_ld" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "Use var(--accent)",
					 ui->find<UITextView>( "ts_literal_both" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "var(--accent)",
					 ui->find<UITextView>( "ts_literal_fallback" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "A,B", ui->find<UITextView>( "ts_comma_fallback" )->getText().toUtf8() );
	// Escaped quotes inside a string are its text.
	EXPECT_STDSTREQ( "Bob's \"file\"", ui->find<UITextView>( "ts_escaped" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "Bob's \"file\"",
					 ui->find<UITextView>( "ts_escaped_ld" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "A B", ui->find<UITextView>( "ts_hex" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "A B", ui->find<UITextView>( "ts_hex_ld" )->getText().toUtf8() );
	ui->setColorSchemePreference( ColorSchemePreference::Dark );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "C(D", ui->find<UITextView>( "ts_ld" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "Dark", ui->find<UITextView>( "ts_comma_fallback" )->getText().toUtf8() );

	// Text the application set comes back as it was, never read as CSS.
	auto* codeText = ui->find<UITextView>( "ts_code_text" );
	for ( const char* text : { "var(--missing, literal)", "\"quoted\"", "Bob's \"file\"" } ) {
		codeText->setText( text );
		switchStyleSheet( ui, "#ts_code_text { text: \"Theme\"; }" );
		EXPECT_STDSTREQ( "Theme", codeText->getText().toUtf8() );
		switchStyleSheet( ui, "#ts_code_text { }" );
		EXPECT_STDSTREQ( text, codeText->getText().toUtf8() );
	}
}

// A size the widget was given in pixels comes back in pixels after a theme that set another one
// leaves, and stays in pixels when the density changes afterwards.
UTEST( ThemeSwitch, PixelSizeComesBackInPixels ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( "#other { opacity: 0.1; }" );
	ui->setPixelDensity( 1.5f );
	ui->update( Milliseconds( 16 ) );
	UIWidget* widget = nullptr;
	{
		auto context = ui->makeCurrent();
		widget = ui->loadLayoutFromString( R"xml(<Widget id="ts_px" />)xml" )->asType<UIWidget>();
		widget->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		widget->setPixelsSize( 31, 41 );
	}
	// A theme that sets only the width, in dp, leaves the height in pixels.
	UIWidget* other = nullptr;
	{
		auto context = ui->makeCurrent();
		other = ui->loadLayoutFromString( R"xml(<Widget id="ts_dpw" />)xml" )->asType<UIWidget>();
		other->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		other->setPixelsSize( 31, 41 );
	}
	ui->update( Milliseconds( 16 ) );

	switchStyleSheet( ui, "#ts_px { width: 53px; height: 55px; } #ts_dpw { width: 20dp; }" );
	EXPECT_EQ( 53.f, widget->getPixelsSize().getWidth() );
	EXPECT_EQ( 55.f, widget->getPixelsSize().getHeight() );
	switchStyleSheet( ui, "#other { opacity: 0.3; }" );
	EXPECT_EQ( 31.f, widget->getPixelsSize().getWidth() );
	EXPECT_EQ( 41.f, widget->getPixelsSize().getHeight() );
	ui->setPixelDensity( 2.f );
	ui->update( Milliseconds( 16 ) );
	EXPECT_EQ( 31.f, widget->getPixelsSize().getWidth() );
	EXPECT_EQ( 41.f, widget->getPixelsSize().getHeight() );
	EXPECT_EQ( 41.f, other->getPixelsSize().getHeight() );
}

// A size switched between px and dp takes the new unit, also when both round to the same dp, and
// width: auto stays auto at any density.
UTEST( ThemeSwitch, SizeTakesTheUnitOfTheNewTheme ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setPixelDensity( 1.5f );
	ui->setStyleSheet( "#ts_unit { width: 29px; height: 10dp; } #ts_auto { width: 80px; }" );
	UIWidget* unit = nullptr;
	UIWidget* automatic = nullptr;
	{
		auto context = ui->makeCurrent();
		ui->loadLayoutFromString( R"xml(<vbox>
			<Widget id="ts_unit" /><Widget id="ts_auto" lh="10dp"><Widget lw="40dp" lh="5dp" /></Widget>
		</vbox>)xml" );
		unit = ui->find<UIWidget>( "ts_unit" );
		automatic = ui->find<UIWidget>( "ts_auto" );
	}
	ui->update( Milliseconds( 16 ) );
	EXPECT_EQ( 29.f, unit->getPixelsSize().getWidth() );
	EXPECT_EQ( 80.f, automatic->getPixelsSize().getWidth() );

	switchStyleSheet( ui, "#ts_unit { width: 20dp; height: 10dp; } #ts_auto { width: auto; }" );
	EXPECT_EQ( 30.f, unit->getPixelsSize().getWidth() );
	EXPECT_EQ( SizePolicy::WrapContent, automatic->getLayoutWidthPolicy() );
	ui->setPixelDensity( 2.f );
	ui->update( Milliseconds( 16 ) );
	EXPECT_EQ( 40.f, unit->getPixelsSize().getWidth() );
	EXPECT_EQ( SizePolicy::WrapContent, automatic->getLayoutWidthPolicy() );
}

// Inline shorthands and layered values set in code apply whole: every edge, every layer.
UTEST( ThemeSwitch, InlineShorthandsAndLayersApplyWhole ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css( #ts_whole {
		background-image: rectangle(solid, red), rectangle(solid, blue); } )css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_whole" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_whole" );
	ASSERT_TRUE( widget != nullptr );
	ui->update( Milliseconds( 16 ) );
	widget->setStyleSheetInlineProperty( "padding", "7dp" );
	EXPECT_NEAR( 7.f, widget->getPadding().Left, 0.01f );
	EXPECT_NEAR( 7.f, widget->getPadding().Top, 0.01f );
	EXPECT_NEAR( 7.f, widget->getPadding().Right, 0.01f );
	EXPECT_NEAR( 7.f, widget->getPadding().Bottom, 0.01f );
	widget->setStyleSheetInlineProperty( "background-size", "10dp 12dp, 20dp 24dp" );
	const auto* size = StyleSheetSpecification::instance()->getProperty( "background-size" );
	EXPECT_STDSTREQ( "10dp 12dp", widget->getPropertyString( size, 0 ) );
	EXPECT_STDSTREQ( "20dp 24dp", widget->getPropertyString( size, 1 ) );
	// A shorter list leaves the rest at their initial value.
	widget->setStyleSheetInlineProperty( "background-size", "auto" );
	EXPECT_STDSTREQ( "auto", widget->getPropertyString( size, 0 ) );
	EXPECT_STDSTREQ( "auto", widget->getPropertyString( size, 1 ) );
}

// A shorter list of layer values leaves the layers past it at their initial value, which for an
// HTML element's repeat is to repeat.
UTEST( ThemeSwitch, ShorterLayerListResetsTheRest ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	const std::string images( "background-image: rectangle(solid, red), rectangle(solid, blue);" );
	ui->setStyleSheet( "#ts_short { " + images + " background-size: 10dp 12dp, 20dp 24dp; }" +
					   "#ts_html { background-image: rectangle(solid, red); "
					   "background-repeat: repeat-x; }" );
	ui->loadLayoutFromString( Tools::HTMLFormatter::HTMLtoXML( R"html(<html><body>
		<div id="ts_short" style="width: 80px; height: 20px"></div>
		<div id="ts_html" style="width: 80px; height: 20px"></div>
	</body></html>)html" ) );
	auto* shorter = ui->getRoot()->querySelector( "#ts_short" );
	auto* html = ui->getRoot()->querySelector( "#ts_html" );
	ASSERT_TRUE( shorter != nullptr && html != nullptr );
	ui->update( Milliseconds( 16 ) );
	const auto* size = StyleSheetSpecification::instance()->getProperty( "background-size" );
	const auto* repeat = StyleSheetSpecification::instance()->getProperty( "background-repeat" );
	EXPECT_STDSTREQ( "20dp 24dp", shorter->getPropertyString( size, 1 ) );
	EXPECT_STDSTREQ( "repeat-x", html->getPropertyString( repeat, 0 ) );

	switchStyleSheet( ui, "#ts_short { " + images + " background-size: auto; }" +
							  "#ts_html { background-image: rectangle(solid, red); }" );
	EXPECT_STDSTREQ( "auto", shorter->getPropertyString( size, 0 ) );
	EXPECT_STDSTREQ( "auto", shorter->getPropertyString( size, 1 ) );
	EXPECT_STDSTREQ( "repeat", html->getPropertyString( repeat, 0 ) );

	// The same declaration, its variable now holding fewer layers.
	const std::string repeats = images + " background-repeat: var(--repeats);";
	switchStyleSheet( ui, "#ts_short { --repeats: repeat-x, repeat-y; " + repeats + " }" );
	EXPECT_STDSTREQ( "repeat-y", shorter->getPropertyString( repeat, 1 ) );
	switchStyleSheet( ui, "#ts_short { --repeats: repeat-x; " + repeats + " }" );
	EXPECT_STDSTREQ( "repeat-x", shorter->getPropertyString( repeat, 0 ) );
	EXPECT_STDSTREQ( "repeat", shorter->getPropertyString( repeat, 1 ) );

	// A declaration and its variable that both leave: every layer it reached goes back.
	const auto* positionX =
		StyleSheetSpecification::instance()->getProperty( "background-position-x" );
	switchStyleSheet( ui, "#ts_short { --positions: 3dp, 9dp; " + images +
							  " background-position-x: var(--positions); }" );
	EXPECT_STDSTREQ( "9dp", shorter->getPropertyString( positionX, 1 ) );
	switchStyleSheet( ui, "#ts_short { " + images + " }" );
	EXPECT_STDSTREQ( positionX->getDefaultValue(), shorter->getPropertyString( positionX, 1 ) );

	// A layer no theme reached keeps the value the application gave it.
	shorter->setBackgroundPositionX( "9dp", 1 );
	switchStyleSheet( ui, "#ts_short { " + images + " background-position-x: 3dp; }" );
	switchStyleSheet( ui, "#ts_short { " + images + " background-position-x: 4dp; }" );
	EXPECT_STDSTREQ( "4dp", shorter->getPropertyString( positionX, 0 ) );
	EXPECT_STDSTREQ( "9dp", shorter->getPropertyString( positionX, 1 ) );
}

// An edge a logical declaration claimed comes back in the unit it was given in.
UTEST( ThemeSwitch, LogicalEdgeGivesBackPixels ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_logical" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_logical" );
	ASSERT_TRUE( widget != nullptr );
	widget->setPaddingPixelsLeft( 6 );
	switchStyleSheet( ui, "#ts_logical { padding-inline-start: 20dp; }" );
	EXPECT_NEAR( 20.f, widget->getPixelsPadding().Left, 0.01f );
	switchStyleSheet( ui, "#ts_logical { }" );
	EXPECT_NEAR( 6.f, widget->getPixelsPadding().Left, 0.01f );
	ui->setPixelDensity( 2.f );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 6.f, widget->getPixelsPadding().Left, 0.01f );

	// A physical rule that leaves while a logical one holds the edge hands back the widget's own
	// value, which the edge gets once the logical rule leaves too.
	ui->setPixelDensity( 1.f );
	ui->update( Milliseconds( 16 ) );
	widget->setPaddingPixelsLeft( 4 );
	switchStyleSheet( ui, "#ts_logical { padding-left: 10dp; }" );
	EXPECT_NEAR( 10.f, widget->getPixelsPadding().Left, 0.01f );
	switchStyleSheet( ui, "#ts_logical { padding-left: 10dp; padding-inline-start: 20dp; }" );
	EXPECT_NEAR( 20.f, widget->getPixelsPadding().Left, 0.01f );
	switchStyleSheet( ui, "#ts_logical { padding-inline-start: 20dp; }" );
	EXPECT_NEAR( 20.f, widget->getPixelsPadding().Left, 0.01f );
	switchStyleSheet( ui, "#ts_logical { }" );
	EXPECT_NEAR( 4.f, widget->getPixelsPadding().Left, 0.01f );

	// A physical rule that arrives while a logical one holds the edge finds the widget's own
	// value under it, not the logical one's.
	switchStyleSheet( ui, "#ts_logical { padding-inline-start: 20dp !important; }" );
	EXPECT_NEAR( 20.f, widget->getPixelsPadding().Left, 0.01f );
	switchStyleSheet(
		ui, "#ts_logical { padding-inline-start: 20dp !important; padding-left: 30dp; }" );
	EXPECT_NEAR( 20.f, widget->getPixelsPadding().Left, 0.01f );
	switchStyleSheet( ui, "#ts_logical { }" );
	EXPECT_NEAR( 4.f, widget->getPixelsPadding().Left, 0.01f );
}

// A widget hidden from code is hidden again once the theme that showed it leaves.
UTEST( ThemeSwitch, VisibilityLeavesWithItsTheme ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_visibility" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_visibility" );
	ASSERT_TRUE( widget != nullptr );
	widget->setVisible( false );
	switchStyleSheet( ui, "#ts_visibility { visibility: visible; }" );
	EXPECT_TRUE( widget->isVisible() );
	switchStyleSheet( ui, "#ts_visibility { }" );
	EXPECT_FALSE( widget->isVisible() );

	// Both properties hide the widget: it was visible before either.
	widget->setVisible( true );
	switchStyleSheet( ui, "#ts_visibility { visible: false; visibility: hidden; }" );
	EXPECT_FALSE( widget->isVisible() );
	switchStyleSheet( ui, "#ts_visibility { }" );
	EXPECT_TRUE( widget->isVisible() );

	// One property hides it, then the other: the second theme's rule holds.
	switchStyleSheet( ui, "#ts_visibility { visibility: hidden; }" );
	EXPECT_FALSE( widget->isVisible() );
	switchStyleSheet( ui, "#ts_visibility { visible: false; }" );
	EXPECT_FALSE( widget->isVisible() );
	switchStyleSheet( ui, "#ts_visibility { visible: true; }" );
	switchStyleSheet( ui, "#ts_visibility { visibility: hidden; }" );
	EXPECT_FALSE( widget->isVisible() );
	switchStyleSheet( ui, "#ts_visibility { }" );
	EXPECT_TRUE( widget->isVisible() );
}

// An inline list replaces the one before it, wins over a rule as an inline declaration does, and
// an inherited value reaches the children at once.
UTEST( ThemeSwitch, InlineListsAndInheritedValuesApply ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ts_list { background-repeat: repeat-x; }
		#ts_parent { color: white; }
	)css" );
	ui->loadLayoutFromString( R"xml(<vbox>
		<Widget id="ts_list" layout_width="80dp" layout_height="20dp" />
		<vbox id="ts_parent"><TextView id="ts_child" text="x" /></vbox>
	</vbox>)xml" );
	auto* list = ui->find<UIWidget>( "ts_list" );
	auto* parent = ui->find<UIWidget>( "ts_parent" );
	auto* child = ui->find<UITextView>( "ts_child" );
	ASSERT_TRUE( list != nullptr && parent != nullptr && child != nullptr );
	ui->update( Milliseconds( 16 ) );
	const auto* image = StyleSheetSpecification::instance()->getProperty( "background-image" );
	const auto* repeat = StyleSheetSpecification::instance()->getProperty( "background-repeat" );

	list->setStyleSheetInlineProperty( "background-image",
									   "rectangle(solid, red), rectangle(solid, blue)" );
	EXPECT_TRUE( list->getBackground()->layerExists( 1 ) );
	list->setStyleSheetInlineProperty( "background-image", "rectangle(solid, red)" );
	EXPECT_FALSE( list->getBackground()->layerExists( 1 ) );
	EXPECT_STDSTREQ( "rectangle(solid, red)", list->getUIStyle()
												  ->getElementStyle()
												  ->getPropertyById( image->getPropertyId() )
												  ->getValue() );

	list->setStyleSheetInlineProperty( "background-repeat", "repeat-y" );
	EXPECT_STDSTREQ( "repeat-y", list->getPropertyString( repeat, 0 ) );

	EXPECT_TRUE( Color::White == child->getFontColor() );
	parent->setStyleSheetInlineProperty( "color", "red" );
	EXPECT_TRUE( Color::Red == child->getFontColor() );
	// inherit takes the parent's value.
	child->setStyleSheetInlineProperty( "color", "blue" );
	EXPECT_TRUE( Color::Blue == child->getFontColor() );
	child->setStyleSheetInlineProperty( "color", "inherit" );
	EXPECT_TRUE( Color::Red == child->getFontColor() );
	// And keeps taking it.
	parent->setStyleSheetInlineProperty( "color", "lime" );
	EXPECT_TRUE( Color( 0, 255, 0, 255 ) == child->getFontColor() );

	// A direction that inherits follows the parent's as it changes.
	parent->setStyleSheetInlineProperty( "direction", "ltr" );
	child->setStyleSheetInlineProperty( "direction", "inherit" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_FALSE( child->isRTL() );
	parent->setStyleSheetInlineProperty( "direction", "rtl" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_TRUE( child->isRTL() );
}

// A theme that touches only the other axis leaves a width given in pixels in pixels.
UTEST( ThemeSwitch, OtherAxisMinimumKeepsPixelWidth ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	UIWidget* widget = nullptr;
	{
		auto context = ui->makeCurrent();
		widget = ui->loadLayoutFromString( R"xml(<Widget id="ts_axis" />)xml" )->asType<UIWidget>();
		widget->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		widget->setPixelsSize( 41, 10 );
	}
	switchStyleSheet( ui, "#ts_axis { min-height: 30dp; }" );
	EXPECT_EQ( 30.f, widget->getPixelsSize().getHeight() );
	ui->setPixelDensity( 2.f );
	ui->update( Milliseconds( 16 ) );
	EXPECT_EQ( 41.f, widget->getPixelsSize().getWidth() );

	// A pixel minimum one pixel over a pixel width that rounds to the same dp still widens it.
	{
		auto context = ui->makeCurrent();
		widget->setPixelsSize( 101, 60 );
	}
	switchStyleSheet( ui, "#ts_axis { min-width: 102px; }" );
	EXPECT_EQ( 102.f, widget->getPixelsSize().getWidth() );
}

// A pixel more is a size change for the children, even where it rounds to the same dp.
UTEST( ThemeSwitch, PixelWidthChangeReachesTheChildren ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setPixelDensity( 2.f );
	ui->update( Milliseconds( 16 ) );
	ui->setStyleSheet( "#ts_parent_px { width: 15px; height: 10dp; }" );
	UIWidget* parent = nullptr;
	{
		auto context = ui->makeCurrent();
		parent =
			ui->loadLayoutFromString( R"xml(<Widget id="ts_parent_px"><Widget /></Widget>)xml" )
				->asType<UIWidget>();
	}
	ui->update( Milliseconds( 16 ) );
	parent->enableReportSizeChangeToChildren();
	int changes = 0;
	parent->getFirstChild()->on( Event::OnParentSizeChange, [&]( const Event* ) { ++changes; } );
	EXPECT_EQ( 15.f, parent->getPixelsSize().getWidth() );
	switchStyleSheet( ui, "#ts_parent_px { width: 16px; height: 10dp; }" );
	EXPECT_EQ( 16.f, parent->getPixelsSize().getWidth() );
	EXPECT_EQ( 1, changes );
}

// Layers a state added go with the state, their other properties too, which bring none back.
UTEST( ThemeSwitch, StateLayersLeaveWhole ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ts_state_layers:selected {
			background-image: rectangle(solid, red), rectangle(solid, blue);
			background-size: 10dp 12dp, 20dp 24dp;
		}
	)css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_state_layers" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_state_layers" );
	ASSERT_TRUE( widget != nullptr );
	ui->update( Milliseconds( 16 ) );
	widget->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	ASSERT_TRUE( widget->getBackground()->layerExists( 1 ) );
	widget->popState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_FALSE( widget->getBackground()->layerExists( 1 ) );
}

// A minimum set from code stays the code's after a theme's minimum leaves: setting it again works.
UTEST( ThemeSwitch, CodeMinimumStaysTheCodes ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	UIWidget* widget =
		ui->loadLayoutFromString( R"xml(<Widget id="ts_code_min" />)xml" )->asType<UIWidget>();
	widget->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	widget->setSize( 30, 10 );
	widget->setMinWidth( 20 );
	switchStyleSheet( ui, "#ts_code_min { min-width: 40dp; }" );
	EXPECT_NEAR( 40.f, widget->getSize().getWidth(), 0.01f );
	switchStyleSheet( ui, "#ts_code_min { }" );
	widget->setMinWidth( 5 );
	widget->setSize( 10, 10 );
	EXPECT_NEAR( 10.f, widget->getSize().getWidth(), 0.01f );
}

// A state's value that left is no longer the widget's: the value the application set after it is.
UTEST( ThemeSwitch, OwnValueAfterAStateLeft ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( "#ts_state_alpha:selected { opacity: 0.8; }" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_state_alpha" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_state_alpha" );
	ASSERT_TRUE( widget != nullptr );
	ui->update( Milliseconds( 16 ) );
	widget->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	widget->popState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	widget->setAlpha( 127.5f );
	switchStyleSheet( ui, "#ts_state_alpha { opacity: 0.25; }" );
	EXPECT_NEAR( 0.25f, widget->getAlpha() / 255.f, 0.01f );
	switchStyleSheet( ui, "#ts_state_alpha { }" );
	EXPECT_NEAR( 0.5f, widget->getAlpha() / 255.f, 0.01f );
}

// An owner that stretches a part along one axis in pixels leaves the other in dp: a scroll bar
// keeps a thickness that follows the scale. A size given in pixels from code is in pixels on both
// axes, even one that does not change.
UTEST( ThemeSwitch, StretchedPartKeepsItsThicknessUnit ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( "ScrollBar { min-width: 16dp; min-height: 16dp; }" );
	ui->loadLayoutFromString( R"xml(<vbox>
		<Widget id="ts_unit" layout_width="16dp" layout_height="20dp" />
		<ListBox id="ts_unit_list" layout_width="120dp" layout_height="60dp" />
	</vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_unit" );
	auto* list = ui->find<UIListBox>( "ts_unit_list" );
	ASSERT_TRUE( widget != nullptr && list != nullptr );
	for ( int i = 0; i < 20; ++i )
		list->addListBoxItem( "Item " + String::toString( i ) );
	ui->update( Milliseconds( 16 ) );
	ui->setPixelDensity( 1.5f );
	ui->update( Milliseconds( 16 ) );
	EXPECT_EQ( 24.f, widget->getPixelsSize().getWidth() );
	{
		auto context = ui->makeCurrent();
		widget->setPixelsSize( widget->getPixelsSize().getWidth(), 45 );
	}
	EXPECT_EQ( 45.f, widget->getPixelsSize().getHeight() );
	EXPECT_EQ( 24.f, list->getVerticalScrollBar()->getPixelsSize().getWidth() );
	ui->setPixelDensity( 1.f );
	ui->update( Milliseconds( 16 ) );
	EXPECT_EQ( 24.f, widget->getPixelsSize().getWidth() );
	EXPECT_EQ( 45.f, widget->getPixelsSize().getHeight() );
	EXPECT_EQ( 16.f, list->getVerticalScrollBar()->getPixelsSize().getWidth() );
}

// Between inline declarations of a physical and a logical edge, the later one wins, as in a rule.
UTEST( ThemeSwitch, LaterInlineEdgeWins ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString( R"xml(<vbox><Widget id="ts_inline_edge" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_inline_edge" );
	ASSERT_TRUE( widget != nullptr );
	widget->setStyleSheetInlineProperty( "padding-left", "20dp" );
	widget->setStyleSheetInlineProperty( "padding-inline-start", "10dp" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 10.f, widget->getPixelsPadding().Left, 0.01f );
	widget->setStyleSheetInlineProperty( "padding-left", "30dp" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 30.f, widget->getPixelsPadding().Left, 0.01f );
}

// A layer an inline list removes stays removed while a transition ran on it.
UTEST( ThemeSwitch, InlineShorterListStopsTheLayersTransitions ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ts_inline_tr {
			background-image: rectangle(solid, red), rectangle(solid, blue);
			background-tint: white, white;
			transition: background-tint 1s;
		}
		#ts_inline_tr:selected { background-tint: white, red; }
	)css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_inline_tr" layout_width="40dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_inline_tr" );
	ASSERT_TRUE( widget != nullptr );
	ui->update( Milliseconds( 16 ) );
	ASSERT_TRUE( widget->getBackground()->layerExists( 1 ) );
	widget->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 100 ) );
	widget->setStyleSheetInlineProperty( "background-image", "rectangle(solid, red)" );
	EXPECT_FALSE( widget->getBackground()->layerExists( 1 ) );
	ui->update( Milliseconds( 100 ) );
	EXPECT_FALSE( widget->getBackground()->layerExists( 1 ) );
}

// A state that sets a width leaves a widget that matched its parent matching it again.
UTEST( ThemeSwitch, StateWidthGivesBackTheSizePolicy ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( "#ts_state_w:selected { width: 40px; }" );
	ui->loadLayoutFromString( R"xml(<vbox id="ts_state_parent" layout_width="200dp">
		<Widget id="ts_state_w" layout_width="match_parent" layout_height="20dp" />
	</vbox>)xml" );
	auto* parent = ui->find<UIWidget>( "ts_state_parent" );
	auto* widget = ui->find<UIWidget>( "ts_state_w" );
	ASSERT_TRUE( parent != nullptr && widget != nullptr );
	ui->update( Milliseconds( 16 ) );
	EXPECT_EQ( 200.f, widget->getPixelsSize().getWidth() );
	widget->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_EQ( 40.f, widget->getPixelsSize().getWidth() );
	widget->popState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_TRUE( SizePolicy::MatchParent == widget->getLayoutWidthPolicy() );
	parent->setSize( 300, parent->getSize().getHeight() );
	ui->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, widget->getPixelsSize().getWidth() );
}

// A child whose value was inherited from a theme's rule, when its own rule came, inherits again
// once both go: not the old theme's value.
UTEST( ThemeSwitch, InheritedBaseValueFollowsTheParent ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( "#ts_inh_parent { }" );
	ui->loadLayoutFromString( R"xml(<vbox id="ts_inh_parent">
		<TextView id="ts_inh_child" text="Child" />
	</vbox>)xml" );
	auto* parent = ui->find<UIWidget>( "ts_inh_parent" );
	auto* child = ui->find<UITextView>( "ts_inh_child" );
	ASSERT_TRUE( parent != nullptr && child != nullptr );
	ui->update( Milliseconds( 16 ) );
	const Color original = child->getFontColor();
	ASSERT_FALSE( Color::Red == original );
	switchStyleSheet( ui, "#ts_inh_parent { color: red; }" );
	EXPECT_TRUE( Color::Red == child->getFontColor() );
	switchStyleSheet( ui, "#ts_inh_parent { color: red; } #ts_inh_child { color: blue; }" );
	EXPECT_TRUE( Color::Blue == child->getFontColor() );
	switchStyleSheet( ui, "#ts_inh_parent { }" );
	EXPECT_TRUE( original == child->getFontColor() );
	(void)parent;
}

// Text that inherited its font from a container of the old theme, which has no font of its own,
// gets its font back, at any depth.
UTEST( ThemeSwitch, InheritedFontLeavesWithItsTheme ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( "#ts_font { }" );
	ui->loadLayoutFromString( R"xml(<vbox id="ts_font">
		<TextView id="ts_font_text" text="Text" />
		<PushButton id="ts_font_button" text="Button" />
		<hbox><TextView id="ts_font_deep" text="Deep" /></hbox>
	</vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* text = ui->find<UITextView>( "ts_font_text" );
	auto* button = ui->find<UIPushButton>( "ts_font_button" );
	auto* deep = ui->find<UITextView>( "ts_font_deep" );
	ASSERT_TRUE( text != nullptr && button != nullptr && deep != nullptr );
	Font* original = text->getFont();
	ASSERT_TRUE( original != nullptr );

	switchStyleSheet( ui, "#ts_font { font-family: monospace; }" );
	ASSERT_TRUE( text->getFont() != original );
	EXPECT_TRUE( button->getTextView()->getFont() == text->getFont() );
	EXPECT_TRUE( deep->getFont() == text->getFont() );

	switchStyleSheet( ui, "#ts_font { }" );
	EXPECT_TRUE( text->getFont() == original );
	EXPECT_TRUE( button->getTextView()->getFont() == original );
	EXPECT_TRUE( deep->getFont() == original );

	// Also text that was loaded under the theme that declares the font.
	switchStyleSheet( ui, "#ts_font2 { font-family: monospace; }" );
	ui->loadLayoutFromString(
		R"xml(<vbox id="ts_font2"><TextView id="ts_font_late" text="Late" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* late = ui->find<UITextView>( "ts_font_late" );
	ASSERT_TRUE( late != nullptr );
	ASSERT_TRUE( late->getFont() != original );
	switchStyleSheet( ui, "#ts_font2 { }" );
	EXPECT_TRUE( late->getFont() == original );
}

// A placeholder resolves its font family as any text does: by generic name, from a list, and
// keeping the font it has when the system lacks the family.
UTEST( UITextInput, HintFontFamilyResolvesAsFontFamily ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#hf_missing, #hf_edit_missing { hint-font-family: "A family no system has"; }
		#hf_list, #hf_edit_list { hint-font-family: "A family no system has", monospace; }
		#hf_mono { font-family: monospace; }
	)css" );
	ui->loadLayoutFromString( R"xml(<vbox>
		<TextInput id="hf_missing" hint="Hint" />
		<TextInput id="hf_list" hint="Hint" />
		<TextEdit id="hf_edit_missing" hint="Hint" />
		<TextEdit id="hf_edit_list" hint="Hint" />
		<TextView id="hf_mono" text="Text" />
	</vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	Font* mono = ui->find<UITextView>( "hf_mono" )->getFont();
	ASSERT_TRUE( mono != nullptr );
	EXPECT_TRUE( ui->find<UITextInput>( "hf_missing" )->getHintFont() != nullptr );
	EXPECT_TRUE( ui->find<UITextInput>( "hf_list" )->getHintFont() == mono );
	EXPECT_TRUE( ui->find<UITextEdit>( "hf_edit_missing" )->getHintFont() != nullptr );
	EXPECT_TRUE( ui->find<UITextEdit>( "hf_edit_list" )->getHintFont() == mono );
}

UTEST( ThemeSwitch, RunningTransitionDoesNotOutliveTheTheme ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ts_fade { background-color: #000000; transition: background-color 1s; }
		#ts_fade.on { background-color: #ff0000; }
	)css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_fade" layout_width="20dp" layout_height="20dp" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* fade = ui->find<UIWidget>( "ts_fade" );
	ASSERT_TRUE( fade != nullptr );
	// A transition toward red is under way when the theme changes.
	fade->addClass( "on" );
	ui->update( Milliseconds( 100 ) );
	ui->update( Milliseconds( 100 ) );
	const Color midway = fade->getBackgroundColor();
	EXPECT_GT( (int)midway.r, 0 );
	EXPECT_LT( (int)midway.r, 255 );

	switchStyleSheet( ui, R"css(
		#ts_fade { background-color: #0000ff; transition: background-color 1s; }
	)css" );
	EXPECT_TRUE( fade->getBackgroundColor() == Color( "#0000ff" ) );
	// Once the old transition would have finished, the new theme's color must still hold.
	for ( int i = 0; i < 15; i++ )
		ui->update( Milliseconds( 100 ) );
	EXPECT_TRUE( fade->getBackgroundColor() == Color( "#0000ff" ) );
}

// A minimum size that shrinks takes back only the size it gave: sizes set by the application or
// declared by the style stay.
// A bar a minimum made thicker goes back to its own thickness once no rule sets a minimum.
UTEST( ThemeSwitch, ScrollBarLosesAMinimumItNoLongerHas ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( "#ts_lost { }" );
	UIScrollBar* bar = UIScrollBar::NewVertical();
	bar->setId( "ts_lost" );
	bar->setParent( ui->getRoot() );
	bar->setSize( 8, 120 );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 8.f, bar->getSize().getWidth(), 0.01f );
	switchStyleSheet( ui, "#ts_lost { min-width: 24dp; }" );
	EXPECT_NEAR( 24.f, bar->getSize().getWidth(), 0.01f );
	switchStyleSheet( ui, "#ts_lost { }" );
	EXPECT_NEAR( 8.f, bar->getSize().getWidth(), 0.01f );

	// Its step buttons too.
	const Sizef button( bar->getButtonUp()->getSize() );
	switchStyleSheet(
		ui, "ScrollBar::btnup, ScrollBar::btndown { min-width: 18dp; min-height: 18dp; }" );
	EXPECT_NEAR( 18.f, bar->getButtonUp()->getSize().getHeight(), 0.01f );
	EXPECT_NEAR( 18.f, bar->getButtonDown()->getSize().getHeight(), 0.01f );
	switchStyleSheet( ui, "#ts_lost { }" );
	EXPECT_NEAR( button.getWidth(), bar->getButtonUp()->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( button.getHeight(), bar->getButtonUp()->getSize().getHeight(), 0.01f );
	EXPECT_NEAR( button.getHeight(), bar->getButtonDown()->getSize().getHeight(), 0.01f );
}

UTEST( ThemeSwitch, ShrinkingMinimumKeepsSizesItDidNotGive ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	const auto sheet = []( int minimum ) {
		return String::format( R"css(
			#ts_sized { min-width: %ddp; }
			#ts_bar { width: 24dp; min-width: %ddp; }
			#ts_given { min-width: %ddp; }
			#ts_early { min-width: %ddp; }
			Slider::hbutton { min-width: 10dp; min-height: %ddp; }
		)css",
							   minimum, minimum, minimum * 2 / 5, minimum * 2 / 5, minimum );
	};
	ui->setStyleSheet( sheet( 40 ) );
	UIWidget* sized = UIWidget::New();
	sized->setId( "ts_sized" );
	sized->setParent( ui->getRoot() );
	sized->setSize( 40, 20 );
	// Made thicker by the application than its minimum.
	UIScrollBar* given = UIScrollBar::NewVertical();
	given->setId( "ts_given" );
	given->setParent( ui->getRoot() );
	// Sized by the application before any style applies to it.
	UIScrollBar* early = UIScrollBar::NewVertical();
	early->setSize( 26, 120 );
	early->setId( "ts_early" );
	early->setParent( ui->getRoot() );
	UIScrollBar* bar = UIScrollBar::NewVertical();
	bar->setId( "ts_bar" );
	bar->setParent( ui->getRoot() );
	bar->setSize( bar->getSize().getWidth(), 120 );
	UISlider* slider = UISlider::NewHorizontal();
	slider->setParent( ui->getRoot() );
	slider->setSize( 100, slider->getSize().getHeight() );
	slider->setMinHeight( 44 );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 40.f, sized->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 40.f, bar->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 44.f, slider->getSize().getHeight(), 0.01f );
	EXPECT_NEAR( 16.f, given->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 26.f, early->getSize().getWidth(), 0.01f );
	given->setSize( 26, 120 );
	ui->update( Milliseconds( 16 ) );

	switchStyleSheet( ui, sheet( 12 ) );
	EXPECT_NEAR( 26.f, given->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 26.f, early->getSize().getWidth(), 0.01f );
	// Set by the application to what happened to be the old minimum.
	EXPECT_NEAR( 40.f, sized->getSize().getWidth(), 0.01f );
	// Declared by the style, above the new minimum.
	EXPECT_NEAR( 24.f, bar->getSize().getWidth(), 0.01f );
	// A minimum the application set, above the thumb's.
	EXPECT_NEAR( 44.f, slider->getSize().getHeight(), 0.01f );
}

UTEST( ThemeSwitch, ScrollBarAndThumbThinWithTheTheme ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	const auto sheet = []( int bar, int thumb, int button ) {
		return String::format( R"css(
			ScrollBar { scrollbar-style: two-buttons; min-width: %ddp; min-height: %ddp; }
			ScrollBar::vbutton { min-width: %ddp; min-height: 10dp; }
			ScrollBar::vback { min-width: %ddp; }
			ScrollBar::btnup, ScrollBar::btndown { min-width: %ddp; min-height: %ddp; }
		)css",
							   bar, bar, thumb, thumb, button, button );
	};
	ui->setStyleSheet( sheet( 16, 14, 15 ) );
	// Owners such as list boxes and scroll views create their bars in code, sized by the style.
	UIScrollBar* bar = UIScrollBar::NewVertical();
	bar->setParent( ui->getRoot() );
	bar->setSize( bar->getSize().getWidth(), 120 );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 16.f, bar->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 14.f, bar->getSlider()->getSliderButton()->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 15.f, bar->getButtonUp()->getSize().getWidth(), 0.01f );

	// Through a theme with thicker bars, which grows the bar by its minimum alone.
	switchStyleSheet( ui, sheet( 20, 14, 15 ) );
	EXPECT_NEAR( 20.f, bar->getSize().getWidth(), 0.01f );
	switchStyleSheet( ui, sheet( 8, 4, 6 ) );
	EXPECT_NEAR( 8.f, bar->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 8.f, bar->getSlider()->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 4.f, bar->getSlider()->getSliderButton()->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 6.f, bar->getButtonUp()->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 6.f, bar->getButtonDown()->getSize().getHeight(), 0.01f );
}

// A text value from code comes back as the text it was after a state that changed it: it is not
// read as a declaration, so a trailing "!important" stays text.
UTEST( ThemeSwitch, CodeTextComesBackAsText ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ts_text_back:selected { tooltip: "Selected"; text: "Selected"; }
	)css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><TextView id="ts_text_back" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UITextView>( "ts_text_back" );
	ASSERT_TRUE( widget != nullptr );
	widget->setTooltipText( "Keep !important" );
	widget->setText( "Say \"hi\" !important" );
	ui->update( Milliseconds( 16 ) );
	widget->pushState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "Selected", widget->getTooltipText().toUtf8() );
	EXPECT_STDSTREQ( "Selected", widget->getText().toUtf8() );
	widget->popState( UIState::StateSelected );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "Keep !important", widget->getTooltipText().toUtf8() );
	EXPECT_STDSTREQ( "Say \"hi\" !important", widget->getText().toUtf8() );
}

// The tint a removed layer had from code goes with it: a layer that stays does not take it.
UTEST( ThemeSwitch, RemovedLayerTakesItsTintWithIt ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_two_tints" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_two_tints" );
	ASSERT_TRUE( widget != nullptr );
	widget->setBackgroundDrawable( "rectangle(solid, white)", 0 );
	widget->setBackgroundDrawable( "rectangle(solid, white)", 1 );
	widget->setBackgroundTint( Color::Red, 0 );
	widget->setBackgroundTint( Color::Green, 1 );
	switchStyleSheet( ui, "#ts_two_tints { background-tint: blue, yellow; }" );
	const PropertyDefinition* tint =
		StyleSheetSpecification::instance()->getProperty( "background-tint" );
	EXPECT_STDSTREQ( Color::Blue.toHexString(),
					 Color::fromString( widget->getPropertyString( tint, 0 ) ).toHexString() );
	switchStyleSheet( ui, "#ts_two_tints { background-image: rectangle(solid, white); }" );
	ASSERT_TRUE( widget->hasBackground() );
	EXPECT_FALSE( widget->getBackground()->layerExists( 1 ) );
	EXPECT_STDSTREQ( Color::Red.toHexString(),
					 Color::fromString( widget->getPropertyString( tint, 0 ) ).toHexString() );
}

// A slider thumb sized by its page step keeps the thickness it has across the slider: its own
// height when above its minimum, and only a minimum that made it thicker leaves with its theme.
UTEST( ThemeSwitch, PagedSliderThumbKeepsItsThickness ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	const auto sheet = []( int minimum ) {
		return String::format( R"css(
			Slider::hbutton { min-width: 10dp; min-height: %ddp; }
			#ts_tall_slider Slider::hbutton { height: 20px; min-height: 8px; }
		)css",
							   minimum );
	};
	ui->setStyleSheet( sheet( 16 ) );
	const auto paged = [ui]( const char* id ) {
		UISlider* slider = UISlider::NewHorizontal();
		if ( id )
			slider->setId( id );
		slider->setParent( ui->getRoot() );
		slider->setMinValue( 0 );
		slider->setMaxValue( 100 );
		slider->setPageStep( 25 );
		slider->setSize( 100, slider->getSize().getHeight() );
		return slider;
	};
	UISlider* thin = paged( nullptr );
	UISlider* tall = paged( "ts_tall_slider" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 16.f, thin->getSliderButton()->getSize().getHeight(), 0.01f );
	EXPECT_NEAR( 20.f, tall->getSliderButton()->getPixelsSize().getHeight(), 0.01f );
	EXPECT_GT( tall->getSliderButton()->getSize().getWidth(), 10.f );

	switchStyleSheet( ui, sheet( 8 ) );
	EXPECT_NEAR( 8.f, thin->getSliderButton()->getSize().getHeight(), 0.01f );
	EXPECT_NEAR( 20.f, tall->getSliderButton()->getPixelsSize().getHeight(), 0.01f );
}

// A tooltip and a layer tint set from code come back once a theme that changed them is gone.
UTEST( ThemeSwitch, CodeTooltipAndTintComeBack ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_tip_tint" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_tip_tint" );
	ASSERT_TRUE( widget != nullptr );
	widget->setTooltipText( "Original" );
	widget->setBackgroundDrawable( "rectangle(solid, white)", 0 );
	widget->setBackgroundTint( Color::Red, 0 );
	switchStyleSheet( ui, "#ts_tip_tint { tooltip: \"Themed\"; background-tint: blue; }" );
	EXPECT_STDSTREQ( "Themed", widget->getTooltipText().toUtf8() );
	EXPECT_STDSTREQ( Color::Blue.toHexString(), widget->getBackgroundTint( 0 ).toHexString() );
	switchStyleSheet( ui, "#ts_tip_tint { }" );
	EXPECT_STDSTREQ( "Original", widget->getTooltipText().toUtf8() );
	EXPECT_TRUE( widget->getBackground()->layerExists( 0 ) );
	EXPECT_STDSTREQ( Color::Red.toHexString(), widget->getBackgroundTint( 0 ).toHexString() );
}

// An inline shorthand set after an inline longhand of its own wins over it, as the later one.
UTEST( ThemeSwitch, LaterInlineShorthandWinsOverItsLonghand ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ts_inline_pad" layout_width="80dp" layout_height="20dp" /></vbox>)xml" );
	auto* widget = ui->find<UIWidget>( "ts_inline_pad" );
	ASSERT_TRUE( widget != nullptr );
	widget->setStyleSheetInlineProperty( "padding-inline-start", "10dp" );
	widget->setStyleSheetInlineProperty( "padding", "7dp" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 7.f, widget->getPadding().Left, 0.01f );
	EXPECT_NEAR( 7.f, widget->getPadding().Right, 0.01f );
}

// An escaped "!" is text: a string ending in "!important" once decoded is not a priority marker.
UTEST( ThemeSwitch, EscapedBangIsNotImportant ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(#ts_bang_sheet { text: "Keep \21 important"; })css" );
	ui->loadLayoutFromString( R"xml(<vbox>
		<TextView id="ts_bang_sheet" /><TextView id="ts_bang_inline" />
	</vbox>)xml" );
	auto* inlined = ui->find<UITextView>( "ts_bang_inline" );
	ASSERT_TRUE( inlined != nullptr );
	inlined->setStyleSheetInlineProperty( "text", "\"Keep \\21 important\"" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_STDSTREQ( "Keep !important",
					 ui->find<UITextView>( "ts_bang_sheet" )->getText().toUtf8() );
	EXPECT_STDSTREQ( "Keep !important", inlined->getText().toUtf8() );
}

// Every match outside quoted strings is replaced, also by nothing and also at the start; quoted
// text, escaped quotes included, is left as it is.
UTEST( CSSVariables, ReplaceOutsideQuotesReplacesEveryMatch ) {
	std::string value( "var(--a)var(--a)" );
	EXPECT_TRUE( CSS::CSSFunctionBounds::replaceOutsideQuotes( value, "var(--a)", "" ) );
	EXPECT_STDSTREQ( "", value );

	value = "var(--a)var(--a)";
	EXPECT_TRUE( CSS::CSSFunctionBounds::replaceOutsideQuotes( value, "var(--a)", "x" ) );
	EXPECT_STDSTREQ( "xx", value );

	// A replacement holding what it replaces is not replaced again.
	value = "aa";
	EXPECT_TRUE( CSS::CSSFunctionBounds::replaceOutsideQuotes( value, "a", "aa" ) );
	EXPECT_STDSTREQ( "aaaa", value );

	value = R"q("var(--a)" var(--a) 'var(--a)')q";
	EXPECT_TRUE( CSS::CSSFunctionBounds::replaceOutsideQuotes( value, "var(--a)", "" ) );
	EXPECT_STDSTREQ( R"q("var(--a)"  'var(--a)')q", value );

	value = R"q("a\"var(--a)" var(--a))q";
	EXPECT_TRUE( CSS::CSSFunctionBounds::replaceOutsideQuotes( value, "var(--a)", "" ) );
	EXPECT_STDSTREQ( R"q("a\"var(--a)" )q", value );

	value = R"q('var(--a)')q";
	EXPECT_FALSE( CSS::CSSFunctionBounds::replaceOutsideQuotes( value, "var(--a)", "" ) );
	EXPECT_STDSTREQ( R"q('var(--a)')q", value );
}

// A value is one quoted string only when its last quote closes it: an escaped quote does not.
UTEST( CSSVariables, WholeQuotedStringEndsAtAnUnescapedQuote ) {
	EXPECT_TRUE( CSS::CSSFunctionBounds::isWholeQuoted( R"q("a\"b")q" ) );
	EXPECT_TRUE( CSS::CSSFunctionBounds::isWholeQuoted( R"q('a\\')q" ) );
	EXPECT_FALSE( CSS::CSSFunctionBounds::isWholeQuoted( R"q("abc\")q" ) );
	EXPECT_FALSE( CSS::CSSFunctionBounds::isWholeQuoted( R"q("a", "b")q" ) );

	// A text property unquotes a whole string only.
	EXPECT_STDSTREQ( R"q(a"b)q", StyleSheetProperty( "text", R"q("a\"b")q" ).getValue() );
	EXPECT_STDSTREQ( R"q("abc\")q", StyleSheetProperty( "text", R"q("abc\")q" ).getValue() );
}

// A state with fewer images than the widget's base style drops the layers past them. Back in the
// base style, whose size and position never changed, the layers come back with them.
UTEST( UIStyle, LayersAStateRemovedComeBackWithTheirSizeAndPosition ) {
	UIApplication app(
		WindowSettings{ 320, 240, "Returning background layers" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* scene = app.getUI();
	auto* widget = scene
					   ->loadLayoutFromString( R"xml(
		<widget layout_width="40dp" layout_height="40dp">
			<style>
				.layers {
					background-image: rectangle(solid, #ff0000), rectangle(solid, #00ff00);
					background-size: 6dp 6dp, 8dp 8dp;
					background-position: 1dp 1dp, 4dp 3dp;
					foreground-image: rectangle(solid, #ff0000), rectangle(solid, #00ff00);
					foreground-size: 6dp 6dp, 8dp 8dp;
				}
				.layers.single {
					background-image: rectangle(solid, #0000ff);
					foreground-image: rectangle(solid, #0000ff);
				}
			</style>
		</widget>
	)xml" )
					   ->asType<UIWidget>();
	widget->addClass( "layers" );
	scene->update( Milliseconds( 16 ) );
	const auto value = [widget]( PropertyId id, Uint32 index ) {
		return widget->getPropertyString( StyleSheetSpecification::instance()->getProperty( id ),
										  index );
	};
	const PropertyId ids[] = { PropertyId::BackgroundSize, PropertyId::BackgroundPositionX,
							   PropertyId::BackgroundPositionY, PropertyId::ForegroundSize };
	std::vector<std::string> before;
	for ( auto id : ids )
		before.push_back( value( id, 1 ) );
	EXPECT_STDSTREQ( std::string( "8dp 8dp" ), before[0] );

	widget->addClass( "single" );
	scene->update( Milliseconds( 16 ) );
	ASSERT_TRUE( widget->getBackground()->layerExists( 0 ) );
	EXPECT_FALSE( widget->getBackground()->layerExists( 1 ) );
	EXPECT_FALSE( widget->getForeground()->layerExists( 1 ) );

	widget->removeClass( "single" );
	scene->update( Milliseconds( 16 ) );
	ASSERT_TRUE( widget->getBackground()->layerExists( 1 ) );
	ASSERT_TRUE( widget->getForeground()->layerExists( 1 ) );
	for ( size_t i = 0; i < before.size(); ++i )
		EXPECT_STDSTREQ( before[i], value( ids[i], 1 ) );
}

// An em is the element's own font size, also while that size and the lengths it measures are
// first applied together.
UTEST( UIStyle, EmLengthsUseTheFontSizeDeclaredWithThem ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#em_text { font-size: 2em; margin-top: 0.5em; padding-left: 1em; min-height: 3em; }
		#em_text.larger { font-size: 3em; margin-top: 1em; }
	)css" );
	ui->loadLayoutFromString( R"xml(<vbox><TextView id="em_text" text="Text" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* text = ui->find<UITextView>( "em_text" );
	ASSERT_TRUE( text != nullptr );
	const auto check = [&]( Float fontSize, Float margin ) {
		EXPECT_NEAR( fontSize, (Float)text->getFontSize(), 0.01f );
		EXPECT_NEAR( margin, text->getLayoutMargin().Top, 0.01f );
		EXPECT_NEAR( fontSize, text->getPadding().Left, 0.01f );
		EXPECT_NEAR( fontSize * 3, text->getMinSize().getHeight(), 0.01f );
	};
	check( 24, 12 );
	ui->reloadStyle( true, true, true );
	ui->update( Milliseconds( 16 ) );
	check( 24, 12 );
	// With its font size, the lengths declared in em that didn't change themselves change too.
	text->addClass( "larger" );
	ui->update( Milliseconds( 16 ) );
	check( 36, 36 );
}

// Text laid out with a block's style takes its new color, when nothing else changes with it.
UTEST( ThemeSwitch, LaidOutTextTakesTheNewColorOfItsBlock ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( "#lt_block { color: #ff0000; }" );
	ui->loadLayoutFromString(
		R"xml(<vbox><div id="lt_block" layout_width="200dp">Some text</div></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* block = ui->find<UIRichText>( "lt_block" );
	ASSERT_TRUE( block != nullptr );
	const auto check = [&]( const Color& color ) {
		size_t runs = 0;
		for ( const auto& line : block->getRichText().getLines() ) {
			for ( const auto& span : line.spans ) {
				if ( span.type != RichText::RenderSpan::Type::Text || !span.text )
					continue;
				EXPECT_TRUE( span.text->getFillColor() == color );
				++runs;
			}
		}
		EXPECT_GE( runs, size_t{ 1 } );
	};
	check( Color( 255, 0, 0 ) );
	switchStyleSheet( ui, "#lt_block { color: #0000ff; }" );
	check( Color( 0, 0, 255 ) );
}

// The values styles save without writing their text must be the ones the text of the property has.
UTEST( UIStyle, PropertyValuesAreTheOnesOfTheirText ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	const std::string style( R"css( {
		color: #10203040; background-color: #50607080; foreground-color: #90a0b0; font-size: 17dp;
		skin-color: #0a0b0c; margin: 1dp 2px 3.5dp auto; padding: 5dp 6px 7.25dp 8dp;
		border-color: #010203 #04050607 #08090a #0b0c0d; border-width: 1px 2px 3px 4px;
		border-radius: 3px 4px 5px 6px; opacity: 0.4; layout-weight: 0.3; min-width: 11dp;
		min-height: 50%; } )css" );
	const auto* specification = StyleSheetSpecification::instance();
	size_t values = 0;
	for ( const auto& name : UIWidgetCreator::getWidgetNames() ) {
		for ( const bool styled : { false, true } ) {
			ui->setStyleSheet( styled ? "#pv_widget" + style : std::string() );
			UIWidget* widget = UIWidgetCreator::createFromName( name );
			ASSERT_TRUE_MSG( widget != nullptr, name.c_str() );
			widget->setId( "pv_widget" );
			// A window is a child of the scene, and a tooltip of nothing but its owner.
			if ( nullptr == widget->getParent() )
				widget->setParent( ui->getRoot() );
			ui->flushDirtyStyleAndLayout();
			for ( Uint16 id = 0; id < static_cast<Uint16>( PropertyId::NumDefinedIds ); ++id ) {
				const auto* definition =
					specification->getProperty( static_cast<PropertyId>( id ) );
				PropertyValue value;
				if ( nullptr == definition || !widget->getPropertyValue( definition, 0, value ) )
					continue;
				++values;
				const std::string text( widget->getPropertyString( definition ) );
				EXPECT_STDSTREQ_MSG( text, value.toString(),
									 ( name + " " + definition->getName() ).c_str() );
			}
			// Without an update: an item out of its menu can't be hovered.
			eeDelete( widget );
		}
	}
	EXPECT_GT( values, size_t{ 1000 } );
}

// The values the application gave come back exactly once no rule declares the property, whether
// they are saved as numbers or as text, in any order.
UTEST( ThemeSwitch, ValuesFromCodeComeBack ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	// Without the rules of the default theme, which already declare some of these.
	const std::string none( "#vc_none { color: #ffffff; }" );
	ui->setStyleSheet( none );
	ui->loadLayoutFromString( R"xml(<vbox><TextView id="vc_text" text="Text" /></vbox>)xml" );
	auto* text = ui->find<UITextView>( "vc_text" );
	ASSERT_TRUE( text != nullptr );
	text->setFontColor( Color( 16, 32, 48, 64 ) );
	text->setBackgroundColor( Color( 80, 96, 112, 128 ) );
	text->setPadding( Rectf( 1.5f, 2, 3, 4 ) );
	text->setLayoutMargin( Rectf( 5, 6, 7.25f, 8 ) );
	text->setFontSize( 19 );
	text->setAlpha( 51 );
	text->setLayoutWeight( 0.25f );
	text->setBorderColor( Color( 1, 2, 3, 4 ) );
	text->applyProperty( StyleSheetProperty( "border-top-width", "3px" ) );
	text->applyProperty( StyleSheetProperty( "border-top-left-radius", "4px 5px" ) );
	ui->update( Milliseconds( 16 ) );
	const PropertyId ids[] = {
		PropertyId::Color,		   PropertyId::BackgroundColor, PropertyId::PaddingLeft,
		PropertyId::PaddingBottom, PropertyId::MarginTop,		PropertyId::MarginRight,
		PropertyId::FontSize,	   PropertyId::Opacity,			PropertyId::LayoutWeight,
		PropertyId::FontStyle,	   PropertyId::Cursor,			PropertyId::BorderLeftColor,
		PropertyId::TextOverflow,  PropertyId::BorderTopWidth,	PropertyId::BorderTopLeftRadius };
	const auto read = [&] {
		std::vector<std::string> values;
		for ( PropertyId id : ids )
			values.push_back(
				text->getPropertyString( StyleSheetSpecification::instance()->getProperty( id ) ) );
		return values;
	};
	const auto own = read();
	const std::string every( R"css( #vc_text {
		color: #ff0000; background-color: #00ff00; padding: 20dp; margin: 21dp; font-size: 22dp;
		opacity: 1; layout-weight: 2; font-style: italic; cursor: hand; border-color: #0000ff;
		text-overflow: ellipsis; border-width: 9px; border-radius: 9px; } )css" );
	for ( int round = 0; round < 2; ++round ) {
		switchStyleSheet( ui, every );
		const auto styled = read();
		for ( size_t i = 0; i < own.size(); ++i )
			EXPECT_TRUE_MSG( own[i] != styled[i], own[i].c_str() );
		// Some go first, out of the order they were saved in, and the rest later.
		switchStyleSheet( ui, "#vc_text { cursor: hand; color: #ff0000; opacity: 1; "
							  "border-width: 9px; text-overflow: ellipsis; }" );
		switchStyleSheet( ui, "#vc_text { text-overflow: ellipsis; }" );
		switchStyleSheet( ui, none );
		const auto restored = read();
		for ( size_t i = 0; i < own.size(); ++i )
			EXPECT_STDSTREQ( own[i], restored[i] );
	}
}

// A table cell applies the properties of its text, and reads them back as they are.
UTEST( UIHTMLTable, CellsReadTheirTextProperties ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( "#ct_cell { color: #102030; font-size: 17dp; }" );
	ui->loadLayoutFromString( R"xml(<table><tr><td id="ct_cell">Cell</td></tr></table>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* cell = ui->find<UIWidget>( "ct_cell" );
	ASSERT_TRUE( cell != nullptr );
	EXPECT_STDSTREQ( std::string( "#102030" ), cell->getPropertyString( "color" ) );
	EXPECT_STDSTREQ( std::string( "17dp" ), cell->getPropertyString( "font-size" ) );
}

// Elements matching the same rules share what their variables resolve to, which must still be the
// value of each one's own ancestors, whatever changes in them.
UTEST( UIStyle, SharedVariablesFollowTheAncestors ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		:root { --sv-other: #123456; }
		.red { --sv-color: #ff0000; }
		.blue { --sv-color: #0000ff; }
		.item { background-color: var(--sv-color, #000001); foreground-color: var(--sv-other); }
	)css" );
	ui->loadLayoutFromString( R"xml(
		<vbox>
			<vbox id="sv_red" class="red">
				<vbox id="sv_middle">
					<Widget class="item" /><Widget class="item" />
					<Widget class="item blue" /><Widget class="item" />
				</vbox>
			</vbox>
			<vbox id="sv_blue" class="blue"><Widget class="item" /><Widget class="item" /></vbox>
			<vbox id="sv_none"><Widget class="item" /><Widget class="item" /></vbox>
		</vbox>)xml" );
	auto* red = ui->find<UIWidget>( "sv_red" );
	auto* middle = ui->find<UIWidget>( "sv_middle" );
	auto* blue = ui->find<UIWidget>( "sv_blue" );
	auto* none = ui->find<UIWidget>( "sv_none" );
	ASSERT_TRUE( red && middle && blue && none );
	const auto colors = [ui]( UIWidget* box ) {
		ui->update( Milliseconds( 16 ) );
		std::string all;
		for ( Node* item = box->getFirstChild(); item; item = item->getNextNode() )
			all += item->asType<UIWidget>()->getBackgroundColor().toHexString() + " ";
		return all;
	};
	EXPECT_STDSTREQ( std::string( "#ff0000 #ff0000 #0000ff #ff0000 " ), colors( middle ) );
	EXPECT_STDSTREQ( std::string( "#0000ff #0000ff " ), colors( blue ) );
	EXPECT_STDSTREQ( std::string( "#000001 #000001 " ), colors( none ) );

	// Only an ancestor further up changes: the parent is the same.
	middle->setParent( none );
	middle->reloadStyle( true, true, true, true );
	EXPECT_STDSTREQ( std::string( "#000001 #000001 #0000ff #000001 " ), colors( middle ) );
	middle->setParent( blue );
	middle->reloadStyle( true, true, true, true );
	EXPECT_STDSTREQ( std::string( "#0000ff #0000ff #0000ff #0000ff " ), colors( middle ) );

	// A variable of the ancestor itself, and its rules.
	blue->getUIStyle()->setStyleSheetVariable( StyleSheetVariable( "--sv-color", "#00ffff" ) );
	blue->reloadStyle( true, true, true, true );
	EXPECT_STDSTREQ( std::string( "#00ffff #00ffff #0000ff #00ffff " ), colors( middle ) );
	none->addClass( "red" );
	EXPECT_STDSTREQ( std::string( "#ff0000 #ff0000 " ), colors( none ) );
	none->removeClass( "red" );
	EXPECT_STDSTREQ( std::string( "#000001 #000001 " ), colors( none ) );

	// A variable of one of the siblings is its own.
	auto* own = none->getFirstChild()->asType<UIWidget>();
	own->getUIStyle()->setStyleSheetVariable( StyleSheetVariable( "--sv-color", "#ffffff" ) );
	none->reloadStyle( true, true, true, true );
	EXPECT_STDSTREQ( std::string( "#ffffff #000001 " ), colors( none ) );

	// Styled while detached, where no ancestor declares it, and then attached.
	auto* item = UIWidget::New();
	item->addClass( "item" );
	auto* holder = UIWidget::New();
	item->setParent( holder );
	holder->detach();
	holder->reloadStyle( true, true, true );
	holder->setParent( red );
	holder->reloadStyle( true, true, true, true );
	EXPECT_STDSTREQ( std::string( "#ff0000 " ), colors( holder ) );
	holder->setParent( blue );
	holder->reloadStyle( true, true, true, true );
	EXPECT_STDSTREQ( std::string( "#00ffff " ), colors( holder ) );
}

// A property keeps its value parsed: it must be parsed again once the value changes, and read as
// any type whatever it was read as before.
UTEST( StyleSheetProperty, KeepsTheParsedValueOfItsText ) {
	using Unit = StyleSheetLength::Unit;
	StyleSheetProperty property( "padding-left", "5dp" );
	const auto isLength = [&property]( Float value, Unit unit ) {
		const StyleSheetLength length( property.asStyleSheetLength( 7 ) );
		return length == StyleSheetLength( value, unit ) &&
			   length == StyleSheetLength( property.getValue(), 7 );
	};
	for ( int read = 0; read < 2; ++read ) {
		EXPECT_TRUE( isLength( 5, Unit::Dp ) );
		EXPECT_TRUE( property.isPlainLength() );
	}
	property.setValue( "-2.5px" );
	EXPECT_TRUE( isLength( -2.5f, Unit::Px ) );
	EXPECT_TRUE( property.getPlainLengthUnit() == Unit::Px );
	property.setValue( "+1e2%" );
	EXPECT_TRUE( isLength( 100, Unit::Percentage ) );
	// These are no plain lengths: a position, a default and a function.
	property.setValue( "center" );
	EXPECT_FALSE( property.isPlainLength() );
	EXPECT_TRUE( isLength( 50, Unit::Percentage ) );
	property.setValue( "auto" );
	EXPECT_TRUE( isLength( 7, Unit::Px ) );
	EXPECT_TRUE( property.asStyleSheetLength( 9 ) == StyleSheetLength( 9, Unit::Px ) );
	property.setValue( "calc(1px + 2dp)" );
	EXPECT_FALSE( property.isPlainLength() );
	EXPECT_TRUE( property.asStyleSheetLength().getUnit() == Unit::Calc );
	property.setValue( "3px !important" );
	EXPECT_TRUE( property.asStyleSheetLength() == StyleSheetLength( property.getValue() ) );

	StyleSheetProperty color( "color", "#ff0000" );
	EXPECT_TRUE( color.asColor() == Color( 255, 0, 0 ) );
	EXPECT_TRUE( color.asColor() == Color( 255, 0, 0 ) );
	const StyleSheetProperty copy( color );
	color.setValue( "#01020304" );
	EXPECT_TRUE( color.asColor() == Color( 1, 2, 3, 4 ) );
	EXPECT_TRUE( copy.asColor() == Color( 255, 0, 0 ) );
	EXPECT_FALSE( color.isPlainLength() );
	EXPECT_TRUE( color.asColor() == Color( 1, 2, 3, 4 ) );
	color.setValue( "12px" );
	EXPECT_TRUE( color.isPlainLength() );
	EXPECT_TRUE( color.asColor() == Color::fromString( "12px" ) );
	EXPECT_TRUE( color.asStyleSheetLength() == StyleSheetLength( 12, Unit::Px ) );
}

// A registered color can be registered again as another one.
UTEST( StyleSheetProperty, RegisteredColorsAreReadEachTime ) {
	Color::registerColor( "review_color", Color::Red );
	const StyleSheetProperty color( "color", "@color/review_color" );
	EXPECT_TRUE( color.asColor() == Color::Red );
	Color::registerColor( "review_color", Color::Blue );
	EXPECT_TRUE( color.asColor() == Color::Blue );
	Color::unregisterColor( "review_color" );
	EXPECT_TRUE( color.asColor() == Color::Transparent );
}

// The variables of a widget told to ignore the style sheet are gone for its children, even when it
// did not apply its own style again.
UTEST( UIStyle, SharedVariablesFollowTheIgnoredStyleSheet ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#iv_parent { --review: #ff0000; }
		.item { background-color: var(--review, #0000ff); }
	)css" );
	ui->loadLayoutFromString( R"xml(
		<vbox id="iv_parent"><Widget class="item" /><Widget class="item" /></vbox>)xml" );
	auto* parent = ui->find<UIWidget>( "iv_parent" );
	ASSERT_TRUE( parent != nullptr );
	const auto allAre = [parent]( const Color& color ) {
		for ( Node* item = parent->getFirstChild(); item; item = item->getNextNode() )
			if ( item->asType<UIWidget>()->getBackgroundColor() != color )
				return false;
		return true;
	};
	ui->update( Milliseconds( 16 ) );
	EXPECT_TRUE( allAre( Color( 255, 0, 0 ) ) );
	parent->setFlags( UI_IGNORE_GLOBAL_CSS );
	for ( Node* item = parent->getFirstChild(); item; item = item->getNextNode() )
		item->asType<UIWidget>()->reloadStyle( false, true, true, true );
	ui->update( Milliseconds( 16 ) );
	EXPECT_TRUE( allAre( Color( 0, 0, 255 ) ) );
}

// The declarations of a definition can be edited: nothing found in the old text is used again.
UTEST( UIStyle, EditedDeclarationsAreReadAgain ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( R"css(
		#ed { --ed-a: #ff0000; --ed-b: #0000ff; font-size: 12px; padding-left: 4dp;
			  background-color: var(--ed-a); }
		#ed.big { font-size: 20px; }
	)css" );
	ui->loadLayoutFromString( R"xml(<TextView id="ed" text="text" />)xml" );
	auto* text = ui->find<UITextView>( "ed" );
	ASSERT_TRUE( text != nullptr );
	ui->update( Milliseconds( 16 ) );
	// Both definitions are used, so what they keep is known.
	const auto edit = [text]( PropertyId id, const std::string& value ) {
		const auto definition = text->getUIStyle()->getDefinition();
		auto* property = definition ? definition->getProperty( id ) : nullptr;
		if ( property )
			property->setValue( value );
		return property != nullptr;
	};
	text->addClass( "big" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_TRUE( edit( PropertyId::PaddingLeft, "2em" ) );
	text->removeClass( "big" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_TRUE( edit( PropertyId::PaddingLeft, "2em" ) );
	EXPECT_TRUE( edit( PropertyId::BackgroundColor, "var(--ed-b)" ) );
	text->reloadStyle( false, true, true, true );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( text->getPixelsPadding().Left, 24.f, 0.01f );
	EXPECT_TRUE( text->getBackgroundColor() == Color( 0, 0, 255 ) );
	text->addClass( "big" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( text->getPixelsPadding().Left, 40.f, 0.01f );
}

namespace {

// What a custom widget may do: a value of its own, which it only gives and takes as text.
template <typename Base> class OwnColorWidget : public Base {
  public:
	static OwnColorWidget* New() { return eeNew( OwnColorWidget, () ); }

	std::string getPropertyString( const PropertyDefinition* definition,
								   const Uint32& index = 0 ) const override {
		return definition->getPropertyId() == PropertyId::BackgroundColor
				   ? mOwnColor.toHexString()
				   : Base::getPropertyString( definition, index );
	}

	bool applyProperty( const StyleSheetProperty& property ) override {
		if ( property.getPropertyId() != PropertyId::BackgroundColor )
			return Base::applyProperty( property );
		mOwnColor = property.asColor();
		return true;
	}

	Color mOwnColor{ 255, 0, 0 };
};

template <typename Base> bool ownColorComesBack( UISceneNode* ui ) {
	auto* widget = OwnColorWidget<Base>::New();
	widget->setParent( ui->getRoot() );
	ui->update( Milliseconds( 16 ) );
	widget->addClass( "own_blue" );
	ui->update( Milliseconds( 16 ) );
	const bool styled = widget->mOwnColor == Color( 0, 0, 255 );
	widget->removeClass( "own_blue" );
	ui->update( Milliseconds( 16 ) );
	return styled && widget->mOwnColor == Color( 255, 0, 0 );
}

} // namespace

// A subclass that only overrides the text of a property gets its own value back.
UTEST( UIStyle, ValuesGivenOnlyAsTextComeBack ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( ".own_blue { background-color: #0000ff; }" );
	EXPECT_TRUE( ownColorComesBack<UIWidget>( ui ) );
	EXPECT_TRUE( ownColorComesBack<UITextView>( ui ) );
	EXPECT_TRUE( ownColorComesBack<UIRichText>( ui ) );
}

namespace {

// A text that only gives its own color as text, whatever color it draws with.
class OwnFontColorText : public UITextView {
  public:
	static OwnFontColorText* New() { return eeNew( OwnFontColorText, () ); }

	std::string getPropertyString( const PropertyDefinition* definition,
								   const Uint32& index = 0 ) const override {
		return definition->getPropertyId() == PropertyId::Color
				   ? mOwnColor.toHexString()
				   : UITextView::getPropertyString( definition, index );
	}

	bool applyProperty( const StyleSheetProperty& property ) override {
		if ( property.getPropertyId() == PropertyId::Color )
			mOwnColor = property.asColor();
		return UITextView::applyProperty( property );
	}

	Color mOwnColor{ 255, 0, 0 };
};

} // namespace

// The same for the text view given to a button, which is a button like any other itself.
UTEST( UIStyle, ValuesOfTheTextGivenToAButtonComeBack ) {
	UIApplication app( themeSwitchWindow(), themeSwitchSettings() );
	UISceneNode* ui = app.getUI();
	ui->setStyleSheet( ".own_blue { color: #0000ff; }" );
	OwnFontColorText* text = nullptr;
	auto* button = UIPushButton::NewWithOpt(
		"pushbutton", [&text]( UIPushButton* ) { return text = OwnFontColorText::New(); } );
	button->setParent( ui->getRoot() );
	ASSERT_TRUE( text != nullptr );
	text->setFontColor( Color( 0, 255, 0 ) );
	text->mOwnColor = Color( 255, 0, 0 );
	ui->update( Milliseconds( 16 ) );
	ASSERT_TRUE( text->mOwnColor == Color( 255, 0, 0 ) );
	button->addClass( "own_blue" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_TRUE( text->mOwnColor == Color( 0, 0, 255 ) );
	button->removeClass( "own_blue" );
	ui->update( Milliseconds( 16 ) );
	EXPECT_TRUE( text->mOwnColor == Color( 255, 0, 0 ) );
}
