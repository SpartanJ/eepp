#include <eepp/graphics/framebuffer.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/scene/actions/actions.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/scene/scenenode.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uieventdispatcher.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uirelativelayout.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/displaymanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/runtime.hpp>

#include <array>

#include <nlohmann/json.hpp>

#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

namespace EE { namespace UI {

/** The title of a window, which is placed by how its text is aligned. */
class WindowTitle : public UITextView {
  public:
	std::function<void()> onAligned;

	WindowTitle() : UITextView( "window::title" ) {}

  protected:
	void onAlignChange() override {
		UITextView::onAlignChange();
		if ( onAligned )
			onAligned();
	}
};

UIWindow* UIWindow::NewOpt( UIWindow::WindowBaseContainerType type,
							const StyleConfig& windowStyleConfig ) {
	return eeNew( UIWindow, ( type, windowStyleConfig ) );
}

UIWindow* UIWindow::New() {
	return eeNew( UIWindow, ( SIMPLE_LAYOUT ) );
}

UIWindow* UIWindow::NewVBox() {
	return eeNew( UIWindow, ( VERTICAL_LINEAR_LAYOUT ) );
}

UIWindow* UIWindow::NewHBox() {
	return eeNew( UIWindow, ( HORIZONTAL_LINEAR_LAYOUT ) );
}

UIWindow* UIWindow::NewRelLay() {
	return eeNew( UIWindow, ( RELATIVE_LAYOUT ) );
}

UIWindow* UIWindow::NewInApplicationWindow( UIApplication& application,
											const EE::Window::WindowSettings& windowSettings,
											WindowBaseContainerType type,
											const StyleConfig& windowStyleConfig,
											const EE::Window::ContextSettings& contextSettings,
											bool modal, ApplicationWindowPosition position ) {
	return createInApplicationWindow(
		application, windowSettings,
		[type, windowStyleConfig] { return NewOpt( type, windowStyleConfig ); }, contextSettings,
		modal, position );
}

UIWindow* UIWindow::createInApplicationWindow( UIApplication& application,
											   const EE::Window::WindowSettings& windowSettings,
											   const std::function<UIWindow*()>& windowFactory,
											   const EE::Window::ContextSettings& contextSettings,
											   bool modal, ApplicationWindowPosition position ) {
	bool supportsMultipleNativeWindows = Runtime::mode() != RuntimeMode::Terminal;
#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	supportsMultipleNativeWindows = false;
#endif
	if ( !supportsMultipleNativeWindows ) {
		(void)contextSettings;
		(void)position;
		auto* ui = application.getUI();
		if ( nullptr == ui )
			return nullptr;

		auto context = ui->makeCurrent();
		auto* uiWindow = windowFactory();
		if ( nullptr == uiWindow )
			return nullptr;

		Uint32 windowFlags = uiWindow->getWinFlags();
		uiWindow->setWindowFlags( modal ? windowFlags | UI_WIN_MODAL
										: windowFlags & ~UI_WIN_MODAL );
		if ( !windowSettings.Title.empty() )
			uiWindow->setTitle( windowSettings.Title );

		const Sizef requestedSize( windowSettings.Width, windowSettings.Height );
		const Sizef minimumSize( uiWindow->getMinWindowSizeWithDecoration() );
		uiWindow->setSizeWithDecoration(
			eemax( requestedSize.getWidth(), minimumSize.getWidth() ),
			eemax( requestedSize.getHeight(), minimumSize.getHeight() ) );
		if ( !( windowSettings.Style & WindowStyle::Hidden ) )
			uiWindow->showWhenReady();
		return uiWindow;
	}

#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	const bool showHostWindow = !( windowSettings.Style & WindowStyle::Hidden );
	EE::Window::WindowSettings hiddenWindowSettings( windowSettings );
	hiddenWindowSettings.Style |= WindowStyle::Hidden;
	auto* ui = application.createWindow( hiddenWindowSettings, contextSettings );
	if ( nullptr == ui )
		return nullptr;

	auto context = ui->makeCurrent();
	auto* layout = UIRelativeLayout::New();
	layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	layout->setParent( ui->getRoot() );
	auto* uiWindow = windowFactory();
	if ( nullptr == uiWindow )
		return nullptr;
	uiWindow->setWindowFlags( ( uiWindow->getWinFlags() & ~UI_WIN_MODAL ) | UI_WIN_NO_DECORATION );
	uiWindow->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	uiWindow->setPosition( 0, 0 );
	uiWindow->setParent( layout );

	auto* window = ui->getWindow();
	// The application window provides the decoration. The UIWindow decoration was explicitly
	// disabled above, so its border/title sizes must not affect the native client-area minimum.
	const Sizef minimumSizePx = PixelDensity::dpToPx( uiWindow->getMinWindowSize() );
	const Float windowScale = window->getScale();
	const Sizei minimumSize( eeceil( minimumSizePx.getWidth() / windowScale ),
							 eeceil( minimumSizePx.getHeight() / windowScale ) );
	window->setMinimumSize( minimumSize.getWidth(), minimumSize.getHeight() );
	const Sizei windowSize = window->getSizeInScreenCoordinates();
	if ( windowSize.getWidth() < minimumSize.getWidth() ||
		 windowSize.getHeight() < minimumSize.getHeight() ) {
		window->setSize( eemax( windowSize.getWidth(), minimumSize.getWidth() ),
						 eemax( windowSize.getHeight(), minimumSize.getHeight() ) );
	}
	auto* primaryWindow = application.getWindow();
	if ( modal && nullptr != primaryWindow && primaryWindow != window &&
		 !window->setModalFor( primaryWindow ) )
		Log::warning( "UIWindow failed to make its application window modal" );
	uiWindow->mApplicationWindowCloseCallback = [&application, window] {
		application.closeWindow( window );
	};
	uiWindow->showWhenReady();
	if ( showHostWindow )
		window->show();
	if ( position == ApplicationWindowPosition::CenteredOnPrimary && nullptr != primaryWindow &&
		 primaryWindow != window ) {
		const Vector2i primaryPosition = primaryWindow->getPosition();
		const Sizei primarySize = primaryWindow->getSizeInScreenCoordinates();
		const Sizei dialogSize = window->getSizeInScreenCoordinates();
		Vector2i dialogPosition(
			primaryPosition.x + ( primarySize.getWidth() - dialogSize.getWidth() ) / 2,
			primaryPosition.y + ( primarySize.getHeight() - dialogSize.getHeight() ) / 2 );
		auto* displayManager = Engine::instance()->getDisplayManager();
		const Vector2i primaryCenter( primaryPosition.x + primarySize.getWidth() / 2,
									  primaryPosition.y + primarySize.getHeight() / 2 );
		for ( int i = 0; i < displayManager->getDisplayCount(); ++i ) {
			auto* display = displayManager->getDisplayIndex( i );
			if ( nullptr == display || !display->getBounds().contains( primaryCenter ) )
				continue;
			const Rect usableBounds = display->getUsableBounds();
			const Rect border = window->getBorderSize();
			const int minimumX = usableBounds.Left + border.Left;
			const int minimumY = usableBounds.Top + border.Top;
			const int maximumX = usableBounds.Right - dialogSize.getWidth() - border.Right;
			const int maximumY = usableBounds.Bottom - dialogSize.getHeight() - border.Bottom;
			dialogPosition.x =
				maximumX < minimumX ? minimumX : eeclamp( dialogPosition.x, minimumX, maximumX );
			dialogPosition.y =
				maximumY < minimumY ? minimumY : eeclamp( dialogPosition.y, minimumY, maximumY );
			break;
		}
		window->setPosition( dialogPosition.x, dialogPosition.y );
	}
	return uiWindow;
#else
	return nullptr;
#endif
}

UIWindow::UIWindow( UIWindow::WindowBaseContainerType type ) : UIWindow( type, StyleConfig() ) {}

UIWindow::UIWindow( UIWindow::WindowBaseContainerType type, const StyleConfig& windowStyleConfig ) :
	UIWidget( "window" ),
	mFrameBuffer( nullptr ),
	mStyleConfig( windowStyleConfig ),
	mWindowDecoration( NULL ),
	mBorderLeft( NULL ),
	mBorderRight( NULL ),
	mBorderBottom( NULL ),
	mContainer( NULL ),
	mButtonClose( NULL ),
	mButtonMinimize( NULL ),
	mButtonMaximize( NULL ),
	mTitle( NULL ),
	mModalNode( NULL ),
	mResizeType( RESIZE_NONE ),
	mFrameBufferBound( false ),
	mKeyBindings( getEventDispatcher()->getInput() ) {
	subscribeScheduledUpdate();

	bool loading = isSceneNodeLoading();
	mUISceneNode->setIsLoading( true );

	mNodeFlags |= NODE_FLAG_WINDOW | NODE_FLAG_VIEW_DIRTY;
	mFlags |= UI_OWNS_CHILDREN_POSITION;

	setHorizontalAlign( UI_HALIGN_CENTER );

	if ( NULL != getUISceneNode() )
		getUISceneNode()->windowAdd( this );

	switch ( type ) {
		case VERTICAL_LINEAR_LAYOUT:
			mContainer = UILinearLayout::NewWithTag( "window::container", UIOrientation::Vertical );
			break;
		case HORIZONTAL_LINEAR_LAYOUT:
			mContainer =
				UILinearLayout::NewWithTag( "window::container", UIOrientation::Horizontal );
			break;
		case RELATIVE_LAYOUT:
			mContainer = UIRelativeLayout::NewWithTag( "window::container" );
			break;
		case SIMPLE_LAYOUT:
		default:
			mContainer = UIWidget::NewWithTag( "window::container" );
			break;
	}

	setId( "window" );

	mContainer->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	mContainer->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
	mContainer->setParent( this );
	mContainer->setClipType( ClipType::ContentBox );
	mContainer->enableReportSizeChangeToChildren();
	mContainer->on( Event::OnPositionChange,
					[this]( auto event ) { onContainerPositionChange( event ); } );

	updateWinFlags();

	setAlpha( mStyleConfig.BaseAlpha );

	applyDefaultTheme();

	runOnMainThread( [this]() { onWindowReady(); } );

	mUISceneNode->setIsLoading( loading );
}

void UIWindow::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UIWidget::onPixelDensityChange( oldDensity, newDensity );
	mShadowOffset *= newDensity / oldDensity;
	onSizeChange();
}

UIWindow::~UIWindow() {
	mClosing = true;
	if ( NULL != getUISceneNode() && !getUISceneNode()->isClosing() &&
		 !SceneManager::instance()->isShuttingDown() ) {
		if ( NULL != mModalNode ) {
			mModalNode->setEnabled( false );
			mModalNode->setVisible( false );
			mModalNode->close();
		}

		getUISceneNode()->windowRemove( this );

		if ( isParentOf( getEventDispatcher()->getFocusNode() ) )
			getUISceneNode()->setFocusLastWindow( this );
	}

	sendCommonEvent( Event::OnWindowClose );

	mFrameBuffer.reset();
}

void UIWindow::onContainerPositionChange( const Event* ) {
	if ( NULL == mContainer )
		return;

	if ( mBorderTop ) {
		// During density reflow the container can be updated before the snapped frame.
		// Its transient offset is not a request to move the window.
		if ( mUISceneNode && mUISceneNode->isDensityTransitionNode( this ) )
			return;

		const Vector2f expected( mBorderLeft->getPixelsSize().getWidth() + mPaddingPx.Left,
								 mBorderTop->getPixelsPosition().y +
									 mBorderTop->getPixelsSize().getHeight() + mPaddingPx.Top );
		const Vector2f delta = mContainer->getPixelsPosition() - expected;
		if ( std::abs( delta.x ) > 0.001f || std::abs( delta.y ) > 0.001f ) {
			mContainer->setPixelsPosition( expected );
			setPosition( mDpPos + PixelDensity::pxToDp( delta ) );
		}
		return;
	}

	Vector2f PosDiff =
		mContainer->getPosition() -
		Vector2f(
			NULL != mBorderLeft ? mBorderLeft->getSize().getWidth() + mPadding.Left : mPadding.Left,
			getTitlebarLayoutHeight() + mPadding.Top );

	if ( PosDiff.x != 0 || PosDiff.y != 0 ) {
		mContainer->setPosition(
			NULL != mBorderLeft ? mBorderLeft->getSize().getWidth() : 0,
			getTitlebarLayoutHeight() );

		setPosition( mDpPos + PosDiff );
	}
}

void UIWindow::updateWinFlags() {
	bool needsUpdate = false;
	bool buttonRemoved = false;

	writeNodeFlag( NODE_FLAG_FRAME_BUFFER,
				   ( mStyleConfig.WinFlags & UI_WIN_FRAME_BUFFER ) ? 1 : 0 );

	if ( ( mStyleConfig.WinFlags & UI_WIN_FRAME_BUFFER ) ) {
		if ( NULL == mFrameBuffer )
			createFrameBuffer();
	} else {
		mFrameBuffer.reset();
	}

	if ( NULL != mContainer && ( mStyleConfig.WinFlags & UI_WIN_DRAGGABLE_CONTAINER ) ) {
		mContainer->setDragEnabled( true );
	} else {
		setDragEnabled( false );
	}

	if ( !( mStyleConfig.WinFlags & UI_WIN_NO_DECORATION ) ) {
		if ( NULL == mWindowDecoration ) {
			mWindowDecoration = UIWidget::NewWithTag( "window::decoration" );
			mWindowDecoration->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
		}

		auto cb = [this]( const Event* ) { onSizeChange(); };

		mWindowDecoration->setParent( this );
		mWindowDecoration->setVisible( true );
		mWindowDecoration->setEnabled( false );

		if ( NULL == mBorderLeft ) {
			mBorderLeft = UIWidget::NewWithTag( "window::border::left" );
			mBorderLeft->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
		}

		mBorderLeft->setParent( this );
		mBorderLeft->setEnabled( true );
		mBorderLeft->setVisible( true );

		if ( NULL == mBorderRight ) {
			mBorderRight = UIWidget::NewWithTag( "window::border::right" );
			mBorderRight->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
		}

		mBorderRight->setParent( this );
		mBorderRight->setEnabled( true );
		mBorderRight->setVisible( true );

		if ( NULL == mBorderBottom ) {
			mBorderBottom = UIWidget::NewWithTag( "window::border::bottom" );
			mBorderBottom->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
		}

		mBorderBottom->setParent( this );
		mBorderBottom->setEnabled( true );
		mBorderBottom->setVisible( true );

		if ( mStyleConfig.WinFlags & UI_WIN_CLOSE_BUTTON ) {
			if ( NULL == mButtonClose ) {
				mButtonClose = UIWidget::NewWithTag( "window::close" );
				mButtonClose->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
				mButtonClose->on( Event::OnSizeChange, cb );
				needsUpdate = true;
			}

			mButtonClose->setParent( this );
			mButtonClose->setVisible( true );
			mButtonClose->setEnabled( true );
		} else if ( NULL != mButtonClose ) {
			mButtonClose->setVisible( false )->setEnabled( false )->close();
			mButtonClose = NULL;
			buttonRemoved = true;
		}

		if ( isMaximizable() ) {
			if ( NULL == mButtonMaximize ) {
				mButtonMaximize = UIWidget::NewWithTag( "window::maximize" );
				mButtonMaximize->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
				mButtonMaximize->on( Event::OnSizeChange, cb );
				needsUpdate = true;
			}

			mButtonMaximize->setParent( this );
			mButtonMaximize->setVisible( true );
			mButtonMaximize->setEnabled( true );
		} else if ( NULL != mButtonMaximize ) {
			mButtonMaximize->setVisible( false )->setEnabled( false )->close();
			mButtonMaximize = NULL;
			buttonRemoved = true;
		}

		if ( mStyleConfig.WinFlags & UI_WIN_MINIMIZE_BUTTON ) {
			if ( NULL == mButtonMinimize ) {
				mButtonMinimize = UIWidget::NewWithTag( "window::minimize" );
				mButtonMinimize->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
				mButtonMinimize->on( Event::OnSizeChange, cb );
				needsUpdate = true;
			}

			mButtonMinimize->setParent( this );
			mButtonMinimize->setVisible( true );
			mButtonMinimize->setEnabled( true );
		} else if ( NULL != mButtonMinimize ) {
			mButtonMinimize->setVisible( false )->setEnabled( false )->close();
			mButtonMinimize = NULL;
			buttonRemoved = true;
		}

		if ( NULL != mTitle ) {
			mTitle->setVisible( true );
			mTitle->toFront();
		}

		setDragEnabled( true );
	} else {
		if ( NULL != mWindowDecoration ) {
			mWindowDecoration->close();
			mWindowDecoration = NULL;
		}

		if ( NULL != mBorderLeft ) {
			mBorderLeft->close();
			mBorderLeft = NULL;
		}

		if ( NULL != mBorderRight ) {
			mBorderRight->close();
			mBorderRight = NULL;
		}

		if ( NULL != mBorderBottom ) {
			mBorderBottom->close();
			mBorderBottom = NULL;
		}

		if ( NULL != mButtonClose ) {
			mButtonClose->close();
			mButtonClose = NULL;
		}

		if ( NULL != mButtonMaximize ) {
			mButtonMaximize->close();
			mButtonMaximize = NULL;
		}

		if ( NULL != mButtonMinimize ) {
			mButtonMinimize->close();
			mButtonMinimize = NULL;
		}

		if ( NULL != mButtonClose ) {
			mButtonClose->close();
			mButtonClose = NULL;
		}

		if ( NULL != mContainer )
			mContainer->setPosition( 0, 0 );

		if ( NULL != mTitle )
			mTitle->setVisible( false );

		fixChildrenSize();
	}

	updateDrawInvalidator( true );

	if ( isModal() && NULL == mModalNode ) {
		createModalNode();
	} else if ( !isModal() && NULL != mModalNode ) {
		// The modal blocker is parented to the scene, not to the window. It must be removed when
		// UI_WIN_MODAL is cleared or it will continue winning hit tests over the entire scene.
		mModalNode->setEnabled( false );
		mModalNode->setVisible( false );
		mModalNode->close();
		mModalNode = NULL;
	}

	updateTopBorder();

	if ( needsUpdate ) {
		applyDefaultTheme();
	}

	// The others and the title take the space of the removed button.
	if ( buttonRemoved )
		fixChildrenSize();
}

void UIWindow::createFrameBuffer() {
	mFrameBuffer.reset();
	Sizei fboSize( getFrameBufferSize() );
	if ( fboSize.getWidth() < 1 )
		fboSize.setWidth( 1 );
	if ( fboSize.getHeight() < 1 )
		fboSize.setHeight( 1 );
	// A stencil only for applications that asked their window for one: the UI needs none.
	EE::Window::Window* window = getUISceneNode()->getWindow();
	const WindowInfo* info = window->getWindowInfo();
	const bool stencil = info->Framebuffer.Known ? info->Framebuffer.StencilBits > 0
												 : info->ContextConfig.StencilBufferSize > 0;
	mFrameBuffer = FrameBuffer::New( fboSize.getWidth(), fboSize.getHeight(), stencil, false,
									 ( mStyleConfig.WinFlags & UI_WIN_COLOR_BUFFER ) ? true : false,
									 4, window );

	// Frame buffer failed to create?
	if ( !mFrameBuffer || !mFrameBuffer->created() ) {
		mFrameBuffer.reset();
	}
}

void UIWindow::drawFrameBuffer() {
	if ( NULL != mFrameBuffer ) {
		if ( mFrameBuffer->hasColorBuffer() ) {
			mFrameBuffer->draw( Rect( 0, 0, mSize.getWidth(), mSize.getHeight() ),
								Rect( mScreenPos.x, mScreenPos.y, mScreenPos.x + mSize.getWidth(),
									  mScreenPos.y + mSize.getHeight() ) );
		} else {
			Rect r( 0, 0, mSize.getWidth(), mSize.getHeight() );
			TextureRegion textureRegion( mFrameBuffer->getTexture(), r, r.getSize().asFloat() );
			// The texture-backed window cache contains premultiplied source-over pixels.
			const auto blend =
				getUISceneNode()->getWindow()->getWindowInfo()->WindowConfig.Style &
						WindowStyle::Transparent
					? BlendMode( BlendMode::Factor::One, BlendMode::Factor::OneMinusSrcAlpha )
					: BlendMode::Alpha();
			textureRegion.draw( std::trunc( mScreenPos.x ), std::trunc( mScreenPos.y ),
								Color::White, getRotation(), getScale(), blend );
			// Vertex buffers draw with the blend mode in use.
			if ( blend != BlendMode::Alpha() ) {
				GlobalBatchRenderer::instance()->draw();
				BlendMode::setMode( BlendMode::Alpha() );
			}
		}
	}
}

void UIWindow::drawHighlightInvalidation() {
	if ( ( mNodeFlags & NODE_FLAG_VIEW_DIRTY ) && NULL != mSceneNode &&
		 mSceneNode->getHighlightInvalidation() ) {
		UIWidget::matrixSet();

		Primitives P;
		P.setFillMode( DRAW_LINE );
		P.setBlendMode( getBlendMode() );
		P.setColor( mSceneNode->getHighlightInvalidationColor() );
		P.setLineWidth( PixelDensity::dpToPx( 2 ) );
		P.drawRectangle( getScreenBounds() );

		UIWidget::matrixUnset();
	}
}

void UIWindow::drawBackground() {
	if ( !mBorderTop ) {
		UIWidget::drawBackground();
		return;
	}

	// Leave the space beside the tab transparent. The background (including any
	// top frame layers) starts where the full-width body begins.
	if ( ( mFlags & UI_FILL_BACKGROUND ) && mBackground ) {
		const Float frameTop = mBorderTop->getPixelsPosition().y;
		mBackground->draw(
			( mScreenPos + Vector2f( 0, frameTop ) ).trunc(),
			Sizef( mBorderTop->getPixelsSize().getWidth(),
				   eemax( 0.f, mBorderBottom->getPixelsPosition().y +
								   mBorderBottom->getPixelsSize().getHeight() - frameTop ) ),
			mAlpha );
	}
}

Node* UIWindow::overFind( const Vector2f& point ) {
	if ( mBorderTop ) {
		const Vector2f local = convertToNodeSpace( point );
		const Float tabX = mWindowDecoration->getPixelsPosition().x;
		if ( local.y < mBorderTop->getPixelsPosition().y &&
			 ( local.x < tabX || local.x >= tabX + mWindowDecoration->getPixelsSize().getWidth() ) )
			return nullptr;
	}
	return UIWidget::overFind( point );
}

void UIWindow::drawShadow() {
	if ( mShadowColor.a == 0 )
		return;
	UIWidget::matrixSet();
	Primitives p;
	// Opacity changes per frame; preserve the configured color across window fades.
	Color shadowColor( mShadowColor );
	shadowColor.blendAlpha( getAlpha() );
	Float shadowSize = convertLength( mShadowSize, mSize.getWidth() );
	Rectf windowRect( mScreenPos, mSize );
	if ( mBorderTop )
		windowRect.Top += mBorderTop->getPixelsPosition().y;
	p.setColor( shadowColor );
	p.drawSoftShadow( windowRect, mShadowOffset, shadowSize, shadowSize / 2 );
	UIWidget::matrixUnset();
}

void UIWindow::onPaddingChange() {
	fixChildrenSize();

	UIWidget::onPaddingChange();
}

Sizei UIWindow::getFrameBufferSize() {
	return isResizeable() && (Node*)this != mSceneNode
			   ? Sizei( Math::nextPowOfTwo( (int)mSize.getWidth() ),
						Math::nextPowOfTwo( (int)mSize.getHeight() ) )
			   : mSize.ceil().asInt();
}

void UIWindow::forcedApplyStyle() {
	if ( NULL != mStyle ) {
		mStyle->setForceReapplyProperties( true );
		mStyle->setDisableAnimations( true );
		reportStyleStateChange();
		mStyle->setDisableAnimations( false );
	}
}

void UIWindow::onWindowReady() {
	mWindowReady = true;

	forcedApplyStyle();

	if ( mShowWhenReady ) {
		mShowWhenReady = false;
		show();
	}

	sendCommonEvent( Event::OnWindowReady );
}

void UIWindow::createModalNode() {
	Node* node = mSceneNode;

	if ( NULL == node )
		return;

	if ( NULL == mModalNode ) {
		mModalNode = UIWidget::NewWithTag( "window::modaldialog" );
		mModalNode->setParent( node )->setPosition( 0, 0 )->setSize( node->getSize() );
		mModalNode->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT |
								UI_ANCHOR_BOTTOM );
	} else {
		mModalNode->setPosition( 0, 0 );
		mModalNode->setSize( node->getSize() );
		mModalNode->updateAnchorsDistances();
	}
}

