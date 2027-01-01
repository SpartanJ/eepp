#include <eterm/ui/uiterminal.hpp>

#include <cmath>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/luapattern.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/uidensityreflow.hpp>
#include <eepp/ui/uieventdispatcher.hpp>
#include <eepp/ui/uiicon.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/runtime.hpp>
#include <eterm/terminal/terminallinks.hpp>
#include <eterm/ui/uiterminalfind.hpp>

using namespace EE::Scene;

namespace eterm { namespace UI {

UITerminal* UITerminal::New( Font* font, const Float& fontSize, const Sizef& pixelsSize,
							 const std::string& program, const std::vector<std::string>& args,
							 const std::unordered_map<std::string, std::string>& env,
							 const std::string& workingDir, const size_t& historySize,
							 IProcessFactory* processFactory, bool useFrameBuffer,
							 bool keepAlive ) {
	auto* scene = SceneManager::instance()->getUISceneNode();
	TerminalSessionOptions options;
	options.hostUIScale = scene->getPixelDensity();
	auto terminal = TerminalDisplay::create( scene->getWindow(), font, fontSize, pixelsSize,
											 program, args, workingDir, historySize, processFactory,
											 useFrameBuffer, keepAlive, env, options );
	return UITerminal::New( terminal );
}

UITerminal* UITerminal::New( const std::shared_ptr<TerminalDisplay>& terminalDisplay ) {
	return eeNew( UITerminal, ( terminalDisplay ) );
}

UITerminal::~UITerminal() {
	if ( mTerm )
		mTerm->clearHyperlinkHover();
	if ( mHyperlinkHandCursor && getEventDispatcher()->getMouseOverNode() == this )
		getUISceneNode()->setCursor( getCursor() );
	if ( mCurrentMenu ) {
		// The popup lives under the scene, so its callbacks must not outlive this terminal.
		mCurrentMenu->removeEventsOfType( Event::OnItemClicked );
		mCurrentMenu->removeEventsOfType( Event::OnMenuHide );
		mCurrentMenu->removeEventsOfType( Event::OnClose );
		mCurrentMenu->close();
	}
	if ( !mPressedHyperlink.empty() )
		getInput()->captureMouse( false );
	if ( mTerm && mTerminalEventCallbackId )
		mTerm->popEventCallback( mTerminalEventCallbackId );
}

KeyBindings::ShortcutMap UITerminal::getDefaultKeybindings() {
#if EE_PLATFORM == EE_PLATFORM_MACOS
	const Uint32 modifier = KEYMOD_META;
#else
	const Uint32 modifier = KEYMOD_CTRL | KEYMOD_SHIFT;
#endif
	return { { { KEY_C, modifier }, "terminal-copy" }, { { KEY_V, modifier }, "terminal-paste" } };
}

Uint32 UITerminal::getType() const {
	return UI_TYPE_TERMINAL;
}

bool UITerminal::isType( const Uint32& type ) const {
	return getType() == type || UITouchDraggableWidget::isType( type );
}

void UITerminal::draw() {
	if ( mTerm ) {
		mTerm->setPosition( mScreenPos.trunc() );
		mTerm->draw();
	}
}

void UITerminal::registerNewTerminal() {
	if ( !mTerm )
		return;
	mTerm->setHostUIScale( getUISceneNode()->getPixelDensity() );
	mTerminalEventCallbackId =
		mTerm->pushEventCallback( [this]( const TerminalDisplay::Event& event ) {
			switch ( event.type ) {
				case TerminalDisplay::EventType::TITLE: {
					if ( !mIsCustomTitle && mTitle != event.eventData ) {
						mTitle = event.eventData;
						sendTextEvent( Event::OnTitleChange, mTitle );
					}
					break;
				}
				case TerminalDisplay::EventType::HISTORY_LENGTH_CHANGE: {
					if ( !mTerm->isAltScr() )
						onContentSizeChange();
					break;
				}
				case TerminalDisplay::EventType::SCROLL_HISTORY: {
					updateScrollPosition();
					break;
				}
				default: {
				}
			}
		} );
}

UITerminal::UITerminal( const std::shared_ptr<TerminalDisplay>& terminalDisplay ) :
	UITouchDraggableWidget( "terminal" ),
	mLifetime( this, this ),
	mKeyBindings( getInput() ),
	mVScroll( UIScrollBar::NewVertical() ),
	mTerm( terminalDisplay ),
	mTerminalDensity( getUISceneNode()->getPixelDensity() ) {
	setClipType( ClipType::ContentBox );
	mFlags |= UI_TAB_STOP | UI_SCROLLABLE;
	if ( !terminalDisplay )
		return;
	syncFontRenderingConfig();
	registerNewTerminal();
	mVScroll->setParent( this );
	mVScroll->on( Event::OnValueChange, [this]( const Event* ) {
		updateScroll();
		if ( !mApplyingScrollController )
			stopScrollController();
	} );

	setCommand( "terminal-scroll-up-screen",
				[this] { mTerm->action( TerminalShortcutAction::SCROLLUP_SCREEN ); } );
	setCommand( "terminal-scroll-down-screen",
				[this] { mTerm->action( TerminalShortcutAction::SCROLLDOWN_SCREEN ); } );
	setCommand( "terminal-scroll-up-row",
				[this] { mTerm->action( TerminalShortcutAction::SCROLLUP_ROW ); } );
	setCommand( "terminal-scroll-down-row",
				[this] { mTerm->action( TerminalShortcutAction::SCROLLDOWN_ROW ); } );
	setCommand( "terminal-scroll-up-history",
				[this] { mTerm->action( TerminalShortcutAction::SCROLLUP_HISTORY ); } );
	setCommand( "terminal-scroll-down-history",
				[this] { mTerm->action( TerminalShortcutAction::SCROLLDOWN_HISTORY ); } );
	setCommand( "terminal-font-size-grow",
				[this] { mTerm->action( TerminalShortcutAction::FONTSIZE_GROW ); } );
	setCommand( "terminal-font-size-shrink",
				[this] { mTerm->action( TerminalShortcutAction::FONTSIZE_SHRINK ); } );
	setCommand( "terminal-paste", [this] { mTerm->action( TerminalShortcutAction::PASTE ); } );
	setCommand( "terminal-paste-selection",
				[this] { mTerm->action( TerminalShortcutAction::PASTE_SELECTION ); } );
	setCommand( "terminal-copy", [this] { mTerm->action( TerminalShortcutAction::COPY ); } );
	mFindBar = UITerminalFind::New( this );
	setCommand( "terminal-find", [this] { mFindBar->show(); } );
	setCommand( "terminal-find-next", [this] { mTerm->navigateSearch( 1 ); } );
	setCommand( "terminal-find-previous", [this] { mTerm->navigateSearch( -1 ); } );
	setCommand( "terminal-find-close", [this] { mFindBar->hide(); } );
	mKeyBindings.addKeybinds( getDefaultKeybindings() );
	setCommand( "terminal-open-link",
				[this] { Engine::instance()->openURI( mTerm->getSelection() ); } );
	setCommand( "terminal-open-hyperlink", [this] {
		if ( mContextLink.detected ? mTerm->getLinkDetectionEnabled()
								   : mTerm->getOsc8HyperlinksEnabled() &&
										 TerminalDisplay::isHyperlinkAllowed( mContextLink.uri ) )
			openLink( mContextLink );
	} );
	setCommand( "terminal-copy-hyperlink", [this] {
		if ( mContextLink.detected
				 ? mTerm->getLinkDetectionEnabled()
				 : mTerm->getOsc8HyperlinksEnabled() && !mContextLink.uri.empty() )
			getUISceneNode()->getWindow()->getClipboard()->setText( mContextLink.address );
	} );
	subscribeScheduledUpdate();
}

int UITerminal::getContentSize() const {
	if ( mTerm )
		return mTerm->scrollSize() + mTerm->rowCount();
	return 0;
}

void UITerminal::onContentSizeChange() {
	int contentSize( getContentSize() );
	int visibleArea( getVisibleArea() );

	if ( ScrollBarMode::AlwaysOn == mVScrollMode ) {
		mVScroll->setVisible( true )->setEnabled( true );
	} else if ( ScrollBarMode::AlwaysOff == mVScrollMode ) {
		mVScroll->setVisible( false )->setEnabled( false );
	} else {
		bool visible = !mTerm->isAltScr() && contentSize > visibleArea;
		mVScroll->setVisible( visible )->setEnabled( visible );
	}

	mVScroll->setPixelsPosition( getPixelsSize().getWidth() - mVScroll->getPixelsSize().getWidth() -
									 mPaddingPx.Right,
								 mPaddingPx.Top );

	mVScroll->setPixelsHeight( getPixelsSize().getHeight() - mPaddingPx.Top - mPaddingPx.Bottom );

	// Changing the page step resizes the thumb and therefore changes the mouse-to-value mapping.
	// Keep both the thumb and its range stable while an asynchronous drag scroll is in flight.
	if ( mVScroll->isDragging() || mScrollByBar ) {
		mPendingContentSizeChange = true;
		return;
	}
	mPendingContentSizeChange = false;
	updateScrollPosition();
	mVScroll->setPageStep( contentSize > 0 ? ( visibleArea / (Float)contentSize ) : 1.f );
	// This is a worker-to-UI state synchronization, not a user scroll. Feeding it back through
	// onScrollChange() queues a stale absolute position if the worker advances in the meantime.
	syncScrollOffset();
}

const ScrollBarMode& UITerminal::getVerticalScrollMode() const {
	return mVScrollMode;
}

const ScrollViewType& UITerminal::getScrollViewType() const {
	return mViewType;
}

void UITerminal::setScrollViewType( const ScrollViewType& viewType ) {
	if ( viewType != mViewType ) {
		mViewType = viewType;
		onSizeChange();
	}
}

UIScrollBar* UITerminal::getVerticalScrollBar() const {
	return mVScroll;
}

void UITerminal::onAlphaChange() {
	UIWidget::onAlphaChange();
	mVScroll->setAlpha( mAlpha );
}

void UITerminal::onPaddingChange() {
	if ( mTerminalDensity == getUISceneNode()->getPixelDensity() )
		updateTerminalLayout();
	UIWidget::onPaddingChange();
}

int UITerminal::getVisibleArea() const {
	return mTerm ? mTerm->rowCount() : 0;
}

void UITerminal::updateScrollPosition() {
	if ( !mTerm || mVScroll->isDragging() )
		return;
	if ( mScrollByBar ) {
		if ( mPendingScrollCommand != 0 &&
			 mTerm->lastAppliedScrollCommand() < mPendingScrollCommand )
			return;
		mScrollByBar = false;
		mPendingScrollCommand = 0;
	}
	int historySize = mTerm->scrollSize();
	Float val = historySize > 0 ? ( 1.f - mTerm->scrollPosition() / (Float)historySize ) : 1.f;
	mVScroll->setValue( val, false );
}

int UITerminal::getScrollableArea() const {
	int contentSize( getContentSize() );
	int size( getVisibleArea() );
	return contentSize - size;
}

void UITerminal::updateScroll() {
	int initScroll( mScrollOffset );
	syncScrollOffset();

	if ( initScroll != mScrollOffset )
		onScrollChange();
}

void UITerminal::syncScrollOffset() {
	int totalScroll = getScrollableArea();
	mScrollOffset = 0;

	if ( mVScroll->isVisible() && totalScroll > 0 )
		mScrollOffset = totalScroll * mVScroll->getValue();
}

void UITerminal::onScrollChange() {
	if ( !mTerm )
		return;
	int scrollTo = ( getScrollableArea() - mScrollOffset );
	mPendingScrollCommand = mTerm->scrollTo( scrollTo );
	mScrollByBar = mPendingScrollCommand != 0;
}

void UITerminal::setVerticalScrollMode( const ScrollBarMode& Mode ) {
	if ( Mode != mVScrollMode ) {
		mVScrollMode = Mode;
		onContentSizeChange();
	}
}

std::string UITerminal::getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::VScrollMode:
			return getVerticalScrollMode() == ScrollBarMode::Auto
					   ? "auto"
					   : ( getVerticalScrollMode() == ScrollBarMode::AlwaysOn ? "on" : "off" );
		case PropertyId::ScrollBarStyle:
			return mVScroll->getScrollBarType() == UIScrollBar::NoButtons ? "no-buttons"
																		  : "two-buttons";
		case PropertyId::ScrollBarMode:
			return getScrollViewType() == ScrollViewType::Overlay ? "overlay" : "outside";
		default:
			return UITouchDraggableWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UITerminal::getPropertiesImplemented() const {
	auto props = UITouchDraggableWidget::getPropertiesImplemented();
	auto local = { PropertyId::VScrollMode, PropertyId::ScrollBarStyle, PropertyId::ScrollBarMode };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

void UITerminal::executeFile( const std::string& cmd ) {
	if ( mTerm )
		mTerm->executeFile( cmd );
}

void UITerminal::executeBinary( const std::string& binaryPath, const std::string& args ) {
	if ( mTerm )
		mTerm->executeBinary( binaryPath, args );
}

const TerminalColorScheme& UITerminal::getColorScheme() const {
	return mTerm->getColorScheme();
}

void UITerminal::setColorScheme( const TerminalColorScheme& colorScheme ) {
	mTerm->setColorScheme( colorScheme );
}

bool UITerminal::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::ScrollBarMode: {
			std::string val( attribute.asString() );
			String::toLowerInPlace( val );
			if ( "overlay" == val || "inclusive" == val || "inside" == val )
				setScrollViewType( ScrollViewType::Overlay );
			else if ( "outside" == val || "exclusive" == val || "outside" == val )
				setScrollViewType( ScrollViewType::Outside );
			break;
		}
		case PropertyId::VScrollMode: {
			std::string val( attribute.asString() );
			String::toLowerInPlace( val );

			if ( "on" == val )
				setVerticalScrollMode( ScrollBarMode::AlwaysOn );
			else if ( "off" == val )
				setVerticalScrollMode( ScrollBarMode::AlwaysOn );
			else if ( "auto" == val )
				setVerticalScrollMode( ScrollBarMode::Auto );
			break;
		}
		case PropertyId::ScrollBarStyle: {
			std::string val( attribute.asString() );
			String::toLowerInPlace( val );

			if ( "no-buttons" == val || "nobuttons" == val ) {
				mVScroll->setScrollBarStyle( UIScrollBar::NoButtons );
			} else if ( "two-buttons" == val || "twobuttons" == val ) {
				mVScroll->setScrollBarStyle( UIScrollBar::TwoButtons );
			}
			break;
		}
		default:
			return UITouchDraggableWidget::applyProperty( attribute );
	}

