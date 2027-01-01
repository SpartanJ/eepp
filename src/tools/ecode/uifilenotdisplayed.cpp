#include "uifilenotdisplayed.hpp"
#include "customwidgets.hpp"
#include "ecode.hpp"
#include <eepp/ui/uiscenenode.hpp>

namespace ecode {

static const auto LAYOUT = R"xml(
<vbox lw="wc" lh="wc" layout_gravity="center">
	<TextView lw="wc" lh="wc" layout_gravity="center_horizontal" margin-bottom="8dp"
		text="@string(file_not_displayed, The file is not displayed because it is binary or it is opened by another application.)" />
	<hbox lw="wc" lh="wc" layout_gravity="center_horizontal">
		<PushButton id="open_as_document" margin-right="8dp" text="@string(open_as_document, Open as document)" />
		<PushButton id="open_externally" text="@string(open_externally, Open externally)" />
	</hbox>
</vbox>
)xml";

UIFileNotDisplayed* UIFileNotDisplayed::New( App* app, const std::string& path ) {
	return eeNew( UIFileNotDisplayed, ( app, path ) );
}

Uint32 UIFileNotDisplayed::getType() const {
	return static_cast<Uint32>( CustomWidgets::UI_TYPE_FILE_NOT_DISPLAYED );
}

bool UIFileNotDisplayed::isType( const Uint32& type ) const {
	return UIFileNotDisplayed::getType() == type ? true : UIRelativeLayout::isType( type );
}

UIFileNotDisplayed::UIFileNotDisplayed( App* app, const std::string& path ) :
	UIRelativeLayout(), WidgetCommandExecuter( getInput() ), mApp( app ), mPath( path ) {
	addClass( "file_not_displayed" );
	setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	app->registerUnlockedCommands( *this );
	getUISceneNode()->loadLayoutFromString( LAYOUT, this, String::hash( "UIFileNotDisplayed" ) );

	find( "open_as_document" )->onClick( [this]( auto ) {
		// Opening the document closes this tab.
		mApp->loadFileFromPath( std::string( mPath ), true, nullptr, {},
								FileOpenMode::BinaryAsDocument );
	} );
	find( "open_externally" )->onClick( [this]( auto ) { mApp->openFileExternally( mPath ); } );
}

} // namespace ecode