Uint32 UIWindow::getType() const {
	return UI_TYPE_WINDOW;
}

bool UIWindow::isType( const Uint32& type ) const {
	return UIWindow::getType() == type ? true : UIWidget::isType( type );
}

void UIWindow::closeWindow() {
	if ( mClosing )
		return;
	mClosing = true;

	if ( NULL != mButtonClose )
		mButtonClose->setEnabled( false );

	if ( NULL != mButtonMaximize )
		mButtonMaximize->setEnabled( false );

	if ( NULL != mButtonMinimize )
		mButtonMinimize->setEnabled( false );

	UIThemeManager* themeManager = getUISceneNode()->getUIThemeManager();
	if ( themeManager->getDefaultEffectsEnabled() ) {
		runAction(
			Actions::Sequence::New( Actions::FadeOut::New( themeManager->getWidgetsFadeOutTime() ),
									Actions::Close::New() ) );
	} else {
		close();
	}
}

void UIWindow::close() {
	mClosing = true;
	UIWidget::close();

	// An application-hosted UIWindow owns the lifetime of its native host. OnWindowClose is
	// emitted from the destructor and is therefore too late for controls such as a message-box
	// OK button, which close the UIWindow itself.
	if ( mApplicationWindowCloseCallback ) {
		auto closeApplicationWindow = std::move( mApplicationWindowCloseCallback );
		closeApplicationWindow();
	}

	if ( NULL != mModalNode ) {
		mModalNode->setEnabled( false );
		mModalNode->setVisible( false );
		mModalNode->close();
		mModalNode = NULL;
	}
}

