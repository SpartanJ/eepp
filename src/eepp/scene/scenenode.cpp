#include <eepp/graphics/framebuffer.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/scene/actionmanager.hpp>
#include <eepp/scene/offthreaddrawinvalidations.hpp>
#include <eepp/scene/realtimeupdate.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/scene/scenenode.hpp>
#include <eepp/window/cursormanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/idleprivate.hpp>
#include <eepp/window/window.hpp>

namespace EE { namespace Scene {

std::atomic<SceneNode::NodeParentChangeCallback> SceneNode::sNodeParentChangeCallback{ nullptr };

void SceneNode::setNodeParentChangeCallback( NodeParentChangeCallback callback ) {
	sNodeParentChangeCallback.store( callback, std::memory_order_relaxed );
}

SceneNode* SceneNode::New( EE::Window::Window* window ) {
	return eeNew( SceneNode, ( window ) );
}

SceneNode::Context::Context( SceneNode* scene ) :
	mPreviousScene( SceneManager::instance()->setCurrentSceneNode( scene ) ),
	mWindowContext( Engine::instance(), scene ? scene->getWindow() : nullptr,
					scene ? &scene->getPixelDensity() : nullptr ) {}

SceneNode::Context::~Context() {
	if ( !mWindowContext.mEngine )
		return;
	auto* manager = SceneManager::existsSingleton();
	if ( manager && mPreviousScene.isValid() && mWindowContext.mPreviousWindow.isValid() ) {
		manager->setCurrentSceneNode( mPreviousScene.get() );
		return;
	}
	auto* engine = Engine::existsSingleton();
	auto* window = engine ? engine->getCurrentWindow() : nullptr;
	auto* scene = manager ? manager->getCurrentSceneNode() : nullptr;
	const Float* density = window ? &window->getPixelDensity() : nullptr;
	if ( window && scene && scene->getWindow() == window )
		density = &scene->getPixelDensity();
	mWindowContext.keepCurrentTarget( density );
}

SceneNode::Context::Context( Context&& other ) noexcept :
	mPreviousScene( std::move( other.mPreviousScene ) ),
	mWindowContext( std::move( other.mWindowContext ) ) {}

SceneNode::Context SceneNode::makeCurrent() {
	return Context( this );
}

const Float& SceneNode::getPixelDensity() const {
	return mWindow ? mWindow->getPixelDensity() : PixelDensity::getPixelDensity();
}

SceneNode::SceneNode( EE::Window::Window* window ) :
	Node(),
	mWindow( window ),
	mActionManager( ActionManager::New() ),
	mFrameBuffer( nullptr ),
	mEventDispatcher( NULL ),
	mFrameBufferBound( false ),
	mUseInvalidation( false ),
	mUseGlobalCursors( true ),
	mUpdateAllChildren( true ),
	mResizeCb( -1 ),
	mDrawDebugData( false ),
	mDrawBoxes( false ),
	mHighlightOver( false ),
	mHighlightFocus( false ),
	mHighlightInvalidation( false ),
	mHighlightFocusColor( 234, 195, 123, 255 ),
	mHighlightOverColor( 195, 123, 234, 255 ),
	mHighlightInvalidationColor( 220, 0, 0, 255 ) {
	mNodeFlags |= NODE_FLAG_SCENENODE;
	mSceneNode = this;

	enableReportSizeChangeToChildren();

	if ( NULL == mWindow ) {
		mWindow = Engine::instance()->getCurrentWindow();
	}

	mResizeCb = mWindow->pushResizeCallback( [this]( auto win ) { resizeNode( win ); } );

	DisplayManager* displayManager = Engine::instance()->getDisplayManager();
	int currentDisplayIndex = getWindow()->getCurrentDisplayIndex();
	Display* currentDisplay = displayManager->getDisplayIndex( currentDisplayIndex );
	mDPI = currentDisplay->getDPI();

	resizeNode( window );
}

SceneNode::~SceneNode() {
	System::Private::ScopedRestoreTarget<SceneNode>::invalidate( this );
	if ( -1 != mResizeCb && NULL != Engine::existsSingleton() &&
		 Engine::instance()->existsWindow( mWindow ) ) {
		mWindow->popResizeCallback( mResizeCb );
	}

	onClose();

	// The children leave this scene's queues and action manager as they go: they must still be
	// alive, as they no longer are when the Node destructor deletes the children.
	childDeleteAll();

	eeSAFE_DELETE( mActionManager );

	if ( !mParentNode )
		eeSAFE_DELETE( mEventDispatcher );

	mFrameBuffer.reset();

	// Close callbacks can also have opened scopes while this scene was still current.
	System::Private::ScopedRestoreTarget<SceneNode>::invalidate( this );
	if ( auto* manager = SceneManager::existsSingleton();
		 manager && manager->getCurrentSceneNode() == this )
		manager->setCurrentSceneNode( nullptr );
}

void SceneNode::enableFrameBuffer() {
	if ( NULL == mFrameBuffer )
		createFrameBuffer();
}

void SceneNode::disableFrameBuffer() {
	mFrameBuffer.reset();

	writeNodeFlag( NODE_FLAG_FRAME_BUFFER, 0 );
}

bool SceneNode::ownsFrameBuffer() const {
	return 0 != ( mNodeFlags & NODE_FLAG_FRAME_BUFFER );
}

void SceneNode::draw() {
	GlobalBatchRenderer::instance()->draw();

	const View& prevView = mWindow->getView();

	mWindow->setView( mWindow->getDefaultView() );

	if ( mVisible && 0 != mAlpha ) {
		updateScreenPos();

		preDraw();

		ClippingMask* clippingMask = GLi->getClippingMask();

		const std::vector<Rectf>& clips = clippingMask->getPlanesClipped();

		if ( !clips.empty() )
			clippingMask->clipPlaneDisable();

		matrixSet();

		if ( NULL == mFrameBuffer || !usesInvalidation() || invalidated() ) {
			bool needsClipPlanes = isClipped() && isMeOrParentTreeScaledOrRotatedOrFrameBuffer();

			clipStart( needsClipPlanes );

			drawChildren();

			clipEnd( needsClipPlanes );
		}

		matrixUnset();

		if ( !clips.empty() )
			clippingMask->setPlanesClipped( clips );

		postDraw();

		writeNodeFlag( NODE_FLAG_VIEW_DIRTY, 0 );
	}

	mWindow->setView( prevView );

	GlobalBatchRenderer::instance()->draw();

	if ( mVerbose && mFirstFrame ) {
		mFirstFrame = false;
		Log::info( "First frame in SceneNode took %.2f ms",
				   mClock.getElapsedTime().asMilliseconds() );
	}
}

void SceneNode::update( const Time& time ) {
	mWindow->updateDisplayMetrics();
	updateScene( time );
}

void SceneNode::updateScene( const Time& time ) {
	mElapsed = time;

	// Draw invalidations requested from other threads since the last update (any scene's nodes).
	Private::OffThreadDrawInvalidations::apply();

	{
		// A real-time update's interval applies to these actions, not to other managers stepped
		// from them.
		Private::RealTimeUpdate::DrivenActions driven( mActionManager );
		mActionManager->update( time );
	}

	if ( NULL == mParentNode && NULL != mEventDispatcher )
		mEventDispatcher->update( time );

	checkClose();

	if ( !mScheduledUpdateRemove.empty() ) {
		for ( auto it = mScheduledUpdateRemove.begin(); it != mScheduledUpdateRemove.end(); ++it )
			mScheduledUpdate.erase( *it );

		mScheduledUpdateRemove.clear();
	}

	// TODO: Handle the case where one of the nodes updated generates the deletion of any of the
	// following nodes. As a rule user should always delete elements with a `close()` call.
	// But it's still allowed to just delete any running node.
	if ( !mScheduledUpdate.empty() ) {
		// After a sleep that only its cap ended, nothing should change in a visible scene: a
		// scheduled update that invalidates it polled state that changed without waking the loop.
		const bool findPolling =
			mWindow && Window::Private::IdleWindowVisibility::isVisible( *mWindow ) &&
			Window::Private::IdleDiagnostics::isCapExpiredFrame( mWindow->getInput() );
		for ( auto& node : mScheduledUpdate ) {
			if ( !findPolling || invalidated() ) {
				node->scheduledUpdate( time );
				continue;
			}
			// Read before the update: scheduledUpdate() can destroy its node.
			const std::type_info& type = typeid( *node );
			const std::string id = node->getId();
			node->scheduledUpdate( time );
			if ( invalidated() )
				Window::Private::IdleDiagnostics::reportPolledChange( type, id );
		}
	}

	if ( mUpdateAllChildren )
		Node::update( time );
}

void SceneNode::onSizeChange() {
	if ( NULL != mFrameBuffer && ( mFrameBuffer->getWidth() < mSize.getWidth() ||
								   mFrameBuffer->getHeight() < mSize.getHeight() ) ) {
		if ( NULL == mFrameBuffer ) {
			createFrameBuffer();
		} else {
			Sizei fboSize( getFrameBufferSize() );
			mFrameBuffer->resize( fboSize.getWidth(), fboSize.getHeight() );
		}
	}

	Node::onSizeChange();
}

void SceneNode::addToCloseQueue( Node* node ) {
	eeASSERT( NULL != node );

	Node* itNode = NULL;

	if ( mCloseList.count( node ) > 0 )
		return;

	// If the parent is closing all his children, we skip all the verifications and add it to the
	// close list
	if ( node->getParent() && node->getParent()->isClosingChildren() ) {
		mCloseList.insert( node );
		return;
	}

	for ( auto& closeNode : mCloseList ) {
		if ( closeNode && closeNode->isParentOf( node ) ) {
			// If a parent will be removed, means that the node
			// that we are trying to queue will be removed by the father
			// so we skip it
			return;
		}
	}

	std::vector<CloseList::iterator> itEraseList;

	for ( auto it = mCloseList.begin(); it != mCloseList.end(); ++it ) {
		itNode = *it;

		if ( NULL == itNode || node->isParentOf( itNode ) ) {
			// if the node added is parent of another node already added,
			// we remove the already added node because it will be deleted
			// by its parent
			itEraseList.push_back( it );
		}
	}

	// We delete all the nodes that don't need to be deleted
	// because of the new added node to the queue
	for ( auto ite = itEraseList.begin(); ite != itEraseList.end(); ++ite ) {
		mCloseList.erase( *ite );
	}

	mCloseList.insert( node );
}

void SceneNode::forgetClose( Node* node ) {
	mCloseList.erase( node );
	for ( ClosingBatch* batch = mClosingBatch; batch; batch = batch->outer )
		batch->nodes.erase( node );
}

bool SceneNode::removeFromCloseQueue( Node* node ) {
	auto it = mCloseList.find( node );
	if ( it != mCloseList.end() ) {
		mCloseList.erase( it );
		return true;
	}
	return false;
}

void SceneNode::checkClose() {
	if ( mCloseList.empty() )
		return;
	// The closes so far, one at a time: a node deletes its closed descendants with it, and they
	// leave the batch as they go. One closed meanwhile waits for the next check.
	ClosingBatch batch;
	batch.nodes.swap( mCloseList );
	batch.outer = mClosingBatch;
	mClosingBatch = &batch;
	while ( !batch.nodes.empty() ) {
		Node* node = *batch.nodes.begin();
		forgetClose( node );
		eeDelete( node );
	}
	mClosingBatch = batch.outer;
}

Sizei SceneNode::getFrameBufferSize() {
	return mSize.ceil().asInt();
}

void SceneNode::createFrameBuffer() {
	writeNodeFlag( NODE_FLAG_FRAME_BUFFER, 1 );
	mFrameBuffer.reset();
	Sizei fboSize( getFrameBufferSize() );
	if ( fboSize.getWidth() < 1 )
		fboSize.setWidth( 1 );
	if ( fboSize.getHeight() < 1 )
		fboSize.setHeight( 1 );
	// A stencil only for applications that asked their window for one: the UI needs none.
	const WindowInfo* info = mWindow->getWindowInfo();
	const bool stencil = info->Framebuffer.Known ? info->Framebuffer.StencilBits > 0
												 : info->ContextConfig.StencilBufferSize > 0;
	mFrameBuffer = FrameBuffer::New( fboSize.getWidth(), fboSize.getHeight(), stencil, false, false,
									 4, mWindow );

	// Frame buffer failed to create?
	if ( mFrameBuffer == nullptr || !mFrameBuffer->created() ) {
		mFrameBuffer.reset();
	}
}

void SceneNode::drawFrameBuffer() {
	if ( NULL != mFrameBuffer ) {
		if ( mFrameBuffer->hasColorBuffer() ) {
			mFrameBuffer->draw( Rect( 0, 0, mSize.getWidth(), mSize.getHeight() ),
								Rect( mScreenPos.x, mScreenPos.y, mScreenPos.x + mSize.getWidth(),
									  mScreenPos.y + mSize.getHeight() ) );
		} else {
			Rect r = Rect( 0, 0, mSize.getWidth(), mSize.getHeight() );
			TextureRegion textureRegion( mFrameBuffer->getTexture(), r, r.getSize().asFloat() );
			Vector2f pos( mScreenPos.trunc() );
			// Cached scene content accumulated with straight-source Alpha() is already
			// premultiplied. Preserve it when writing a native transparent surface.
			const auto blend =
				mWindow->getWindowInfo()->WindowConfig.Style & WindowStyle::Transparent
					? BlendMode( BlendMode::Factor::One, BlendMode::Factor::OneMinusSrcAlpha )
					: BlendMode::Alpha();
			textureRegion.draw( pos.x, pos.y, Color::White, getRotation(), getScale(), blend );
			// Vertex buffers draw with the blend mode in use.
			if ( blend != BlendMode::Alpha() ) {
				GlobalBatchRenderer::instance()->draw();
				BlendMode::setMode( BlendMode::Alpha() );
			}
		}
	}
}

void SceneNode::enableDrawInvalidation() {
	mUseInvalidation = true;
}

void SceneNode::disableDrawInvalidation() {
	mUseInvalidation = false;
}

EE::Window::Window* SceneNode::getWindow() {
	return mWindow;
}

void SceneNode::matrixSet() {
	if ( NULL != mFrameBuffer ) {
		if ( !mUseInvalidation || invalidated() ) {
			mFrameBufferBound = true;

			mFrameBuffer->bind();

			mFrameBuffer->clear();
		}

		if ( 0.f != mScreenPos ) {
			// Binding draws the pending batch, but an up to date buffer is not bound.
			GlobalBatchRenderer::instance()->draw();
			GLi->pushMatrix();
			GLi->translatef( -mScreenPos.x, -mScreenPos.y, 0.f );
		}
	} else {
		Node::matrixSet();
	}
}

void SceneNode::matrixUnset() {
	if ( NULL != mFrameBuffer ) {
		GlobalBatchRenderer::instance()->draw();

		if ( 0.f != mScreenPos )
			GLi->popMatrix();

		if ( mFrameBufferBound ) {
			mFrameBuffer->unbind();

			mFrameBufferBound = false;
		}

		drawFrameBuffer();
	} else {
		Node::matrixUnset();
	}
}

void SceneNode::sendMsg( Node* node, const Uint32& msg, const Uint32& flags ) {
	NodeMessage tMsg( node, msg, flags );
	node->messagePost( &tMsg );
}

void SceneNode::resizeNode( EE::Window::Window* ) {
	setSize( (Float)mWindow->getWidth(), (Float)mWindow->getHeight() );
	sendMsg( this, NodeMessage::WindowResize );
}

FrameBuffer* SceneNode::getFrameBuffer() const {
	return mFrameBuffer.get();
}

void SceneNode::setEventDispatcher( EventDispatcher* eventDispatcher ) {
	mEventDispatcher = eventDispatcher;
}

EventDispatcher* SceneNode::getEventDispatcher() const {
	return mEventDispatcher;
}

void SceneNode::setDrawDebugData( bool debug ) {
	if ( mDrawDebugData != debug ) {
		mDrawDebugData = debug;

		onDrawDebugDataChange();
	}
}

bool SceneNode::getDrawDebugData() const {
	return mDrawDebugData;
}

void SceneNode::setDrawBoxes( bool draw ) {
	mDrawBoxes = draw;
	invalidateDraw();
}

bool SceneNode::getDrawBoxes() const {
	return mDrawBoxes;
}

void SceneNode::setHighlightOver( bool Highlight ) {
	mHighlightOver = Highlight;
	invalidateDraw();
}

bool SceneNode::getHighlightOver() const {
	return mHighlightOver;
}

void SceneNode::setHighlightFocus( bool Highlight ) {
	mHighlightFocus = Highlight;
	invalidateDraw();
}

bool SceneNode::getHighlightFocus() const {
	return mHighlightFocus;
}

void SceneNode::setHighlightInvalidation( bool Highlight ) {
	mHighlightInvalidation = Highlight;
	invalidateDraw();
}

bool SceneNode::getHighlightInvalidation() const {
	return mHighlightInvalidation;
}

void SceneNode::setHighlightOverColor( const Color& color ) {
	mHighlightOverColor = color;
	invalidateDraw();
}

const Color& SceneNode::getHighlightOverColor() const {
	return mHighlightOverColor;
}

void SceneNode::setHighlightFocusColor( const Color& color ) {
	mHighlightFocusColor = color;
	invalidateDraw();
}

const Color& SceneNode::getHighlightFocusColor() const {
	return mHighlightFocusColor;
}

void SceneNode::setHighlightInvalidationColor( const Color& color ) {
	mHighlightInvalidationColor = color;
	invalidateDraw();
}

const Color& SceneNode::getHighlightInvalidationColor() const {
	return mHighlightInvalidationColor;
}

const Time& SceneNode::getElapsed() const {
	return mElapsed;
}

bool SceneNode::usesInvalidation() const {
	return mUseInvalidation;
}

void SceneNode::setUseGlobalCursors( bool use ) {
	mUseGlobalCursors = use;
}

bool SceneNode::getUseGlobalCursors() {
	return mUseGlobalCursors;
}

void SceneNode::setCursor( Cursor::Type cursor ) {
	if ( mUseGlobalCursors ) {
		mWindow->getCursorManager()->set( cursor );
	}
}

bool SceneNode::isDrawInvalidator() const {
	return true;
}

ActionManager* SceneNode::getActionManager() const {
	return mActionManager;
}

void SceneNode::preDraw() {}

void SceneNode::postDraw() {}

void SceneNode::onDrawDebugDataChange() {}

UpdateSchedule SceneNode::getNextUpdateTime() {
	UpdateSchedule schedule = mActionManager->getNextUpdateTime();
	if ( !mCloseList.empty() || Private::OffThreadDrawInvalidations::isAnyPending() )
		schedule.everyFrame = true;
	return schedule;
}

void SceneNode::subscribeScheduledUpdate( Node* node ) {
	mScheduledUpdate.insert( node );
	auto it = mScheduledUpdateRemove.find( node );
	if ( it != mScheduledUpdateRemove.end() )
		mScheduledUpdateRemove.erase( it );
}

void SceneNode::unsubscribeScheduledUpdate( Node* node ) {
	mScheduledUpdateRemove.insert( node );
}

bool SceneNode::isSubscribedForScheduledUpdate( Node* node ) {
	return mScheduledUpdate.count( node ) > 0;
}

bool SceneNode::getUpdateAllChildren() const {
	return mUpdateAllChildren;
}

void SceneNode::setUpdateAllChildren( bool updateAllChildren ) {
	mUpdateAllChildren = updateAllChildren;
}

const Float& SceneNode::getDPI() const {
	return mDPI;
}

bool SceneNode::getVerbose() const {
	return mVerbose;
}

void SceneNode::setVerbose( bool verbose ) {
	mVerbose = verbose;
}

}} // namespace EE::Scene