	return true;
}

const std::shared_ptr<TerminalDisplay>& UITerminal::getTerm() const {
	return mTerm;
}

void UITerminal::scheduledUpdate( const Time& time ) {
	UITouchDraggableWidget::scheduledUpdate( time );
	if ( !mTerm )
		return;
	// Scene rebinding also changes the effective density.
	if ( mTerminalDensity != getUISceneNode()->getPixelDensity() )
		updateTerminalLayout();
	auto terminal = mTerm;

	auto mousePos = getInput()->getRelativeMousePos();
	bool mouseOutsideBounds =
		mousePos.y < 0 || mousePos.y > getUISceneNode()->getWindow()->getSize().getHeight();
	terminal->update( isMouseOverMeOrChildren() && !mouseOutsideBounds );
	// Also react to modifiers pressed/released over a stationary pointer and new snapshots.
	updateHyperlinkHover( mousePos );
	if ( mFindBar && mFindBar->isVisible() )
		mFindBar->refreshStatus();
	if ( !mVScroll->isDragging() && ( mScrollByBar || mPendingContentSizeChange ) ) {
		updateScrollPosition();
		if ( !mScrollByBar && mPendingContentSizeChange )
			onContentSizeChange();
	}

	if ( terminal->isDirty() && hasVisibility() )
		invalidateDraw();

	if ( ScrollBarMode::AlwaysOn == mVScrollMode ) {
		mVScroll->setVisible( !terminal->isAltScr() )->setEnabled( !terminal->isAltScr() );
	} else if ( ScrollBarMode::Auto == mVScrollMode ) {
		if ( mViewType == ScrollViewType::Overlay && mMouseClock.getElapsedTime() > Seconds( 1 ) &&
			 !mVScroll->isDragging() )
			mVScroll->setVisible( false )->setEnabled( false );
	}
}

const std::string& UITerminal::getTitle() const {
	return mTitle;
}

void UITerminal::setTitle( const std::string& title ) {
	if ( title != mTitle ) {
		mTitle = title;
		mIsCustomTitle = true;
		sendTextEvent( Event::OnTitleChange, title );
	}
}

KeyBindings& UITerminal::getKeyBindings() {
	return mKeyBindings;
}

KeyBindings* UITerminal::getOwnKeyBindings() {
	return &mKeyBindings;
}

Float UITerminal::getFontSize() const {
	return mTerm->getFontSize();
}

void UITerminal::setFontSize( Float fontSize ) {
	mTerm->setFontSize( fontSize );
}

Font* UITerminal::getFont() const {
	return mTerm->getFont();
}

void UITerminal::setFont( Font* font ) {
	mTerm->setFont( font );
	syncFontRenderingConfig();
}

void UITerminal::syncFontRenderingConfig() {
	if ( !mTerm || !getUISceneNode() || !getUISceneNode()->getResourceScope() )
		return;
	const FontService* fontService = nullptr;
	if ( mTerm->getFont() && mTerm->getFont()->getType() == FontType::TTF )
		fontService = static_cast<FontTrueType*>( mTerm->getFont() )->getFontService();
	if ( !fontService )
		fontService = &getUISceneNode()->getResourceScope()->getFontService();
	mTerm->setFontHinting( fontService->getHinting() );
	mTerm->setFontAntialiasing( fontService->getAntialiasing() );
}

void UITerminal::setKeyBindings( const KeyBindings& keyBindings ) {
	mKeyBindings = keyBindings;
}

void UITerminal::addKeyBindingString( const std::string& shortcut, const std::string& command ) {
	mKeyBindings.addKeybindString( shortcut, command );
}

void UITerminal::addKeyBinding( const KeyBindings::Shortcut& shortcut,
								const std::string& command ) {
	mKeyBindings.addKeybind( shortcut, command );
}

void UITerminal::replaceKeyBindingString( const std::string& shortcut,
										  const std::string& command ) {
	mKeyBindings.replaceKeybindString( shortcut, command );
}

void UITerminal::replaceKeyBinding( const KeyBindings::Shortcut& shortcut,
									const std::string& command ) {
	mKeyBindings.replaceKeybind( shortcut, command );
}

void UITerminal::addKeyBindsString( const std::map<std::string, std::string>& binds ) {
	mKeyBindings.addKeybindsString( binds );
}

void UITerminal::addKeyBinds( const KeyBindings::ShortcutMap& binds ) {
	mKeyBindings.addKeybinds( binds );
}

bool UITerminal::execute( const std::string& command ) {
	auto cmdIt = mCommands.find( command );
	if ( cmdIt != mCommands.end() ) {
		cmdIt->second();
		return true;
	}
	return false;
}

void UITerminal::setCommands( const std::map<std::string, TerminalCommand>& cmds ) {
	mCommands.insert( cmds.begin(), cmds.end() );
}

void UITerminal::setCommand( const std::string& command, const UITerminal::TerminalCommand& func ) {
	mCommands[command] = func;
}

bool UITerminal::hasCommand( const std::string& command ) {
	return mCommands.find( command ) != mCommands.end();
}

std::vector<std::string> UITerminal::getCommandList() const {
	std::vector<std::string> commands;
	commands.reserve( mCommands.size() );
	for ( const auto& [name, command] : mCommands )
		commands.push_back( name );
	return commands;
}

bool UITerminal::getExclusiveMode() const {
	return mExclusiveMode;
}

void UITerminal::setExclusiveMode( bool exclusiveMode ) {
	mExclusiveMode = exclusiveMode;
}

bool UITerminal::isUsingCustomTitle() const {
	return mIsCustomTitle;
}

Uint32 UITerminal::onTextInput( const TextInputEvent& event ) {
	Input* input = getInput();

	if ( !event.isValid( input ) )
		return 0;

	mTerm->onTextInput( event.getChar() );
	return 1;
}

Uint32 UITerminal::onTextEditing( const TextEditingEvent& event ) {
	UIWidget::onTextEditing( event );
	if ( mTerm ) {
		mTerm->onTextEditing( event.getText(), event.getStart(), event.getLength() );
		invalidateDraw();
		return 1;
	}
	return 0;
}

Uint32 UITerminal::onKeyDown( const KeyEvent& event ) {
	updateHyperlinkHover( getInput()->getRelativeMousePos() );
	if ( mUISceneNode->getUIEventDispatcher()->justGainedFocus() )
		return 0;

	if ( !mTerm->isRegisteredShortcut( event.getKeyCode(), event.getMod() ) ) {
		std::string cmd =
			mKeyBindings.getCommandFromKeyBind( { event.getKeyCode(), event.getMod() } );
		if ( !cmd.empty() && ( !mExclusiveMode || cmd == getExclusiveModeToggleCommandName() ) ) {
			mTerm->suppressKeyUp( event.getScancode() );
			execute( cmd );
			return 1;
		}
	}

	mTerm->onKeyDown( event.getKeyCode(), event.getChar(), event.getMod(), event.getScancode(),
					  event.isRepeat() );
	return 1;
}

Uint32 UITerminal::onKeyUp( const KeyEvent& event ) {
	updateHyperlinkHover( getInput()->getRelativeMousePos() );
	if ( mTerm )
		mTerm->onKeyUp( event.getKeyCode(), event.getChar(), event.getMod(), event.getScancode() );
	return 1;
}

Uint32 UITerminal::onMouseMove( const Vector2i& position, const Uint32& flags ) {
	updateHyperlinkHover( position );
	if ( !mPressedHyperlink.empty() )
		return 1;
	if ( mViewType == ScrollViewType::Overlay && ScrollBarMode::Auto == mVScrollMode ) {
		mMouseClock.restart();
		bool visible = !mTerm->isAltScr() && getContentSize() > getVisibleArea();
		mVScroll->setVisible( visible )->setEnabled( visible );
	}

	if ( getUISceneNode()->getUIEventDispatcher()->isNodeDragging() )
		return 0;

	mTerm->onMouseMove( position, flags );
	return 1;
}

Uint32 UITerminal::onMouseLeave( const Vector2i& position, const Uint32& flags ) {
	mTerm->clearHyperlinkHover();
	if ( mHyperlinkHandCursor && getEventDispatcher()->getMouseOverNode() == this )
		getUISceneNode()->setCursor( getCursor() );
	mHyperlinkHandCursor = false;
	invalidateDraw();
	return UITouchDraggableWidget::onMouseLeave( position, flags );
}

bool UITerminal::isHyperlinkModifierPressed() const {
	return getInput()->getSanitizedModState() == KeyMod::getDefaultModifier();
}

void UITerminal::updateHyperlinkHover( const Vector2i& position ) {
	// A release outside the widget, or one lost to another window, must not keep links disabled.
	if ( mForwardedLeftButton && !getInput()->isMouseLeftPressed() )
		mForwardedLeftButton = false;
	const bool over = getEventDispatcher()->getMouseOverNode() == this;
	const bool focusedWindow =
		getUISceneNode()->getWindow()->hasInputFocus() || Runtime::isOffscreen();
	mTerm->updateHyperlinkHover( position,
								 over && focusedWindow && !mCurrentMenu && !mForwardedLeftButton &&
									 !getUISceneNode()->getUIEventDispatcher()->isNodeDragging() &&
									 isHyperlinkModifierPressed() );
	const bool hand = !mTerm->getHoveredHyperlink().empty();
	if ( over && ( hand || mHyperlinkHandCursor ) )
		getUISceneNode()->setCursor( hand ? Cursor::Hand : getCursor() );
	mHyperlinkHandCursor = hand;
	// Hidden tabs and panels retain dirty content until they are drawn again. Do not let
	// their hover updates continuously invalidate the visible scene in the meantime.
	if ( mTerm->isDirty() && hasVisibility() )
		invalidateDraw();
}

void UITerminal::setLinkOpener( LinkOpener opener ) {
	mLinkOpener = std::move( opener );
}

void UITerminal::openLink( const TerminalDisplay::Link& link ) {
	if ( mLinkOpener && mLinkOpener( link ) )
		return;
	auto threadPool = getUISceneNode()->getThreadPool();
	if ( link.location.empty() || !threadPool ) {
		Engine::instance()->openURI( link.uri );
		return;
	}
	// Finding the default application reads the desktop's associations from disk.
	threadPool->run( [link, lifetime = mLifetime.weakHandle()] {
		if ( !TerminalLinks::openAtLocation( link.address, link.location ) )
			lifetime.run( [uri = link.uri]( UITerminal* ) { Engine::instance()->openURI( uri ); } );
	} );
}

Uint32 UITerminal::onMouseDown( const Vector2i& position, const Uint32& flags ) {
	// The precise wheel path retains magnitude and fractions; legacy button bits do neither.
	if ( flags && !( flags & ~( EE_BUTTONS_WUWD | EE_BUTTONS_WLWR ) ) )
		return 1;

	if ( getUISceneNode()->getUIEventDispatcher()->isNodeDragging() )
		return 0;

	if ( !mPressedHyperlink.empty() && ( flags & EE_BUTTON_LMASK ) )
		return 1;
	if ( !mForwardedLeftButton && flags == EE_BUTTON_LMASK && isHyperlinkModifierPressed() ) {
		auto link = mTerm->getLinkAt( position );
		if ( link && ( link->detected || TerminalDisplay::isHyperlinkAllowed( link->uri ) ) ) {
			mPressedHyperlink = std::move( link->uri );
			getInput()->captureMouse( true );
			return 1;
		}
	}
	if ( flags & EE_BUTTON_LMASK )
		mForwardedLeftButton = true;
	updateHyperlinkHover( position );
	mTerm->onMouseDown( position, flags );
	return 1;
}

Uint32 UITerminal::onMouseDoubleClick( const Vector2i& position, const Uint32& flags ) {
	if ( !mPressedHyperlink.empty() && ( flags & EE_BUTTON_LMASK ) )
		return 1;
	mTerm->onMouseDoubleClick( position, flags );
	return 1;
}

Uint32 UITerminal::onMouseUp( const Vector2i& position, const Uint32& flags ) {
	if ( !mPressedHyperlink.empty() && ( flags & EE_BUTTON_LMASK ) ) {
		// Consume the matching release even if the modifier or snapshot changed while held.
		auto pressed = std::move( mPressedHyperlink );
		mPressedHyperlink.clear();
		getInput()->captureMouse( false );
		if ( auto link = mTerm->getLinkAt( position ); link && link->uri == pressed )
			openLink( *link );
		return 1;
	}
	if ( flags & EE_BUTTON_LMASK )
		mForwardedLeftButton = false;
	updateHyperlinkHover( position );
	if ( ( flags & EE_BUTTON_RMASK ) && !mTerm->isAppCapturingMouse() ) {
		onCreateContextMenu( position, flags );
		return 1;
	}
	const Uint32 modifiers = getInput()->getSanitizedModState();
	if ( ( modifiers == 0 || modifiers == KEYMOD_SHIFT ) && supportsScrollController() &&
		 ( flags & ( EE_BUTTON_WUMASK | EE_BUTTON_WDMASK | EE_BUTTON_WLMASK | EE_BUTTON_WRMASK ) ) )
		return 1;
	mTerm->onMouseUp( position, flags );
	return 1;
}

Uint32 UITerminal::onMouseWheel( const Vector2f& offset, bool ) {
	if ( !mTerm )
		return 0;
	const Uint32 modifiers = getInput()->getSanitizedModState();
	if ( offset == Vector2f::Zero )
		return 0;
	// Shift overrides application mouse capture for local selection and main-screen scrolling.
	const bool selectionOverride =
		mTerm->isAppCapturingMouse() && ( modifiers & KEYMOD_SHIFT ) != 0;
	if ( mTerm->isAltScr() || ( mTerm->isAppCapturingMouse() && !selectionOverride ) ) {
		if ( getUISceneNode()->getUIEventDispatcher()->isNodeDragging() )
			return 1;
		if ( !selectionOverride )
			mTerm->onMouseWheel( offset );
		return 1;
	}
	if ( modifiers != 0 && modifiers != KEYMOD_SHIFT )
		return 1;
	if ( offset.y == 0.f )
		return 0;

	const Float rows = modifiers == KEYMOD_SHIFT ? getVisibleArea() : mTerm->getClickStep();
	const Float multiplier = rows * mTerm->getLineHeight();
	const Float factor = getWheelScrollFactor( offset.y );
	return scrollBy( { 0.f, -factor * multiplier }, std::abs( factor ) ) ? 1 : 0;
}

bool UITerminal::supportsScrollController() const {
	return true;
}

Vector2f UITerminal::getScrollControllerPosition() const {
	const int scrollableArea = eemax( 0, getScrollableArea() );
	const Float lineHeight = mTerm ? mTerm->getLineHeight() : 0.f;
	return { 0.f, mTerm ? eeclamp( static_cast<Float>( scrollableArea ) -
									   static_cast<Float>( mTerm->scrollPosition() ),
								   0.f, static_cast<Float>( scrollableArea ) ) *
							  lineHeight
						: 0.f };
}

Vector2f UITerminal::getScrollControllerMaxPosition() const {
	return { 0.f, static_cast<Float>( eemax( 0, getScrollableArea() ) ) *
					  ( mTerm ? mTerm->getLineHeight() : 0.f ) };
}

void UITerminal::setScrollControllerPosition( const Vector2f& position ) {
	const int scrollableArea = getScrollableArea();
	const Float lineHeight = mTerm ? mTerm->getLineHeight() : 0.f;
	if ( scrollableArea <= 0 || lineHeight <= 0.f )
		return;

	const int scrollOffset = static_cast<int>(
		eefloor( eeclamp( position.y / lineHeight, 0.f, static_cast<Float>( scrollableArea ) ) ) );
	if ( scrollOffset == mScrollOffset )
		return;

	mScrollOffset = scrollOffset;
	mVScroll->setValue( static_cast<Float>( mScrollOffset ) / scrollableArea, false );
	onScrollChange();
}

void UITerminal::onPositionChange() {
	mTerm->setPosition( mScreenPos.trunc() );
	UIWidget::onPositionChange();
}

void UITerminal::onSizeChange() {
	if ( mTerminalDensity == getUISceneNode()->getPixelDensity() )
		updateTerminalLayout();
	UIWidget::onSizeChange();
}

void UITerminal::onBeforePixelDensityReflow( UIDensityReflow& reflow ) {
	UITouchDraggableWidget::onBeforePixelDensityReflow( reflow );
	// Publish one resize once the font, viewport and scrollbar share the new density.
	reflow.restoreAfterLayout( [this] { updateTerminalLayout(); } );
}

void UITerminal::updateTerminalLayout() {
	if ( !mTerm )
		return;
	const Float density = getUISceneNode()->getPixelDensity();
	const Float fontSize = mTerm->getFontSize() * ( density / mTerminalDensity );
	if ( density != mTerminalDensity )
		mTerm->setHostUIScale( density );
	mTerminalDensity = density;
	mTerm->setLayout(
		getPixelsSize(),
		{ mPaddingPx.Left, mPaddingPx.Top,
		  mPaddingPx.Right +
			  ( mViewType == ScrollViewType::Outside ? mVScroll->getPixelsSize().getWidth() : 0.f ),
		  mPaddingPx.Bottom },
		fontSize );
	onContentSizeChange();
	if ( mFindBar && mFindBar->isVisible() )
		mFindBar->updatePosition();
}

bool UITerminal::isFocusAlwaysVisible() const {
	return true;
}

Uint32 UITerminal::onFocus( NodeFocusReason reason ) {
	getUISceneNode()->getWindow()->startTextInput();
	updateScreenPos();
	mTerm->setPosition( mScreenPos.trunc() );
	mTerm->setFocus( true );
	invalidateDraw();
	return UIWidget::onFocus( reason );
}

Uint32 UITerminal::onFocusLoss() {
	mTerm->clearHyperlinkHover();
	if ( mHyperlinkHandCursor && getEventDispatcher()->getMouseOverNode() == this )
		getUISceneNode()->setCursor( getCursor() );
	mHyperlinkHandCursor = false;
	mForwardedLeftButton = false;
	if ( !mPressedHyperlink.empty() ) {
		// The matching release can be delivered elsewhere; do not swallow the next click.
		mPressedHyperlink.clear();
		getInput()->captureMouse( false );
	}
	getUISceneNode()->getWindow()->stopTextInput();
	Node* focusNode = getEventDispatcher()->getFocusNode();
	const bool scrollBarFocus = focusNode == mVScroll || mVScroll->isParentOf( focusNode );
	if ( !scrollBarFocus ) {
		mTerm->clearSuppressedKeys();
		mTerm->setFocus( false );
	}
	invalidateDraw();
	return UIWidget::onFocusLoss();
}

Uint32 UITerminal::onMessage( const NodeMessage* msg ) {
	if ( msg->getMsg() == NodeMessage::Focus &&
		 ( msg->getSender() == mVScroll || mVScroll->isParentOf( msg->getSender() ) ) ) {
		// The scrollbar is part of the terminal. Keep keyboard/PTY focus on the terminal instead
		// of reporting a transient focus-out/focus-in pair to the application.
		setFocus();
	}
	return UITouchDraggableWidget::onMessage( msg );
}

void UITerminal::createDefaultContextMenuOptions( UIPopUpMenu* menu ) {
	if ( !mCreateDefaultContextMenuOptions )
		return;

	menuAdd( menu, i18n( "uiterminal_copy", "Copy" ), "copy", "terminal-copy" )
		->setEnabled( mTerm->hasSelection() );
	menuAdd( menu, i18n( "uiterminal_paste", "Paste" ), "paste", "terminal-paste" )
		->setEnabled( !getUISceneNode()->getWindow()->getClipboard()->getText().empty() );

	if ( mContextLink.detected ) {
		menuAdd( menu, i18n( "uiterminal_open_link", "Open Link" ), "earth",
				 "terminal-open-hyperlink" );
		menuAdd( menu, i18n( "uiterminal_copy_link_address", "Copy Link Address" ), "copy",
				 "terminal-copy-hyperlink" );
	} else if ( !mContextLink.uri.empty() ) {
		menuAdd( menu, i18n( "uiterminal_open_hyperlink", "Open Hyperlink" ), "earth",
				 "terminal-open-hyperlink" )
			->setEnabled( TerminalDisplay::isHyperlinkAllowed( mContextLink.uri ) );
		menuAdd( menu, i18n( "uiterminal_copy_hyperlink", "Copy Hyperlink Address" ), "copy",
				 "terminal-copy-hyperlink" );
	}

	if ( mTerm->hasSelection() ) {
		auto sel( mTerm->getSelection() );

		if ( LuaPattern::hasMatches( sel, LuaPattern::getURIPattern() ) ) {
			menuAdd( menu, i18n( "uiterminal_open_link", "Open Link" ), "earth",
					 "terminal-open-link" );
		}
	}

	menu->addSeparator();
	menuAdd( menu, i18n( "uiterminal_find", "Find..." ), "search", "terminal-find" );
}

DrawablePtr UITerminal::findIcon( const std::string& name ) {
	UIIcon* icon = getUISceneNode()->findIcon( name );
	return icon ? icon->createDrawable( PixelDensity::dpToPxI( mMenuIconSize ) ) : DrawablePtr{};
}

UIMenuItem* UITerminal::menuAdd( UIPopUpMenu* menu, const String& translateString,
								 const std::string& icon, const std::string& cmd ) {
	UIMenuItem* menuItem =
		menu->add( translateString, findIcon( icon ), mKeyBindings.getCommandKeybindString( cmd ) );
	menuItem->setId( cmd );
	return menuItem;
}

bool UITerminal::onCreateContextMenu( const Vector2i& position, const Uint32& flags ) {
	// The close of the menu is deferred, and a menu can be requested while another one is open.
	if ( mCurrentMenu ) {
		mCurrentMenu->dismiss();
		mCurrentMenu = nullptr;
	}

	UIPopUpMenu* menu = UIPopUpMenu::New();

	auto link = mTerm->getLinkAt( position );
	mContextLink = link ? std::move( *link ) : TerminalDisplay::Link{};
	createDefaultContextMenuOptions( menu );

	ContextMenuEvent event( this, menu, Event::OnCreateContextMenu, position, flags );
	sendEvent( &event );

	if ( menu->getCount() == 0 ) {
		mContextLink = {};
		menu->close();
		return false;
	}

	menu->setCloseOnHide( true );
	menu->on( Event::OnMenuHide, [this]( const Event* event ) {
		const auto* menu = event->getNode();
		const auto* focus = getEventDispatcher()->getFocusNode();
		if ( focus && ( focus == menu || menu->isParentOf( focus ) ) && !inClosingTree() &&
			 hasVisibility() && isEnabled() )
			setFocus();
	} );
	menu->on( Event::OnItemClicked, [this]( const Event* event ) {
		if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) )
			return;
		UIMenuItem* item = event->getNode()->asType<UIMenuItem>();
		std::string txt( item->getId() );
		execute( txt );
	} );

	Vector2f pos( position.asFloat() );
	menu->nodeToWorldTranslation( pos );
	UIMenu::findBestMenuPos( pos, menu );
	menu->setPixelsPosition( pos );
	menu->show();
	mMenuCloseConnection = menu->connect( Event::OnClose, [this]( const Event* ) {
		mCurrentMenu = nullptr;
		mContextLink = {};
	} );
	mCurrentMenu = menu;
	return true;
}

void UITerminal::restart() {
	auto* scene = getUISceneNode();
	TerminalSessionOptions options;
	options.hostUIScale = scene->getPixelDensity();
	options.programResume = mTerm->isProgramResumeEnabled();
	if ( mTerm && mTerminalEventCallbackId )
		mTerm->popEventCallback( mTerminalEventCallbackId );
	mTerm = TerminalDisplay::create(
		scene->getWindow(), mTerm->getFont(), mTerm->getFontSize(), mTerm->getSize(),
		mTerm->getProgram(), mTerm->getArgs(), mTerm->getWorkingDir(), mTerm->getHistorySize(),
		nullptr, mTerm->useFrameBuffer(), mTerm->getKeepAlive(), mTerm->getEnv(), options );
	mTerminalEventCallbackId = 0;
	registerNewTerminal();
	syncFontRenderingConfig();
}

}} // namespace eterm::UI