void UIWindow::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );

	if ( NULL != mContainer )
		mContainer->setThemeSkin( Theme, "winback" );

	if ( !( mStyleConfig.WinFlags & UI_WIN_NO_DECORATION ) ) {
		mWindowDecoration->setThemeSkin( Theme, "windeco" );
		mBorderLeft->setThemeSkin( Theme, "winborderleft" );
		mBorderRight->setThemeSkin( Theme, "winborderright" );
		mBorderBottom->setThemeSkin( Theme, "winborderbottom" );

		if ( NULL != mButtonClose ) {
			mButtonClose->setThemeSkin( Theme, "winclose" );
			if ( mButtonClose->getSkinSize() != Sizef::Zero )
				mButtonClose->setSize( mButtonClose->getSkinSize() );
		}

		if ( NULL != mButtonMaximize ) {
			mButtonMaximize->setThemeSkin( Theme, "winmax" );
			if ( mButtonMaximize->getSkinSize() != Sizef::Zero )
				mButtonMaximize->setSize( mButtonMaximize->getSkinSize() );
		}

		if ( NULL != mButtonMinimize ) {
			mButtonMinimize->setThemeSkin( Theme, "winmin" );
			if ( mButtonMinimize->getSkinSize() != Sizef::Zero )
				mButtonMinimize->setSize( mButtonMinimize->getSkinSize() );
		}

		calcMinWinSize();
	}

	fixChildrenSize();
	onThemeLoaded();
}

void UIWindow::calcMinWinSize() {
	if ( NULL == mWindowDecoration ||
		 ( mStyleConfig.MinWindowSize.x != 0 && mStyleConfig.MinWindowSize.y != 0 ) )
		return;

	Sizei tSize;

	tSize.x = mBorderLeft->getSize().getWidth() + mBorderRight->getSize().getWidth() -
			  mStyleConfig.ButtonsOffset.x;
	tSize.y = getTitlebarLayoutHeight() + mBorderBottom->getSize().getHeight();

	if ( NULL != mButtonClose )
		tSize.x += mButtonClose->getSize().getWidth();

	if ( NULL != mButtonMaximize )
		tSize.x += mButtonMaximize->getSize().getWidth();

	if ( NULL != mButtonMinimize )
		tSize.x += mButtonMinimize->getSize().getWidth();

	if ( mStyleConfig.MinWindowSize.x < tSize.x )
		mStyleConfig.MinWindowSize.x = tSize.x;

	if ( mStyleConfig.MinWindowSize.y < tSize.y )
		mStyleConfig.MinWindowSize.y = tSize.y;
}

void UIWindow::applyMinWinSize() {
	Sizef size( getMinWindowSizeWithDecoration() );

	if ( getSize().getWidth() < size.getWidth() && getSize().getHeight() < size.getHeight() ) {
		setSize( mStyleConfig.MinWindowSize );
	} else if ( getSize().getWidth() < size.getWidth() ) {
		setWidth( mStyleConfig.MinWindowSize.getWidth() );
	} else if ( getSize().getHeight() < size.getHeight() ) {
		setHeight( mStyleConfig.MinWindowSize.getHeight() );
	}
}

void UIWindow::onSizeChange() {
	if ( mUISceneNode && mUISceneNode->isDensityTransitionNode( this ) ) {
		// Decoration callbacks can run before CSS has resolved a viewport-relative minimum.
		// Repair the children now, then enforce the final minimum after reflow has completed.
		debounce( [this] { onSizeChange(); }, Time::Zero,
				  String::hash( "window::density-layout" ) );
		fixChildrenSize();
		UIWidget::onSizeChange();
		return;
	}
	// In pixels, as internalSize() takes them.
	Sizef size( PixelDensity::dpToPx( getMinWindowSizeWithDecoration() ) );

	if ( mSize.getWidth() < size.getWidth() || mSize.getHeight() < size.getHeight() ) {
		internalSize( Sizef( eemax( mSize.getWidth(), size.getWidth() ),
							 eemax( mSize.getHeight(), size.getHeight() ) ),
					  true );
	} else {
		fixChildrenSize();

		if ( ownsFrameBuffer() && NULL != mFrameBuffer &&
			 ( mFrameBuffer->getWidth() < mSize.getWidth() ||
			   mFrameBuffer->getHeight() < mSize.getHeight() ) ) {
			if ( NULL == mFrameBuffer ) {
				createFrameBuffer();
			} else {
				Sizei fboSize( getFrameBufferSize() );
				mFrameBuffer->resize( fboSize.getWidth(), fboSize.getHeight() );
			}
		}

		UIWidget::onSizeChange();
	}
}

UINode* UIWindow::setSize( const Sizef& Size ) {
	if ( NULL != mWindowDecoration ) {
		Sizef size = Size;

		// A resize of one axis passes the other as the window has it, decoration included.
		if ( mSizedAxes & PhysicalWidth )
			size.x += mBorderLeft->getSize().getWidth() + mBorderRight->getSize().getWidth();
		if ( mSizedAxes & PhysicalHeight )
			size.y += getTitlebarLayoutHeight() + mBorderBottom->getSize().getHeight();

		UIWidget::setSize( size );
	} else {
		UIWidget::setSize( Size );
	}

	return this;
}

UINode* UIWindow::setSize( const Float& Width, const Float& Height ) {
	setSize( Sizef( Width, Height ) );
	return this;
}

UIWindow* UIWindow::setSizeWithDecoration( const Float& Width, const Float& Height ) {
	setSizeWithDecoration( Sizef( Width, Height ) );
	return this;
}

