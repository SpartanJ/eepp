#include <eepp/scene/actionmanager.hpp>
#include <eepp/scene/scenenode.hpp>
#include <eepp/ui/uimenu.hpp>
#include <eepp/ui/uimenusubmenu.hpp>

namespace EE { namespace UI {

UIMenuSubMenu* UIMenuSubMenu::New() {
	return eeNew( UIMenuSubMenu, () );
}

UIMenuSubMenu::UIMenuSubMenu() :
	UIMenuItem( "menu::submenu" ),
	mSubMenu( nullptr ),
	mArrow( nullptr ),
	mMaxTime( Milliseconds( 200.f ) ),
	mCurWait( nullptr ) {
	mArrow = UIWidget::NewWithTag( getElementTag() + "::arrow" );
	mArrow->setParent( this );
	mArrow->setFlags( UI_AUTO_SIZE );
	mArrow->setMirrorOnRTL( true );
	applyDefaultTheme();
	mArrow->on( Event::OnSizeChange, [this]( const Event* ) { onSizeChange(); } );
	mArrow->on( Event::OnMarginChange, [this]( const Event* ) { onSizeChange(); } );
	mArrow->setVisible( true );
	mArrow->setEnabled( false );
}

UIMenuSubMenu::~UIMenuSubMenu() {
	if ( mSubMenu ) {
		mSubMenu->setOwnerNode( nullptr );
	}
}

Uint32 UIMenuSubMenu::getType() const {
	return UI_TYPE_MENUSUBMENU;
}

bool UIMenuSubMenu::isType( const Uint32& type ) const {
	return UIMenuSubMenu::getType() == type ? true : UIMenuItem::isType( type );
}

void UIMenuSubMenu::setTheme( UITheme* Theme ) {
	UIMenuItem::setTheme( Theme );

	mArrow->setThemeSkin( "menuarrow" );

	Sizef skinSize( mArrow->getSkinSize() );
	if ( skinSize != Sizef::Zero ) {
		mArrow->setSize( skinSize );
	}

	onStateChange();
	onThemeLoaded();
}

void UIMenuSubMenu::onSizeChange() {
	UIMenuItem::onSizeChange();
	onLayoutUpdate();
}

void UIMenuSubMenu::onStateChange() {
	UIMenuItem::onStateChange();
	onLayoutUpdate();
}

void UIMenuSubMenu::onLayoutUpdate() {
	// The arrow sits at the inline-end edge and points toward the side the submenu opens.
	if ( isRTL() ) {
		mArrow->setPosition( mArrow->getLayoutMargin().Left, 0 );
	} else {
		mArrow->setPosition( getSize().getWidth() - mArrow->getSize().getWidth() -
								 mArrow->getLayoutMargin().Right,
							 0 );
	}
	mArrow->centerVertical();
}

void UIMenuSubMenu::onAlphaChange() {
	UIMenuItem::onAlphaChange();
	mArrow->setAlpha( mAlpha );
}

UIWidget* UIMenuSubMenu::getExtraInnerWidget() const {
	return mArrow;
}

void UIMenuSubMenu::setSubMenu( UIMenu* subMenu ) {
	if ( nullptr != mSubMenu && mSubMenu != subMenu ) {
		getActionManager()->removeActionsByTagFromTarget( this, String::hash( "subMenu" ) );
		mSubMenuCloseConnection.disconnect();
		mSubMenu->setOwnerNode( nullptr );
	}
	mSubMenu = subMenu;
	if ( nullptr != mSubMenu ) {
		mSubMenu->setOwnerNode( this );
		mSubMenuCloseConnection =
			mSubMenu->connect( Event::OnClose, [this]( auto ) { mSubMenu = nullptr; } );
	}
}

UIMenu* UIMenuSubMenu::getSubMenu() const {
	return mSubMenu;
}

void UIMenuSubMenu::showSubMenu() {
	notifySubMenuWillShow();
	if ( nullptr == mSubMenu )
		return;
	UIMenu* menu = getParent()->asType<UIMenu>();
	mSubMenu->setParent( menu->getParent() );
	Vector2f pos = getPixelsPosition();
	nodeToWorldTranslation( pos );
	if ( isRTL() )
		pos.x -= mSubMenu->getPixelsSize().getWidth() + menu->getPixelsPadding().Left;
	else
		pos.x += mSize.getWidth() + menu->getPixelsPadding().Right;
	UIMenu::findBestMenuPos( pos, mSubMenu, menu, this );
	mSubMenu->getParent()->worldToNode( pos );
	mSubMenu->setPosition( pos );
	if ( !mSubMenu->isVisible() ) {
		if ( menu->mCurrentSubMenu != nullptr && menu->mCurrentSubMenu != mSubMenu )
			menu->mCurrentSubMenu->hide();
		mSubMenu->show();
		menu->mCurrentSubMenu = mSubMenu;
	}
}

void UIMenuSubMenu::notifySubMenuWillShow() {
	sendCommonEvent( Event::OnMenuShow );
}

Uint32 UIMenuSubMenu::onMouseOver( const Vector2i& pos, const Uint32& flags ) {
	if ( nullptr == mCurWait ) {
		mCurWait = Actions::Runnable::New(
			[this] {
				// Without a submenu, showSubMenu() only announces Event::OnMenuShow.
				if ( isMouseOver() )
					showSubMenu();
				mCurWait = nullptr;
			},
			mMaxTime );
		mCurWait->setTag( String::hash( "subMenu" ) );
		runAction( mCurWait );
	}
	return UIMenuItem::onMouseOver( pos, flags );
}

Uint32 UIMenuSubMenu::onMouseLeave( const Vector2i& pos, const Uint32& flags ) {
	UIMenuItem::onMouseLeave( pos, flags );
	if ( nullptr != mCurWait ) {
		removeAction( mCurWait );
		mCurWait = nullptr;
	}
	return UIMenuItem::onMouseLeave( pos, flags );
}

Uint32 UIMenuSubMenu::onMouseClick( const Vector2i&, const Uint32& flags ) {
	if ( ( flags & EE_BUTTON_LMASK ) && ( !mSubMenu || !mSubMenu->isVisible() ) )
		showSubMenu();
	return 1;
}

UINode* UIMenuSubMenu::getArrow() const {
	return mArrow;
}

const Time& UIMenuSubMenu::getMouseOverTimeShowMenu() const {
	return mMaxTime;
}

void UIMenuSubMenu::setMouseOverTimeShowMenu( const Time& maxTime ) {
	mMaxTime = maxTime;
}

void UIMenuSubMenu::onClose() {
	if ( mSubMenu )
		mSubMenu->setOwnerNode( nullptr );
	UIMenuItem::onClose();
}

}} // namespace EE::UI
