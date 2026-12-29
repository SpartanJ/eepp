#ifndef EE_UI_UITABLECELL_HPP
#define EE_UI_UITABLECELL_HPP

#include <eepp/scene/eventdispatcher.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/models/modelindex.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitooltip.hpp>
#include <eepp/window/window.hpp>

using namespace EE::UI::Models;

namespace EE { namespace UI {

class EE_API UITableCell : public UIPushButton {
  public:
	static UITableCell* New() { return eeNew( UITableCell, () ); }

	static UITableCell* New( const std::string& tag ) { return eeNew( UITableCell, ( tag ) ); }

	static UITableCell*
	NewWithOpt( const std::string& tag,
				const std::function<UITextView*( UIPushButton* )>& newTextViewCb ) {
		return eeNew( UITableCell, ( tag, newTextViewCb ) );
	}

	Uint32 getType() const { return UI_TYPE_TABLECELL; }

	bool isType( const Uint32& type ) const {
		return UITableCell::getType() == type ? true : UIPushButton::isType( type );
	}

	ModelIndex getCurIndex() const { return mCurIndex; }

	void setCurIndex( const ModelIndex& curIndex ) {
		if ( curIndex != mCurIndex ) {
			mCurIndex = curIndex;
			// Unlike the text, which is set for each index, it belongs to the previous one.
			if ( mTooltip && mTooltip->getContent() )
				mTooltip->hide();
			onModelIndexChange();
		}
	}

	void setTheme( UITheme* Theme ) {
		UIPushButton::setTheme( Theme );
		setThemeSkin( Theme, "tablecell" );
		onThemeLoaded();
	}

	virtual void updateCell( Model* ){};

	/** Retains a private mutable instance of shared model icon data across cell redraws. */
	DrawablePtr getIconInstance( const DrawablePtr& source ) {
		if ( mIconSource == source ) {
			if ( auto instance = mIconInstance.lock() )
				return instance;
		}
		// Source identity also detects font-cache resets and replacement icon resources.
		// Keep the source alive so an address cannot be recycled underneath the cache.
		auto instance = source ? source->clone() : DrawablePtr{};
		mIconSource = source;
		mIconInstance = instance;
		return instance;
	}

	/** Whether the node starts text input when it takes the focus, as table cells and views do.
	 * The focus moves between them on every selection change (see setFocusOnSelection): text input
	 * stays active across it, since stopping and starting it again recreates the native text
	 * field on some platforms. */
	static bool startsTextInputOnFocus( const Node* node ) {
		return node && ( node->isType( UI_TYPE_TABLECELL ) ||
						 ( !Sys::isMobile() && node->isType( UI_TYPE_ABSTRACTTABLEVIEW ) ) );
	}

	/** Stops text input unless the node taking the focus starts it again. */
	static void stopTextInputOnFocusLoss( UINode* node ) {
		auto* dispatcher = node->getEventDispatcher();
		if ( !dispatcher || !startsTextInputOnFocus( dispatcher->getFocusNode() ) )
			node->getUISceneNode()->getWindow()->stopTextInput();
	}

	static void startTextInputOnFocus( UINode* node ) {
		auto* window = node->getUISceneNode()->getWindow();
		if ( !window->isTextInputActive() )
			window->startTextInput();
	}

  protected:
	ModelIndex mCurIndex;
	DrawablePtr mIconSource;
	DrawableWeakPtr mIconInstance;

	UITableCell() : UITableCell( "table::cell" ) {}

	UITableCell( const std::string& tag,
				 const std::function<UITextView*( UIPushButton* )>& newTextViewCb = nullptr ) :
		UIPushButton( tag, newTextViewCb ) {
		// Recycled cells are navigated through their model view; embedded editors opt in
		// separately.
		unsetTabFocusable();
		auto onFontMetricsChange = [this]( const Event* ) {
			// Re-evaluate font-relative bounds even when the model drawable is unchanged.
			updateIconBounds();
			notifyRowHeightChange();
		};
		mTextBox->on( Event::OnFontChanged, onFontMetricsChange );
		mTextBox->on( Event::OnFontStyleChanged, onFontMetricsChange );
		mTextBox->on( Event::OnPaddingChange, [this]( const Event* ) { notifyRowHeightChange(); } );
		applyDefaultTheme();
	}

	virtual void onModelIndexChange() {}

	void onParentChange() {
		UIPushButton::onParentChange();
		notifyRowHeightChange();
	}

	void onSizeChange() {
		// Percentage bounds follow the assigned row height after its deferred measurement.
		updateIconBounds();
		UIPushButton::onSizeChange();
	}

	void updateIconBounds() {
		if ( mIcon )
			mIcon->setPixelsSize( mIcon->getPixelsSize() );
	}

	void onPaddingChange() {
		UIPushButton::onPaddingChange();
		notifyRowHeightChange();
	}

	void notifyRowHeightChange() {
		if ( getParent() ) {
			NodeMessage msg( this, NodeMessage::TableCellMetricsChange );
			getParent()->messagePost( &msg );
		}
	}

	/** Enter belongs to the model view, which opens the row or edits the cell. Clicking the cell
	 * as well would open the row twice with single-click navigation. */
	Uint32 onKeyDown( const KeyEvent& event ) {
		if ( event.getKeyCode() == KEY_RETURN || event.getKeyCode() == KEY_KP_ENTER )
			return UIWidget::onKeyDown( event );
		return UIPushButton::onKeyDown( event );
	}

	Uint32 onFocus( NodeFocusReason reason ) {
		startTextInputOnFocus( this );
		return UIPushButton::onFocus( reason );
	}

	Uint32 onFocusLoss() {
		stopTextInputOnFocusLoss( this );
		return UIPushButton::onFocusLoss();
	}
};

}} // namespace EE::UI

#endif // EE_UI_UITABLECELL_HPP