UIWindow* UIWindow::setSizeWithDecoration( const Sizef& size ) {
	UIWidget::setSize( size );
	return this;
}

const Sizef& UIWindow::getSize() const {
	return UIWidget::getSize();
}

void UIWindow::fixChildrenSize() {
	Sizef size( PixelDensity::dpToPx( getMinWindowSizeWithDecoration() ) );

	if ( ( !mUISceneNode || !mUISceneNode->isDensityTransitionNode( this ) ) &&
		 ( mSize.getWidth() < size.getWidth() || mSize.getHeight() < size.getHeight() ) ) {
		internalSize( Sizef( eemin( mSize.getWidth(), size.getWidth() ),
							 eemin( mSize.getHeight(), size.getHeight() ) ),
					  true );
	}

	if ( NULL == mWindowDecoration && NULL != mContainer ) {
		mContainer->setPixelsSize( mSize - mPaddingPx );
		mContainer->setPixelsPosition( mPaddingPx.Left, mPaddingPx.Top );
		return;
	}

	Sizei decoSize = mStyleConfig.TitlebarSize;

	if ( mStyleConfig.TitlebarAutoSize ) {
		decoSize = mStyleConfig.TitlebarSize =
			Sizei( getSize().getWidth(), mWindowDecoration->getSkinSize().getHeight() );
	}

	// The chrome widgets truncate their draw origins and floor their sizes. In compact
	// mode, share integer seams so independently drawn edges meet even at 125% or 150%.
	const bool compact = mBorderTop != nullptr;
	// Ignore floating-point noise from converting integral pixel edges to dp and back.
	const Float frameWidth = compact ? std::floor( mSize.getWidth() + 0.001f ) : mSize.getWidth();
	const Float frameHeight = compact ? std::floor( mSize.getHeight() + 0.001f ) : mSize.getHeight();
	const auto thickness = [compact]( Float px ) { return compact ? std::round( px ) : px; };
	const Float titlebarHeight = thickness( PixelDensity::dpToPx( decoSize.getHeight() ) );
	const Float bottomHeight = thickness( PixelDensity::dpToPx(
		mStyleConfig.BorderAutoSize ? mBorderBottom->getSkinSize().getHeight()
									: mStyleConfig.BorderSize.getHeight() ) );
	const Float topInset = compact ? bottomHeight : 0.f;
	const Float leftWidth = thickness( PixelDensity::dpToPx(
		mStyleConfig.BorderAutoSize ? mBorderLeft->getSkinSize().getWidth()
									: mStyleConfig.BorderSize.getWidth() ) );
	const Float rightWidth = thickness( PixelDensity::dpToPx(
		mStyleConfig.BorderAutoSize ? mBorderRight->getSkinSize().getWidth()
									: mStyleConfig.BorderSize.getWidth() ) );

	if ( !compact ) {
		mWindowDecoration->setPixelsPosition( 0, 0 );
		mWindowDecoration->setPixelsSize( frameWidth, titlebarHeight );
	}

	// Let the tab cover the first row of the upper bevel, like Haiku's decorator.
	const Float frameTop = compact && topInset > 0
							   ? eemax( 0.f, titlebarHeight - thickness( PixelDensity::dpToPx( 1.f ) ) )
							   : titlebarHeight;
	const Float sideTop = frameTop + topInset;
	const Float bottomTop = eemax( sideTop, frameHeight - bottomHeight );
	mBorderLeft->setPixelsPosition( 0, sideTop );
	mBorderLeft->setPixelsSize( leftWidth, bottomTop - sideTop );
	mBorderRight->setPixelsPosition( frameWidth - rightWidth, sideTop );
	mBorderRight->setPixelsSize( rightWidth, bottomTop - sideTop );
	mBorderBottom->setPixelsPosition( 0, bottomTop );
	mBorderBottom->setPixelsSize( frameWidth, bottomHeight );

	const Vector2f posFix( PixelDensity::dpToPx(
		Vector2f( mStyleConfig.ButtonsOffset.x, mStyleConfig.ButtonsOffset.y ) ) );
	if ( mBorderTop ) {
		layoutCompactTitlebar( titlebarHeight, posFix );
		mBorderTop->setPixelsPosition( 0, frameTop );
		mBorderTop->setPixelsSize( frameWidth, topInset );
	}

	mContainer->setPixelsPosition( leftWidth + mPaddingPx.Left, sideTop + mPaddingPx.Top );
	mContainer->setPixelsSize( eemax( 0.f, frameWidth - leftWidth - rightWidth -
											 mPaddingPx.Left - mPaddingPx.Right ),
							   eemax( 0.f, bottomTop - sideTop - mPaddingPx.Top -
											 mPaddingPx.Bottom ) );

	if ( mBorderTop )
		return;

	layoutButtons( posFix );
	fixTitleSize();
}

void UIWindow::layoutButtons( const Vector2f& buttonsOffset ) {
	// Custom window chrome mirrors in RTL. Native decorations follow the platform instead.
	const bool start = mStyleConfig.ButtonsPosition == ButtonsPosition::Start;
	const bool left = start != isRTL();
	const Sizef& decoration = mWindowDecoration->getPixelsSize();
	const Float separation = PixelDensity::dpToPx( mStyleConfig.ButtonsSeparation );
	const std::array<UIWidget*, 3> fromEdge{ mButtonClose,
											 start ? mButtonMinimize : mButtonMaximize,
											 start ? mButtonMaximize : mButtonMinimize };
	Float inset =
		( left ? mBorderLeft : mBorderRight )->getPixelsSize().getWidth() - buttonsOffset.x;
	for ( UIWidget* button : fromEdge ) {
		if ( !button )
			continue;
		const Sizef& size = button->getPixelsSize();
		button->setPixelsPosition(
			left ? inset : decoration.getWidth() - inset - size.getWidth(),
			std::floor( decoration.getHeight() / 2 - size.getHeight() / 2 + buttonsOffset.y ) );
		inset += size.getWidth() + separation;
	}
}

Float UIWindow::getTitlebarLayoutHeight() const {
	if ( mBorderTop )
		return mBorderTop->getPosition().y + mBorderTop->getSize().getHeight();
	return mWindowDecoration ? mWindowDecoration->getSize().getHeight() : 0.f;
}

void UIWindow::updateTopBorder() {
	if ( mCompactTitlebar && mWindowDecoration ) {
		if ( !mBorderTop ) {
			mBorderTop = UIWidget::NewWithTag( "window::border::top" );
			mBorderTop->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
			mBorderTop->setEnabled( false )->setParent( this )->toBack();
		}
	} else if ( mBorderTop ) {
		mBorderTop->setVisible( false )->close();
		mBorderTop = nullptr;
	}
}

void UIWindow::layoutCompactTitlebar( Float height, const Vector2f& buttonsOffset ) {
	const Float gap = PixelDensity::dpToPx( mStyleConfig.ButtonsSeparation );
	const Float leftInset = eemax( 0.f, mBorderLeft->getPixelsSize().getWidth() - buttonsOffset.x );
	const Float rightInset = eemax( 0.f, mBorderRight->getPixelsSize().getWidth() - buttonsOffset.x );
	const Float closeWidth = mButtonClose ? mButtonClose->getPixelsSize().getWidth() + gap : 0.f;
	Float trailingWidth = 0.f;
	for ( const auto* button : { mButtonMaximize, mButtonMinimize } ) {
		if ( button )
			trailingWidth += button->getPixelsSize().getWidth() + gap;
	}
	const Float textWidth =
		mTitle ? std::ceil( mTitle->getTextWidth() + mTitle->getPixelsPadding().Left +
						   mTitle->getPixelsPadding().Right )
			   : 0.f;
	const Float frameWidth = std::floor( mSize.getWidth() + 0.001f );
	const Float tabWidth = eemin( frameWidth, std::ceil( leftInset + closeWidth + textWidth +
													   trailingWidth + rightInset ) );
	const Float tabX = isRTL() ? frameWidth - tabWidth : 0.f;
	mWindowDecoration->setPixelsPosition( tabX, 0 );
	mWindowDecoration->setPixelsSize( tabWidth, height );

	auto visualX = [&]( Float x, Float width ) {
		return tabX + ( isRTL() ? tabWidth - x - width : x );
	};
	auto placeButton = [&]( UIWidget* button, Float x ) {
		const auto size = button->getPixelsSize();
		button->setPixelsPosition( visualX( x, size.getWidth() ),
								   std::floor( ( height - size.getHeight() ) / 2 ) + buttonsOffset.y );
	};

	if ( mButtonClose )
		placeButton( mButtonClose, leftInset );
	Float trailingX = tabWidth - rightInset;
	for ( auto* button : { mButtonMaximize, mButtonMinimize } ) {
		if ( button ) {
			trailingX -= button->getPixelsSize().getWidth();
			placeButton( button, trailingX );
			trailingX -= gap;
		}
	}

	if ( mTitle ) {
		const Float titleX = leftInset + closeWidth;
		const Float titleWidth = eemax( 0.f, trailingX - titleX );
		mTitle->setPixelsSize( titleWidth, height );
		mTitle->setPixelsPosition( visualX( titleX, titleWidth ), 0 );
	}
}

void UIWindow::onDirectionChanged() {
	UIWidget::onDirectionChanged();
	if ( NULL != mWindowDecoration )
		fixChildrenSize();
}

Uint32 UIWindow::onMessage( const NodeMessage* Msg ) {
	switch ( Msg->getMsg() ) {
		case NodeMessage::Focus: {
			sendWindowToFront();
			break;
		}
		case NodeMessage::FocusLoss: {
			checkEphemeralClose();
			break;
		}
		case NodeMessage::MouseDown: {
			doResize( Msg );
			break;
		}
		case NodeMessage::WindowResize: {
			if ( isModal() && NULL != mModalNode && NULL != mSceneNode ) {
				mModalNode->setSize( mSceneNode->getSize() );
			}

			break;
		}
		case NodeMessage::MouseLeave: {
			if ( getUISceneNode() != NULL )
				getUISceneNode()->setCursor( Cursor::Arrow );
			break;
		}
		case NodeMessage::DragStart: {
			if ( getUISceneNode() != NULL )
				getUISceneNode()->setCursor( Cursor::Hand );

			sendWindowToFront();

			break;
		}
		case NodeMessage::DragStop: {
			if ( getUISceneNode() != NULL )
				getUISceneNode()->setCursor( Cursor::Arrow );
			break;
		}
		case NodeMessage::MouseClick: {
			if ( ( mStyleConfig.WinFlags & UI_WIN_USE_DEFAULT_BUTTONS_ACTIONS ) &&
				 ( Msg->getFlags() & EE_BUTTON_LMASK ) ) {
				if ( Msg->getSender() == mButtonClose ) {
					closeWindow();

					sendCommonEvent( Event::OnWindowCloseClick );
				} else if ( Msg->getSender() == mButtonMaximize ) {
					maximize();

					sendCommonEvent( Event::OnWindowMaximizeClick );
				} else if ( Msg->getSender() == mButtonMinimize ) {
					hide();

					sendCommonEvent( Event::OnWindowMinimizeClick );
				}
			}

			break;
		}
	}

	return UIWidget::onMessage( Msg );
}

