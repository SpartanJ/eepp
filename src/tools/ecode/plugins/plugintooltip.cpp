#include "plugintooltip.hpp"
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uistyle.hpp>

namespace ecode {

UITooltip* PluginTooltip::get( UICodeEditor* editor ) {
	if ( !mTooltip ) {
		mTooltip = UITooltip::New();
		mTooltip->setVisible( false );
		mTooltip->reloadStyle( true, true, true, true );
		mTooltip->setHorizontalAlign( UI_HALIGN_LEFT );
		mClosed = mTooltip->connect( Event::OnClose, [this]( const Event* ) {
			mTooltip = nullptr;
			mShowing = false;
		} );
	}
	mTooltip->setTooltipOf( editor );
	return mTooltip;
}

void PluginTooltip::useEditorColors( UICodeEditor* editor ) {
	auto* tooltip = get( editor );
	const auto background = editor->getColorScheme().getEditorColor( "background"_sst );
	tooltip->setUsingCustomStyling( true );
	tooltip->setFontStyle( Text::Regular );
	tooltip->setBackgroundColor( background );
	tooltip->getUIStyle()->setStyleSheetProperty(
		StyleSheetProperty( "background-color", background.toHexString(), true,
							StyleSheetSelectorRule::SpecificityImportant ) );
}

void PluginTooltip::showAt( const Vector2f& position ) {
	if ( !mTooltip )
		return;
	mTooltip->showAt( position );
	mShowing = mTooltip->isVisible();
}

void PluginTooltip::hide() {
	mShowing = false;
	if ( mTooltip )
		mTooltip->hide();
}

void PluginTooltip::hide( const UICodeEditor* editor ) {
	if ( mTooltip && mTooltip->getTooltipOf() == editor )
		hide();
}

bool PluginTooltip::isShowing( const UICodeEditor* editor ) const {
	return mShowing && mTooltip && mTooltip->isVisible() && mTooltip->getTooltipOf() == editor;
}

void PluginTooltip::close() {
	mClosed.disconnect();
	mShowing = false;
	if ( auto* tooltip = std::exchange( mTooltip, nullptr ) ) {
		tooltip->setVisible( false );
		tooltip->close();
	}
}

} // namespace ecode