void UIWindow::doResize( const NodeMessage* Msg ) {
	if ( NULL == mWindowDecoration || NULL == getEventDispatcher() )
		return;

	if ( !isResizeable() || !( Msg->getFlags() & EE_BUTTON_LMASK ) || RESIZE_NONE != mResizeType ||
		 ( getEventDispatcher()->getLastPressTrigger() & EE_BUTTON_LMASK ) )
		return;

	decideResizeType( Msg->getSender() );
}

void UIWindow::decideResizeType( Node* node ) {
	if ( NULL == getEventDispatcher() )
		return;

	Vector2i Pos = getEventDispatcher()->getMousePos();

	worldToNode( Pos );

	const Float y = mBorderTop
						? PixelDensity::pxToDp( convertToNodeSpace(
							  getEventDispatcher()->getMousePos().asFloat() ).y )
						: Pos.y;

	if ( node == this ) {
		if ( Pos.x <= mBorderLeft->getSize().getWidth() ) {
			tryResize( RESIZE_TOPLEFT );
		} else if ( Pos.x >= ( getSize().getWidth() - mBorderRight->getSize().getWidth() ) ) {
			tryResize( RESIZE_TOPRIGHT );
		} else if ( mBorderTop ? ( y >= mBorderTop->getPosition().y &&
								   y < getTitlebarLayoutHeight() )
								  : y <= mBorderBottom->getSize().getHeight() ) {
			if ( Pos.x < mStyleConfig.MinCornerDistance ) {
				tryResize( RESIZE_TOPLEFT );
			} else if ( Pos.x > getSize().getWidth() - mStyleConfig.MinCornerDistance ) {
				tryResize( RESIZE_TOPRIGHT );
			} else {
				tryResize( RESIZE_TOP );
			}
		}
	} else if ( node == mBorderBottom ) {
		if ( Pos.x < mStyleConfig.MinCornerDistance ) {
			tryResize( RESIZE_LEFTBOTTOM );
		} else if ( Pos.x > getSize().getWidth() - mStyleConfig.MinCornerDistance ) {
			tryResize( RESIZE_RIGHTBOTTOM );
		} else {
			tryResize( RESIZE_BOTTOM );
		}
	} else if ( node == mBorderLeft ) {
		if ( Pos.y >= getSize().getHeight() - mStyleConfig.MinCornerDistance ) {
			tryResize( RESIZE_LEFTBOTTOM );
		} else {
			tryResize( RESIZE_LEFT );
		}
	} else if ( node == mBorderRight ) {
		if ( Pos.y >= getSize().getHeight() - mStyleConfig.MinCornerDistance ) {
			tryResize( RESIZE_RIGHTBOTTOM );
		} else {
			tryResize( RESIZE_RIGHT );
		}
	}
}

void UIWindow::tryResize( const UI_RESIZE_TYPE& Type ) {
	if ( RESIZE_NONE != mResizeType || NULL == getEventDispatcher() )
		return;

	setDragEnabled( false );

	Vector2f Pos = getEventDispatcher()->getMousePosf();

	worldToNode( Pos );

	mResizeType = Type;

	Pos = PixelDensity::dpToPx( Pos );

	switch ( mResizeType ) {
		case RESIZE_RIGHT: {
			mResizePos.x = mSize.getWidth() - Pos.x;
			break;
		}
		case RESIZE_LEFT: {
			mResizePos.x = Pos.x;
			break;
		}
		case RESIZE_TOP: {
			mResizePos.y = Pos.y;
			break;
		}
		case RESIZE_BOTTOM: {
			mResizePos.y = mSize.getHeight() - Pos.y;
			break;
		}
		case RESIZE_RIGHTBOTTOM: {
			mResizePos.x = mSize.getWidth() - Pos.x;
			mResizePos.y = mSize.getHeight() - Pos.y;
			break;
		}
		case RESIZE_LEFTBOTTOM: {
			mResizePos.x = Pos.x;
			mResizePos.y = mSize.getHeight() - Pos.y;
			break;
		}
		case RESIZE_TOPLEFT: {
			mResizePos.x = Pos.x;
			mResizePos.y = Pos.y;
			break;
		}
		case RESIZE_TOPRIGHT: {
			mResizePos.y = Pos.y;
			mResizePos.x = mSize.getWidth() - Pos.x;
			break;
		}
		case RESIZE_NONE: {
		}
	}
}

void UIWindow::endResize() {
	mResizeType = RESIZE_NONE;
}

void UIWindow::updateResize() {
	if ( RESIZE_NONE == mResizeType || NULL == getEventDispatcher() )
		return;

	if ( !( getEventDispatcher()->getPressTrigger() & EE_BUTTON_LMASK ) ) {
		endResize();
		setDragEnabled( true );
		return;
	}

	Vector2f Pos = getEventDispatcher()->getMousePosf();

	worldToNode( Pos );

	Pos = PixelDensity::dpToPx( Pos );

	switch ( mResizeType ) {
		case RESIZE_RIGHT: {
			internalSize( Pos.x + mResizePos.x, mSize.getHeight() );
			break;
		}
		case RESIZE_BOTTOM: {
			internalSize( mSize.getWidth(), Pos.y + mResizePos.y );
			break;
		}
		case RESIZE_LEFT: {
			Pos.x -= mResizePos.x;
			UINode::setPixelsPosition( mPosition.x + Pos.x, mPosition.y );
			internalSize( mSize.getWidth() - Pos.x, mSize.getHeight() );
			break;
		}
		case RESIZE_TOP: {
			Pos.y -= mResizePos.y;
			UINode::setPixelsPosition( mPosition.x, mPosition.y + Pos.y );
			internalSize( mSize.getWidth(), mSize.getHeight() - Pos.y );
			break;
		}
		case RESIZE_RIGHTBOTTOM: {
			Pos += mResizePos;
			internalSize( Pos.x, Pos.y );
			break;
		}
		case RESIZE_TOPLEFT: {
			Pos -= mResizePos;
			UINode::setPixelsPosition( mPosition.x + Pos.x, mPosition.y + Pos.y );
			internalSize( mSize.getWidth() - Pos.x, mSize.getHeight() - Pos.y );
			break;
		}
		case RESIZE_TOPRIGHT: {
			Pos.y -= mResizePos.y;
			Pos.x += mResizePos.x;
			UINode::setPixelsPosition( mPosition.x, mPosition.y + Pos.y );
			internalSize( Pos.x, mSize.getHeight() - Pos.y );
			break;
		}
		case RESIZE_LEFTBOTTOM: {
			Pos.x -= mResizePos.x;
			Pos.y += mResizePos.y;
			UINode::setPixelsPosition( mPosition.x + Pos.x, mPosition.y );
			internalSize( mSize.getWidth() - Pos.x, Pos.y );
			break;
		}
		case RESIZE_NONE: {
		}
	}
}

void UIWindow::internalSize( const Float& w, const Float& h ) {
	internalSize( Sizef( w, h ) );
}

void UIWindow::internalSize( Sizef Size, bool keepUnits ) {
	Sizef realMin = PixelDensity::dpToPx( getMinWindowSizeWithDecoration() );

	Size.x = eemax( realMin.x, Size.x );
	Size.y = eemax( realMin.y, Size.y );

	if ( Size != mSize ) {
		// The axes a resize by the user changes, within the size limits, are in pixels from then
		// on; a correction leaves each axis in its unit.
		if ( keepUnits )
			setInternalPixelsSize( Size, 0 );
		else
			setInternalPixelsSizeOfChangedAxes( Size );
		onSizeChange();
	}
}

void UIWindow::scheduledUpdate( const Time& ) {
	resizeCursor();

	updateResize();
}

UIWidget* UIWindow::getContainer() const {
	return mContainer;
}

UINode* UIWindow::getButtonClose() const {
	return mButtonClose;
}

UINode* UIWindow::getButtonMaximize() const {
	return mButtonMaximize;
}

UINode* UIWindow::getButtonMinimize() const {
	return mButtonMinimize;
}

void UIWindow::setupModal() {
	if ( isModal() ) {
		createModalNode();

		mModalNode->setEnabled( true );
		mModalNode->setVisible( true );
		mModalNode->toFront();

		sendWindowToFront();
	}
}

bool UIWindow::show() {
	if ( !isVisible() ) {
		setEnabled( true );
		setVisible( true );

		// Its content can have it already, if it was focused before the window was ready.
		if ( mStealFocusOnShow && !hasFocusWithin() )
			setFocus();

		UIThemeManager* themeManager = getUISceneNode()->getUIThemeManager();
		if ( themeManager->getDefaultEffectsEnabled() ) {
			runAction( Actions::Fade::New( mStyleConfig.BaseAlpha == getAlpha() ? 0.f : mAlpha,
										   mStyleConfig.BaseAlpha,
										   themeManager->getWidgetsFadeOutTime() ) );
		}
		setupModal();

		return true;
	}

	setupModal();

	return false;
}

bool UIWindow::hide( bool immediate ) {
	if ( isVisible() ) {
		UIThemeManager* themeManager = getUISceneNode()->getUIThemeManager();
		if ( !immediate && themeManager->getDefaultEffectsEnabled() ) {
			runAction( Actions::Sequence::New(
				Actions::FadeOut::New( themeManager->getWidgetsFadeOutTime() ),
				Actions::Spawn::New( Actions::Disable::New(), Actions::Visible::New( false ) ) ) );
		} else {
			setEnabled( false );
			setVisible( false );
		}

		if ( NULL != mSceneNode && hasFocusWithin() )
			mSceneNode->setFocus();

		if ( NULL != mModalNode ) {
			mModalNode->setEnabled( false );
			mModalNode->setVisible( false );
		}

		return true;
	}

	return false;
}

UIWindow* UIWindow::showWhenReady() {
	if ( mWindowReady ) {
		show();
	} else {
		mShowWhenReady = true;
		hide( true );
	}
	return this;
}

void UIWindow::onAlphaChange() {
	if ( mStyleConfig.WinFlags & UI_WIN_SHARE_ALPHA_WITH_CHILDREN ) {
		Node* CurChild = mChild;

		while ( NULL != CurChild ) {
			CurChild->setAlpha( mAlpha );
			CurChild = CurChild->getNextNode();
		}
	}

	UIWidget::onAlphaChange();
}

void UIWindow::onChildCountChange( Node* child, const bool& removed ) {
	if ( NULL == mContainer )
		return;

	if ( !removed && !( child->getNodeFlags() & NODE_FLAG_OWNED_BY_NODE ) ) {
		child->setParent( mContainer );
	}
}

void UIWindow::onPositionChange() {
	// Invalidate the buffer since a position change can get children into a drawable position
	// (on screen), when the drawable could have been outside the viewport and not drawn in the
	// previous position.
	invalidate( this );

	UIWidget::onPositionChange();
}

void UIWindow::setWindowOpacity( const Uint8& Alpha ) {
	if ( mAlpha == mStyleConfig.BaseAlpha ) {
		UINode::setAlpha( Alpha );
	}

	mStyleConfig.BaseAlpha = Alpha;
}

const Uint8& UIWindow::getBaseAlpha() const {
	return mStyleConfig.BaseAlpha;
}

UIWindow* UIWindow::setTitle( const String& text ) {
	if ( mTitle && text == mTitle->getText() )
		return this;

	if ( NULL == mTitle ) {
		auto* title = eeNew( WindowTitle, () );
		mTitle = title;
		mTitle->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		mTitle->writeNodeFlag( NODE_FLAG_OWNED_BY_NODE, 1 );
		mTitle->setParent( this );
		mTitle->setHorizontalAlignment( getHorizontalAlignment() );
		mTitle->setVerticalAlign( getVerticalAlign() );
		mTitle->setEnabled( false );
		mTitle->setClipType( ClipType::ContentBox );
		mTitle->setVisible( !( mStyleConfig.WinFlags & UI_WIN_NO_DECORATION ) );
		auto relayout = [this]( const Event* ) {
			if ( !mCompactTitlebar )
				fixTitleSize();
			else if ( mWindowDecoration )
				fixChildrenSize();
		};
		title->onAligned = [this] {
			if ( !mCompactTitlebar )
				fixTitleSize();
		};
		for ( auto event : { Event::OnTextChanged, Event::OnFontChanged, Event::OnFontStyleChanged,
							 Event::OnPaddingChange } )
			mTitle->on( event, relayout );
	}

	if ( !mCompactTitlebar )
		fixTitleSize();

	mTitle->setText( text );
	sendTextEvent( Event::OnTitleChange, text.toUtf8() );
	return this;
}

void UIWindow::fixTitleSize() {
	if ( NULL == mWindowDecoration || NULL == mTitle )
		return;

	const Sizef& decoration = mWindowDecoration->getPixelsSize();
	const bool buttonsAtLeft =
		( mStyleConfig.ButtonsPosition == ButtonsPosition::Start ) != isRTL();
	Float left = mBorderLeft->getPixelsSize().getWidth();
	Float right = mBorderRight->getPixelsSize().getWidth();
	for ( const UIWidget* button : { mButtonClose, mButtonMaximize, mButtonMinimize } ) {
		if ( !button )
			continue;
		const Float x = button->getPixelsPosition().x;
		if ( buttonsAtLeft )
			left = eemax( left, x + button->getPixelsSize().getWidth() );
		else
			right = eemax( right, decoration.getWidth() - x );
	}

	// A centered title is centered in the window, not in the space beside the buttons, if it fits.
	if ( mTitle->getHorizontalAlign() == UI_HALIGN_CENTER ) {
		const Float inset = eemax( left, right );
		const Rectf& padding = mTitle->getPixelsPadding();
		if ( mTitle->getTextWidth() + padding.Left + padding.Right <=
			 decoration.getWidth() - inset * 2 )
			left = right = inset;
	}

	mTitle->setPixelsSize( eemax( 0.f, decoration.getWidth() - left - right ),
						   decoration.getHeight() );
	mTitle->setPixelsPosition( left, 0 );
}

String UIWindow::getTitle() const {
	if ( NULL != mTitle )
		return mTitle->getText();

	return String();
}

UITextView* UIWindow::getTitleTextBox() const {
	return mTitle;
}

void UIWindow::maximize() {
	Node* node = mSceneNode;

	if ( NULL == node )
		return;

	if ( node->getSize() == getSize() ) {
		setPixelsPosition( mNonMaxPos );
		internalSize( mNonMaxSize );
	} else {
		mNonMaxPos = mPosition;
		mNonMaxSize = mSize;

		setPosition( 0, 0 );
		setSizeWithDecoration( node->getSize() );
	}
}

Uint32 UIWindow::onMouseDoubleClick( const Vector2i&, const Uint32& Flags ) {
	if ( isResizeable() && ( NULL != mButtonMaximize ) && ( Flags & EE_BUTTON_LMASK ) ) {
		maximize();

		sendCommonEvent( Event::OnWindowMaximizeClick );
	}

	return 1;
}

void UIWindow::nodeDraw() {
	if ( mVisible && 0 != mAlpha ) {
		if ( mNodeFlags & NODE_FLAG_POSITION_DIRTY )
			updateScreenPos();

		if ( mNodeFlags & NODE_FLAG_POLYGON_DIRTY )
			updateWorldPolygon();

		preDraw();

		if ( mStyleConfig.WinFlags & UI_WIN_SHADOW )
			drawShadow();

		ClippingMask* clippingMask = GLi->getClippingMask();

		const std::vector<Rectf>& clips = clippingMask->getPlanesClipped();

		if ( !clips.empty() )
			clippingMask->clipPlaneDisable();

		matrixSet();

		smartClipStart( ClipType::BorderBox );

		if ( !ownsFrameBuffer() || ( NULL != mSceneNode && !mSceneNode->usesInvalidation() ) ||
			 invalidated() ) {
			smartClipStart( ClipType::ContentBox );

			if ( 0.f != mAlpha ) {
				drawBackground();

				drawSkin();
			}

			smartClipStart( ClipType::PaddingBox );

			draw();

			drawChildren();

			smartClipEnd( ClipType::PaddingBox );

			if ( 0.f != mAlpha )
				drawForeground();

			smartClipEnd( ClipType::ContentBox );
		}

		drawBorder();

		if ( mNodeFlags & NODE_FLAG_DROPPABLE_HOVERING )
			drawDroppableHovering();

		drawHighlightFocus();

		drawOverNode();

		updateDebugData();

		drawBox();

		smartClipEnd( ClipType::BorderBox );

		matrixUnset();

		if ( !clips.empty() )
			clippingMask->setPlanesClipped( clips );

		postDraw();

		drawHighlightInvalidation();

		writeNodeFlag( NODE_FLAG_VIEW_DIRTY, 0 );
	}
}

void UIWindow::invalidate( Node* invalidator ) {
	if ( mVisible && mAlpha != 0.f ) {
		writeNodeFlag( NODE_FLAG_VIEW_DIRTY, 1 );

		if ( NULL != mSceneNode )
			mSceneNode->invalidate( invalidator );
	}
}

FrameBuffer* UIWindow::getFrameBuffer() const {
	return mFrameBuffer.get();
}

bool UIWindow::isDrawInvalidator() const {
	return NULL != mFrameBuffer;
}

bool UIWindow::invalidated() {
	return 0 != ( mNodeFlags & NODE_FLAG_VIEW_DIRTY );
}

void UIWindow::matrixSet() {
	if ( ownsFrameBuffer() ) {
		if ( NULL != mFrameBuffer ) {
			if ( ( NULL != mSceneNode && !mSceneNode->usesInvalidation() ) || invalidated() ) {
				mFrameBufferBound = true;

				mFrameBuffer->bind();

				mFrameBuffer->clear();
			}

			if ( Vector2f::Zero != mScreenPos ) {
				// Binding draws the pending batch, but an up to date buffer is not bound.
				GlobalBatchRenderer::instance()->draw();
				GLi->pushMatrix();
				GLi->translatef( std::trunc( -mScreenPos.x ), std::trunc( -mScreenPos.y ), 0.f );
			}
		}
	} else {
		UIWidget::matrixSet();
	}
}

void UIWindow::matrixUnset() {
	if ( ownsFrameBuffer() ) {
		GlobalBatchRenderer::instance()->draw();

		if ( Vector2f::Zero != mScreenPos )
			GLi->popMatrix();

		if ( mFrameBufferBound ) {
			mFrameBuffer->unbind();

			mFrameBufferBound = false;
		}

		drawFrameBuffer();
	} else {
		UIWidget::matrixUnset();
	}
}

Uint32 UIWindow::onFocusLoss() {
	checkEphemeralClose();
	return UIWidget::onFocusLoss();
}

bool UIWindow::ownsFrameBuffer() {
	return 0 != ( mStyleConfig.WinFlags & UI_WIN_FRAME_BUFFER );
}

bool UIWindow::isMaximizable() {
	return isResizeable() && 0 != ( mStyleConfig.WinFlags & UI_WIN_MAXIMIZE_BUTTON );
}

bool UIWindow::isResizeable() {
	return 0 != ( mStyleConfig.WinFlags & UI_WIN_RESIZEABLE );
}

Uint32 UIWindow::getWinFlags() const {
	return mStyleConfig.WinFlags;
}

UIWindow* UIWindow::setWindowFlags( const Uint32& winFlags ) {
	mStyleConfig.WinFlags = winFlags;

	updateWinFlags();

	return this;
}

const UIWindow::StyleConfig& UIWindow::getStyleConfig() const {
	return mStyleConfig;
}

UIWindow* UIWindow::setStyleConfig( const StyleConfig& styleConfig ) {
	mStyleConfig = styleConfig;

	updateWinFlags();

	setAlpha( mStyleConfig.BaseAlpha );

	applyDefaultTheme();

	applyMinWinSize();

	return this;
}

UIWindow* UIWindow::setMinWindowSize( const Float& width, const Float& height ) {
	return setMinWindowSize( Sizef( width, height ) );
}

UIWindow* UIWindow::setMinWindowSize( Sizef size ) {
	if ( mStyleConfig.MinWindowSize != size ) {
		mStyleConfig.MinWindowSize = size;

		applyMinWinSize();
	}
	return this;
}

Sizef UIWindow::getMinWindowSizeWithDecoration() {
	Sizef size( getMinWindowSize() );

	if ( mBorderLeft && mBorderRight )
		size.x += mBorderLeft->getSize().getWidth() + mBorderRight->getSize().getWidth();

	if ( mWindowDecoration && mBorderBottom )
		size.y += getTitlebarLayoutHeight() + mBorderBottom->getSize().getHeight();

	return size;
}

Sizef UIWindow::getSizeWithoutDecoration() {
	Sizef size( getSize() );

	if ( mBorderLeft && mBorderRight )
		size.x -= mBorderLeft->getSize().getWidth() + mBorderRight->getSize().getWidth();

	if ( mWindowDecoration && mBorderBottom )
		size.y -= getTitlebarLayoutHeight() + mBorderBottom->getSize().getHeight();

	return size;
}

Sizef UIWindow::getMinWindowTitleSizeRequired() {
	Sizef size( PixelDensity::pxToDp( mTitle != nullptr
										  ? ( mTitle->getTextWidth() + mTitle->getFontSize() * 4 )
										  : 0 ) +
					mPadding.Left + mPadding.Right,
				0 );

	if ( mBorderLeft && mBorderRight )
		size.x += mBorderLeft->getSize().getWidth() + mBorderRight->getSize().getWidth();

	if ( mWindowDecoration )
		size.y += getTitlebarLayoutHeight();

	if ( mButtonClose )
		size.x += mButtonClose->getSize().getWidth();

	if ( mButtonMaximize )
		size.x += mButtonMaximize->getSize().getWidth();

	if ( mButtonMinimize )
		size.x += mButtonMinimize->getSize().getWidth();

	return size;
}

const Sizef& UIWindow::getMinWindowSize() {
	return mStyleConfig.MinWindowSize;
}

bool UIWindow::isModal() {
	return 0 != ( mStyleConfig.WinFlags & UI_WIN_MODAL );
}

UIWidget* UIWindow::getModalWidget() const {
	return mModalNode;
}

void UIWindow::resizeCursor() {
	UISceneNode* sceneNode = getUISceneNode();

	if ( NULL == sceneNode || !isMouseOverMeOrChildren() || !sceneNode->getUseGlobalCursors() ||
		 ( mStyleConfig.WinFlags & UI_WIN_NO_DECORATION ) || !isResizeable() )
		return;

	EventDispatcher* eventDispatcher = sceneNode->getEventDispatcher();

	Vector2i pos = eventDispatcher->getMousePos();

	worldToNode( pos );

	const Node* node = eventDispatcher->getMouseOverNode();

	const Float y = mBorderTop
						? PixelDensity::pxToDp( convertToNodeSpace(
							  getEventDispatcher()->getMousePos().asFloat() ).y )
						: pos.y;

	if ( node == this ) {
		if ( pos.x <= mBorderLeft->getSize().getWidth() ) {
			sceneNode->setCursor( Cursor::SizeNWSE ); // RESIZE_TOPLEFT
		} else if ( pos.x >= ( getSize().getWidth() - mBorderRight->getSize().getWidth() ) ) {
			sceneNode->setCursor( Cursor::SizeNESW ); // RESIZE_TOPRIGHT
		} else if ( mBorderTop ? ( y >= mBorderTop->getPosition().y &&
								   y < getTitlebarLayoutHeight() )
								  : y <= mBorderBottom->getSize().getHeight() ) {
			if ( pos.x < mStyleConfig.MinCornerDistance ) {
				sceneNode->setCursor( Cursor::SizeNWSE ); // RESIZE_TOPLEFT
			} else if ( pos.x > getSize().getWidth() - mStyleConfig.MinCornerDistance ) {
				sceneNode->setCursor( Cursor::SizeNESW ); // RESIZE_TOPRIGHT
			} else {
				sceneNode->setCursor( Cursor::SizeNS ); // RESIZE_TOP
			}
		} else if ( !( eventDispatcher->getPressTrigger() & EE_BUTTON_LMASK ) ) {
			sceneNode->setCursor( Cursor::Arrow );
		}
	} else if ( node == mBorderBottom ) {
		if ( pos.x < mStyleConfig.MinCornerDistance ) {
			sceneNode->setCursor( Cursor::SizeNESW ); // RESIZE_LEFTBOTTOM
		} else if ( pos.x > getSize().getWidth() - mStyleConfig.MinCornerDistance ) {
			sceneNode->setCursor( Cursor::SizeNWSE ); // RESIZE_RIGHTBOTTOM
		} else {
			sceneNode->setCursor( Cursor::SizeNS ); // RESIZE_BOTTOM
		}
	} else if ( node == mBorderLeft ) {
		if ( pos.y >= getSize().getHeight() - mStyleConfig.MinCornerDistance ) {
			sceneNode->setCursor( Cursor::SizeNESW ); // RESIZE_LEFTBOTTOM
		} else {
			sceneNode->setCursor( Cursor::SizeWE ); // RESIZE_LEFT
		}
	} else if ( node == mBorderRight ) {
		if ( pos.y >= getSize().getHeight() - mStyleConfig.MinCornerDistance ) {
			sceneNode->setCursor( Cursor::SizeNWSE ); // RESIZE_RIGHTBOTTOM
		} else {
			sceneNode->setCursor( Cursor::SizeWE ); // RESIZE_RIGHT
		}
	}
}

std::string UIWindow::getWindowFlagsString() const {
	std::vector<std::string> flags;
	if ( getWinFlags() & UI_WIN_DEFAULT_FLAGS )
		flags.push_back( "default" );
	if ( getWinFlags() & UI_WIN_CLOSE_BUTTON )
		flags.push_back( "close" );
	if ( getWinFlags() & UI_WIN_MAXIMIZE_BUTTON )
		flags.push_back( "maximize" );
	if ( getWinFlags() & UI_WIN_DRAGGABLE_CONTAINER )
		flags.push_back( "draggable" );
	if ( getWinFlags() & UI_WIN_SHADOW )
		flags.push_back( "shadow" );
	if ( getWinFlags() & UI_WIN_MODAL )
		flags.push_back( "modal" );
	if ( getWinFlags() & UI_WIN_NO_DECORATION )
		flags.push_back( "borderless" );
	if ( getWinFlags() & UI_WIN_RESIZEABLE )
		flags.push_back( "resizeable" );
	if ( getWinFlags() & UI_WIN_SHARE_ALPHA_WITH_CHILDREN )
		flags.push_back( "shareopacity" );
	if ( getWinFlags() & UI_WIN_USE_DEFAULT_BUTTONS_ACTIONS )
		flags.push_back( "buttonactions" );
	if ( getWinFlags() & UI_WIN_FRAME_BUFFER )
		flags.push_back( "framebuffer" );
	if ( getWinFlags() & UI_WIN_COLOR_BUFFER )
		flags.push_back( "colorbuffer" );
	if ( getWinFlags() & UI_WIN_EPHEMERAL )
		flags.push_back( "ephemeral" );
	return String::join( flags, '|' );
}

std::string UIWindow::getPropertyString( const PropertyDefinition* propertyDef,
										 const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Width:
			return String::fromFloat( getSize().getWidth(), "dp" );
		case PropertyId::Height:
			return String::fromFloat( getSize().getHeight(), "dp" );
		case PropertyId::WindowTitle:
			return getTitle().toUtf8();
		case PropertyId::WindowOpacity:
			return String::toString( getBaseAlpha() / 255.f );
		case PropertyId::WindowButtonsOffset:
			return String::format( "%ddp", mStyleConfig.ButtonsOffset.x ) + " " +
				   String::format( "%ddp", mStyleConfig.ButtonsOffset.y );
		case PropertyId::WindowButtonsPosition:
			return mStyleConfig.ButtonsPosition == ButtonsPosition::Start ? "start" : "end";
		case PropertyId::WindowFlags:
			return getWindowFlagsString();
		case PropertyId::WindowTitlebarSize:
			return String::format( "%ddp", mStyleConfig.TitlebarSize.x ) + " " +
				   String::format( "%ddp", mStyleConfig.TitlebarSize.y );
		case PropertyId::WindowTitlebarCompact:
			return mCompactTitlebar ? "true" : "false";
		case PropertyId::WindowBorderSize:
			return String::format( "%ddp", mStyleConfig.BorderSize.x ) + " " +
				   String::format( "%ddp", mStyleConfig.BorderSize.y );
		case PropertyId::WindowMinSize:
			return String::fromFloat( mStyleConfig.MinWindowSize.x, "dp" ) + " " +
				   String::fromFloat( mStyleConfig.MinWindowSize.y, "dp" );
		case PropertyId::WindowButtonsSeparation:
			return String::format( "%ddp", mStyleConfig.ButtonsSeparation );
		case PropertyId::WindowCornerDistance:
			return String::format( "%ddp", mStyleConfig.MinCornerDistance );
		case PropertyId::WindowTitlebarAutoSize:
			return mStyleConfig.TitlebarAutoSize ? "true" : "false";
		case PropertyId::WindowBorderAutoSize:
			return mStyleConfig.BorderAutoSize ? "true" : "false";
		case PropertyId::WindowShadowColor:
			return mShadowColor.toHexString();
		case PropertyId::WindowShadowSize:
			return mShadowSize.toString();
		case PropertyId::WindowShadowOffset:
			return String::fromFloat( PixelDensity::pxToDp( mShadowOffset.x ), "dp" ) + " " +
				   String::fromFloat( PixelDensity::pxToDp( mShadowOffset.y ), "dp" );
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UIWindow::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::Width,
				   PropertyId::Height,
				   PropertyId::WindowTitle,
				   PropertyId::WindowOpacity,
				   PropertyId::WindowButtonsOffset,
				   PropertyId::WindowButtonsPosition,
				   PropertyId::WindowFlags,
				   PropertyId::WindowTitlebarSize,
				   PropertyId::WindowTitlebarCompact,
				   PropertyId::WindowBorderSize,
				   PropertyId::WindowMinSize,
				   PropertyId::WindowButtonsSeparation,
				   PropertyId::WindowCornerDistance,
				   PropertyId::WindowTitlebarAutoSize,
				   PropertyId::WindowBorderAutoSize };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UIWindow::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Width:
			setWidth( attribute.asDpDimension() );
			break;
		case PropertyId::Height:
			setHeight( attribute.asDpDimension( this ) );
			break;
		case PropertyId::WindowTitle:
			setTitle( getUISceneNode()->getTranslatorString( attribute.value() ) );
			break;
		case PropertyId::WindowOpacity:
			setWindowOpacity( (Uint8)eemin<Uint32>( (Uint32)attribute.asFloat() * 255.f, 255u ) );
			break;
		case PropertyId::WindowButtonsOffset:
			mStyleConfig.ButtonsOffset = attribute.asDpDimensionVector2i( this );
			fixChildrenSize();
			break;
		case PropertyId::WindowButtonsPosition:
			mStyleConfig.ButtonsPosition = String::iequals( attribute.value(), "start" )
											   ? ButtonsPosition::Start
											   : ButtonsPosition::End;
			fixChildrenSize();
			break;
		case PropertyId::WindowFlags: {
			std::string flagsStr = attribute.asString();
			String::toLowerInPlace( flagsStr );
			std::vector<std::string> strings = String::split( flagsStr, '|' );
			Uint32 winflags = 0;

			if ( strings.size() ) {
				for ( std::size_t i = 0; i < strings.size(); i++ ) {
					std::string cur = strings[i];

					if ( "default" == cur )
						winflags |= UI_WIN_DEFAULT_FLAGS;
					else if ( "close" == cur )
						winflags |= UI_WIN_CLOSE_BUTTON;
					else if ( "maximize" == cur )
						winflags |= UI_WIN_MAXIMIZE_BUTTON;
					else if ( "minimize" == cur )
						winflags |= UI_WIN_MINIMIZE_BUTTON;
					else if ( "draggable" == cur )
						winflags |= UI_WIN_DRAGGABLE_CONTAINER;
					else if ( "shadow" == cur )
						winflags |= UI_WIN_SHADOW;
					else if ( "modal" == cur )
						winflags |= UI_WIN_MODAL;
					else if ( "noborder" == cur || "borderless" == cur || "undecorated" == cur )
						winflags |= UI_WIN_NO_DECORATION;
					else if ( "resizeable" == cur )
						winflags |= UI_WIN_RESIZEABLE;
					else if ( "shareopacity" == cur )
						winflags |= UI_WIN_SHARE_ALPHA_WITH_CHILDREN;
					else if ( "buttonactions" == cur )
						winflags |= UI_WIN_USE_DEFAULT_BUTTONS_ACTIONS;
					else if ( "framebuffer" == cur )
						winflags |= UI_WIN_FRAME_BUFFER;
					else if ( "colorbuffer" == cur )
						winflags |= UI_WIN_COLOR_BUFFER;
					else if ( "ephemeral" == cur )
						winflags |= UI_WIN_EPHEMERAL;
				}

				if ( winflags != mStyleConfig.WinFlags ) {
					if ( mLoadedFromXML )
						mStyleConfig.WinFlags = winflags;
					else
						mStyleConfig.WinFlags |= winflags;
					updateWinFlags();
				}
			}
			break;
		}
		case PropertyId::WindowTitlebarSize:
			mStyleConfig.TitlebarSize = attribute.asDpDimensionSizei( this );
			mStyleConfig.TitlebarAutoSize = false;
			fixChildrenSize();
			break;
		case PropertyId::WindowTitlebarCompact:
			mCompactTitlebar = attribute.asBool();
			updateTopBorder();
			fixChildrenSize();
			invalidateDraw();
			break;
		case PropertyId::WindowBorderSize:
			mStyleConfig.BorderSize = attribute.asDpDimensionSizei( this );
			mStyleConfig.BorderAutoSize = false;
			fixChildrenSize();
			break;
		case PropertyId::WindowMinSize:
			mStyleConfig.MinWindowSize = attribute.asDpDimensionSizef( this );
			fixChildrenSize();
			break;
		case PropertyId::WindowButtonsSeparation:
			mStyleConfig.ButtonsSeparation = attribute.asDpDimensionUint( this );
			fixChildrenSize();
			break;
		case PropertyId::WindowCornerDistance:
			mStyleConfig.MinCornerDistance = attribute.asDpDimensionI( this );
			break;
		case PropertyId::WindowTitlebarAutoSize:
			mStyleConfig.TitlebarAutoSize = attribute.asBool();
			fixChildrenSize();
			break;
		case PropertyId::WindowBorderAutoSize:
			mStyleConfig.BorderAutoSize = attribute.asBool();
			fixChildrenSize();
			break;
		case PropertyId::WindowShadowColor:
			mShadowColor = attribute.asColor();
			invalidateDraw();
			break;
		case PropertyId::WindowShadowOffset:
			mShadowOffset = attribute.asVector2f( this, mShadowOffset );
			invalidateDraw();
			break;
		case PropertyId::WindowShadowSize:
			mShadowSize = attribute.asStyleSheetLength();
			invalidateDraw();
			break;
		default:
			return UIWidget::applyProperty( attribute );
	}

	return true;
}

void UIWindow::loadFromXmlNode( const pugi::xml_node& node ) {
	UIWidget::loadFromXmlNode( node );
	mLoadedFromXML = true;
	setStealFocusOnShow( false );
	showWhenReady();
}

void UIWindow::preDraw() {}

void UIWindow::postDraw() {}

Uint32 UIWindow::onKeyDown( const KeyEvent& event ) {
	std::string cmd = mKeyBindings.getCommandFromKeyBind( { event.getKeyCode(), event.getMod() } );
	if ( !cmd.empty() ) {
		executeKeyBindingCommand( cmd );
		return 1;
	}
	Uint32 handled = UIWidget::onKeyDown( event );
	return handled || isModal();
}

KeyBindings& UIWindow::getKeyBindings() {
	return mKeyBindings;
}

KeyBindings* UIWindow::getOwnKeyBindings() {
	return &mKeyBindings;
}

void UIWindow::setKeyBindings( const KeyBindings& keyBindings ) {
	mKeyBindings = keyBindings;
}

void UIWindow::addKeyBindingString( const std::string& shortcut, const std::string& command ) {
	mKeyBindings.addKeybindString( shortcut, command );
}

void UIWindow::addKeyBinding( const KeyBindings::Shortcut& shortcut, const std::string& command ) {
	mKeyBindings.addKeybind( shortcut, command );
}

void UIWindow::replaceKeyBindingString( const std::string& shortcut, const std::string& command ) {
	mKeyBindings.replaceKeybindString( shortcut, command );
}

void UIWindow::replaceKeyBinding( const KeyBindings::Shortcut& shortcut,
								  const std::string& command ) {
	mKeyBindings.replaceKeybind( shortcut, command );
}

void UIWindow::addKeyBindsString( const std::map<std::string, std::string>& binds ) {
	mKeyBindings.addKeybindsString( binds );
}

void UIWindow::addKeyBinds( const KeyBindings::ShortcutMap& binds ) {
	mKeyBindings.addKeybinds( binds );
}

void UIWindow::setKeyBindingCommand( const std::string& command,
									 UIWindow::KeyBindingCommand func ) {
	mKeyBindingCommands[command] = func;
}

void UIWindow::removeKeyBindingCommand( const std::string& command ) {
	mKeyBindingCommands.erase( command );
}

void UIWindow::executeKeyBindingCommand( const std::string& command ) {
	auto cmdIt = mKeyBindingCommands.find( command );
	if ( cmdIt != mKeyBindingCommands.end() ) {
		cmdIt->second();
	}
}

void UIWindow::sendWindowToFront() {
	toFront();
	sendCommonEvent( Event::OnWindowToFront );
}

void UIWindow::checkEphemeralClose() {
	Node* focusNode = getUISceneNode()->getUIEventDispatcher()->getFocusNode();
	if ( !mShowWhenReady && ( mStyleConfig.WinFlags & UI_WIN_EPHEMERAL ) && focusNode != this &&
		 !inParentTreeOf( focusNode ) &&
		 ( !mCheckEphemeralCloseFn || mCheckEphemeralCloseFn( focusNode ) ) )
		closeWindow();
}

void UIWindow::setStealFocusOnShow( bool steal ) {
	mStealFocusOnShow = steal;
}

bool UIWindow::stealsFocusOnShow() const {
	return mStealFocusOnShow;
}

void UIWindow::setCheckEphemeralCloseFn( std::function<bool( Node* focusNode )> fn ) {
	mCheckEphemeralCloseFn = fn;
}

nlohmann::json UIWindow::serialize() const {
	nlohmann::json j;
	j["size"]["dp"]["width"] = getSize().asInt().x;
	j["size"]["dp"]["height"] = getSize().asInt().y;
	j["size"]["percentage"]["width"] = getPixelsSize().x / getUISceneNode()->getSize().x;
	j["size"]["percentage"]["height"] = getPixelsSize().y / getUISceneNode()->getSize().y;
	j["position"]["dp"]["x"] = getPosition().asInt().x;
	j["position"]["dp"]["y"] = getPosition().asInt().y;
	j["position"]["percentage"]["x"] = getPixelsPosition().x / getUISceneNode()->getSize().x;
	j["position"]["percentage"]["y"] = getPixelsPosition().y / getUISceneNode()->getSize().y;
	return j;
}

void UIWindow::unserialize( const nlohmann::json& j ) {
	if ( !j.contains( "size" ) && !j.contains( "position" ) )
		return;

	const Sizef& viewSize( getUISceneNode()->getSize() );
	bool useDp = true;

	if ( j.contains( "size" ) && j["size"].contains( "dp" ) ) {
		const auto& dp = j["size"]["dp"];
		Sizef sz( dp["width"].get<Float>(), dp["height"].get<Float>() );
		if ( sz.getWidth() > viewSize.getWidth() || sz.getHeight() > viewSize.getHeight() )
			useDp = false;
	}

	if ( useDp && j.contains( "position" ) && j["position"].contains( "dp" ) ) {
		const auto& dp = j["position"]["dp"];
		Vector2f pos( dp["x"].get<Float>(), dp["y"].get<Float>() );
		Sizef sz( getSize() );
		if ( j.contains( "size" ) && j["size"].contains( "dp" ) )
			sz = Sizef( j["size"]["dp"]["width"].get<Float>(),
						j["size"]["dp"]["height"].get<Float>() );
		if ( pos.x + sz.getWidth() > viewSize.getWidth() ||
			 pos.y + sz.getHeight() > viewSize.getHeight() )
			useDp = false;
	}

	if ( useDp ) {
		if ( j.contains( "size" ) && j["size"].contains( "dp" ) ) {
			const auto& dp = j["size"]["dp"];
			setSize( Sizef( dp["width"].get<Float>(), dp["height"].get<Float>() ) );
		}
		if ( j.contains( "position" ) && j["position"].contains( "dp" ) ) {
			const auto& dp = j["position"]["dp"];
			setPosition( Vector2f( dp["x"].get<Float>(), dp["y"].get<Float>() ) );
		}
	} else {
		if ( j.contains( "size" ) && j["size"].contains( "percentage" ) ) {
			const auto& pct = j["size"]["percentage"];
			setSize( Sizef( pct["width"].get<Float>() * viewSize.getWidth(),
							pct["height"].get<Float>() * viewSize.getHeight() ) );
		}
		if ( j.contains( "position" ) && j["position"].contains( "percentage" ) ) {
			const auto& pct = j["position"]["percentage"];
			setPosition( Vector2f( pct["x"].get<Float>() * viewSize.getWidth(),
								   pct["y"].get<Float>() * viewSize.getHeight() ) );
		}
	}
}

}} // namespace EE::UI
