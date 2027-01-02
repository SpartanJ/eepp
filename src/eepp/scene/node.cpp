#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/scene/action.hpp>
#include <eepp/scene/actionmanager.hpp>
#include <eepp/scene/eventconnectionstate.hpp>
#include <eepp/scene/node.hpp>
#include <eepp/scene/offthreaddrawinvalidations.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/scene/scenenode.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/idleprivate.hpp>
#include <eepp/window/input.hpp>

#include <atomic>
#include <cmath>
#include <mutex>

namespace EE { namespace Scene {

Node* Node::New() {
	return eeNew( Node, () );
}

std::atomic<Uint64> Node::sParentChanges{ 0 };

Node::Node() :
	mIdHash( 0 ),
	mSize( 0, 0 ),
	mAlpha( 255.f ),
	mData( 0 ),
	mParentNode( NULL ),
	mSceneNode( NULL ),
	mNodeDrawInvalidator( NULL ),
	mChild( NULL ),
	mChildLast( NULL ),
	mNext( NULL ),
	mPrev( NULL ),
	mNodeFlags( NODE_FLAG_POSITION_DIRTY | NODE_FLAG_POLYGON_DIRTY ),
	mBlend( BlendMode::Alpha() ),
	mVisible( true ),
	mEnabled( true ) {}

Node::~Node() {
	Private::OffThreadDrawInvalidations::forget( this );

	// Deleted by one of its own listeners: the rest of that dispatch must not run for it.
	if ( mEventConnectionState && mEventConnectionState->isDispatching() )
		mEventConnectionState->clear();

	if ( !SceneManager::instance()->isShuttingDown() && NULL != mSceneNode ) {
		if ( mSceneNode != this && NULL != mSceneNode->getActionManager() )
			mSceneNode->getActionManager()->removeAllActionsFromTarget( this );

		if ( mNodeFlags & NODE_FLAG_SCHEDULED_UPDATE )
			mSceneNode->unsubscribeScheduledUpdate( this );
	}

	childDeleteAll();

	// Deleted before its scene checked its closes, as with its parent: the scene must not delete
	// it again. After the children, which may have closed it while they went.
	if ( ( mNodeFlags & NODE_FLAG_CLOSE ) && NULL != mSceneNode && mSceneNode != this &&
		 !SceneManager::instance()->isShuttingDown() ) {
		mSceneNode->forgetClose( this );
	}

	if ( NULL != mParentNode )
		mParentNode->childRemove( this );

	EventDispatcher* eventDispatcher = getEventDispatcher();

	if ( NULL != eventDispatcher ) {
		if ( eventDispatcher->getFocusNode() == this && mSceneNode != this ) {
			eventDispatcher->setFocusNode( mSceneNode );
		}

		if ( eventDispatcher->getLastFocusNode() == this && mSceneNode != this ) {
			eventDispatcher->setLastFocusNode( mSceneNode );
		}

		if ( eventDispatcher->getMouseOverNode() == this && mSceneNode != this ) {
			eventDispatcher->setMouseOverNode( mSceneNode );
		}

		if ( eventDispatcher->getMouseDownNode() == this ) {
			eventDispatcher->resetMouseDownNode();
		}
	}
}

void Node::worldToNodeTranslation( Vector2f& Pos ) const {
	Node* ParentLoop = mParentNode;

	Pos -= mPosition;

	while ( NULL != ParentLoop ) {
		const Vector2f& ParentPos = ParentLoop->getPosition();

		Pos -= ParentPos;

		ParentLoop = ParentLoop->getParent();
	}
}

void Node::nodeToWorldTranslation( Vector2f& Pos ) const {
	Node* ParentLoop = mParentNode;

	while ( NULL != ParentLoop ) {
		const Vector2f& ParentPos = ParentLoop->getPosition();

		Pos += ParentPos;

		ParentLoop = ParentLoop->getParent();
	}
}

void Node::messagePost( const NodeMessage* Msg ) {
	Node* node = this;
	while ( NULL != node ) {
		if ( node->onMessage( Msg ) )
			break;
		node = node->getParent();
	}
}

Uint32 Node::onMessage( const NodeMessage* ) {
	return 0;
}

void Node::setInternalPosition( const Vector2f& Pos ) {
	Transformable::setPosition( Vector2f( Pos.x, Pos.y ) );
	invalidateParentSubtreeFit();
	setDirty();
}

void Node::setPosition( const Vector2f& Pos ) {
	if ( Pos != getPosition() ) {
		setInternalPosition( Pos );
		onPositionChange();
	}
}

Node* Node::setPosition( const Float& x, const Float& y ) {
	setPosition( Vector2f( x, y ) );
	return this;
}

void Node::setInternalSize( const Sizef& size ) {
	mSize = size;
	invalidateSubtreeFit();
	mNodeFlags |= NODE_FLAG_POLYGON_DIRTY;
	updateCenter();
	onSizeChange();
	sendCommonEvent( Event::OnSizeChange );
	invalidateDraw();
}

void Node::scheduledUpdate( const Time& ) {}

Node* Node::setSize( const Sizef& size ) {
	if ( size != mSize )
		setInternalSize( size );

	return this;
}

Node* Node::setSize( const Float& Width, const Float& Height ) {
	return setSize( Vector2f( Width, Height ) );
}

void Node::setInternalWidth( const Float& width ) {
	setInternalSize( Sizef( width, getSize().getHeight() ) );
}

void Node::setInternalHeight( const Float& height ) {
	setInternalSize( Sizef( getSize().getWidth(), height ) );
}

Node* Node::setVisible( const bool& visible, bool emitEventNotification ) {
	if ( mVisible != visible ) {
		mVisible = visible;
		invalidateParentSubtreeFit();
		if ( emitEventNotification )
			onVisibilityChange();
	}
	return this;
}

Node* Node::setChildrenVisibility( bool visible, bool emitEventNotification ) {
	Node* child = mChild;
	if ( emitEventNotification ) {
		while ( child ) {
			child->setVisible( visible );
			child = child->mNext;
		}
	} else {
		while ( child ) {
			child->mVisible = visible;
			child = child->mNext;
		}
		invalidateSubtreeFit();
	}
	return this;
}

bool Node::hasVisibility() const {
	const Node* cur = this;
	while ( cur ) {
		if ( !cur->isVisible() )
			return false;
		cur = cur->getParent();
	}
	return true;
}

Node* Node::setEnabled( const bool& enabled ) {
	if ( mEnabled != enabled ) {
		mEnabled = enabled;
		onEnabledChange();
	}
	return this;
}

void Node::updateDrawInvalidator( bool force ) {
	mNodeDrawInvalidator = getDrawInvalidator();

	if ( NULL != mChild && ( mChild->mNodeDrawInvalidator != mNodeDrawInvalidator || force ) ) {
		Node* child = mChild;
		while ( NULL != child ) {
			child->updateDrawInvalidator();
			child = child->mNext;
		}
	}
}

void Node::subscribeScheduledUpdate() {
	if ( NULL != mSceneNode ) {
		mSceneNode->subscribeScheduledUpdate( this );
		writeNodeFlag( NODE_FLAG_SCHEDULED_UPDATE, 1 );
	}
}

void Node::unsubscribeScheduledUpdate() {
	if ( NULL != mSceneNode ) {
		mSceneNode->unsubscribeScheduledUpdate( this );
		writeNodeFlag( NODE_FLAG_SCHEDULED_UPDATE, 0 );
	}
}

Node* Node::setParent( Node* parent ) {
	eeASSERT( NULL != parent );

	if ( parent == mParentNode )
		return this;

	const bool hadParent = mParentNode != nullptr;
	const bool checkContext =
		mChild != nullptr || ( mNodeFlags & NODE_FLAG_PROVIDES_PARENT_TREE_CONTEXT );
	const Uint32 previousContext =
		checkContext && hadParent ? mParentNode->getParentTreeContext() : 0;

	if ( NULL != mParentNode )
		mParentNode->childRemove( this );

	assignParent( parent );

	updateDrawInvalidator();

	if ( NULL != mParentNode )
		mParentNode->childAdd( this );

	setDirty();

	if ( mSceneNode != findSceneNode() )
		onSceneChange();

	// Ordinary leaves need no context lookup because they cannot trigger a subtree walk.
	// Initial attachment must refresh a detached subtree's potentially stale inherited state.
	const Uint32 nextContext = checkContext && hadParent ? parent->getParentTreeContext() : 0;
	if ( !checkContext || !hadParent || previousContext != nextContext ||
		 ( ( previousContext | nextContext ) & ParentTreeContextUnstable ) ) {
		onParentTreeChange();
	}
	onParentChange();
	SceneNode::notifyNodeParentChange( this, false );

	return this;
}

bool Node::isParentOf( const Node* node ) const {
	eeASSERT( NULL != node );
	Node* tParent = node->mParentNode;
	while ( NULL != tParent ) {
		if ( this == tParent )
			return true;
		tParent = tParent->mParentNode;
	}
	return false;
}

void Node::close() {
	mNodeFlags |= NODE_FLAG_CLOSE;

	if ( NULL != mSceneNode ) {
		mSceneNode->addToCloseQueue( this );
	}
}

void Node::draw() {}

void Node::update( const Time& time ) {
	Node* childLoop = mChild;

	while ( NULL != childLoop ) {
		childLoop->update( time );
		childLoop = childLoop->mNext;
	}
}

void Node::sendMouseEvent( const Uint32& event, const Vector2i& pos, const Uint32& flags ) {
	MouseEvent MouseEvent( this, event, pos, flags );
	sendEvent( &MouseEvent );
}

void Node::sendCommonEvent( const Uint32& event ) {
	Event CommonEvent( this, event );
	sendEvent( &CommonEvent );
}

void Node::sendTextEvent( const Uint32& event, const std::string& text ) {
	TextEvent tevent( this, event, text );
	sendEvent( &tevent );
}

Uint32 Node::onTextInput( const TextInputEvent& event ) {
	sendEvent( &event );
	return 0;
}

Uint32 Node::onTextEditing( const TextEditingEvent& event ) {
	sendEvent( &event );
	return 0;
}

Uint32 Node::onKeyDown( const KeyEvent& Event ) {
	sendEvent( &Event );
	return 0;
}

Uint32 Node::onKeyUp( const KeyEvent& Event ) {
	sendEvent( &Event );
	return 0;
}

Uint32 Node::onMouseMove( const Vector2i& Pos, const Uint32& Flags ) {
	sendMouseEvent( Event::MouseMove, Pos, Flags );
	return 1;
}

Uint32 Node::onMouseDown( const Vector2i& Pos, const Uint32& Flags ) {
	sendMouseEvent( Event::MouseDown, Pos, Flags );
	return 1;
}

Uint32 Node::onMouseUp( const Vector2i& Pos, const Uint32& Flags ) {
	sendMouseEvent( Event::MouseUp, Pos, Flags );
	return 1;
}

Uint32 Node::onMouseClick( const Vector2i& Pos, const Uint32& Flags ) {
	sendMouseEvent( Event::MouseClick, Pos, Flags );
	return 1;
}

Uint32 Node::onMouseDoubleClick( const Vector2i& Pos, const Uint32& Flags ) {
	sendMouseEvent( Event::MouseDoubleClick, Pos, Flags );
	return 1;
}

Uint32 Node::onMouseOver( const Vector2i& Pos, const Uint32& Flags ) {
	if ( NULL != mParentNode && mParentNode->isMouseOverMeOrChildren() )
		mParentNode->onMouseOver( Pos, Flags );

	writeNodeFlag( NODE_FLAG_MOUSEOVER, 1 );

	EventDispatcher* eventDispatcher = NULL != mSceneNode ? mSceneNode->getEventDispatcher() : NULL;

	if ( NULL != eventDispatcher && eventDispatcher->getMouseOverNode() == this )
		sendMouseEvent( Event::MouseEnter, Pos, Flags );

	sendMouseEvent( Event::MouseOver, Pos, Flags );

	return 1;
}

Uint32 Node::onMouseLeave( const Vector2i& Pos, const Uint32& Flags ) {
	if ( NULL != mParentNode && !mParentNode->isMouseOverMeOrChildren() )
		mParentNode->onMouseLeave( Pos, Flags );

	writeNodeFlag( NODE_FLAG_MOUSEOVER, 0 );

	EventDispatcher* eventDispatcher = NULL != mSceneNode ? mSceneNode->getEventDispatcher() : NULL;

	if ( NULL != eventDispatcher && eventDispatcher->getMouseOverNode() != this )
		sendMouseEvent( Event::MouseLeave, Pos, Flags );

	sendMouseEvent( Event::MouseOut, Pos, Flags );

	return 1;
}

Uint32 Node::onMouseWheel( const Vector2f& offset, bool flipped ) {
	if ( !hasEventsOfType( Event::MouseWheel ) )
		return 0;

	const Vector2i position =
		getEventDispatcher() ? getEventDispatcher()->getMousePos() : Vector2i::Zero;
	MouseWheelEvent event( this, position, offset, flipped );

	// A listener that ran consumes the wheel event. One registered during a dispatch still in
	// progress counts in hasEventsOfType() but does not run yet, so it does not consume it.
	// Overrides can intentionally avoid calling this implementation to handle the wheel without
	// dispatching the generic event callback.
	return sendEvent( &event ) ? 1 : 0;
}

Uint32 Node::onCalculateDrag( const Vector2f&, const Uint32& ) {
	return 1;
}

void Node::onClose() {
	sendCommonEvent( Event::OnClose );
}

Node* Node::getNextNodeLoop() const {
	if ( NULL == mNext )
		return getParent()->getFirstChild();
	else
		return mNext;
}

Node* Node::setData( const UintPtr& data ) {
	if ( data != mData ) {
		mData = data;
		sendCommonEvent( Event::OnDataChanged );
	}
	return this;
}

Node* Node::setBlendMode( const BlendMode& blend ) {
	if ( mBlend != blend ) {
		mBlend = blend;
		invalidateDraw();
	}
	return this;
}

const BlendMode& Node::getBlendMode() const {
	return mBlend;
}

Node* Node::toFront() {
	if ( NULL != mParentNode && mParentNode->mChildLast != this ) {
		mParentNode->childRemove( this );
		mParentNode->childAdd( this );
		SceneNode::notifyNodeParentChange( this, false );
	}
	return this;
}

Node* Node::toBack() {
	if ( NULL != mParentNode && mParentNode->mChild != this ) {
		mParentNode->childAddAt( this, 0 );
	}
	return this;
}

void Node::toPosition( const Uint32& Pos ) {
	if ( NULL != mParentNode ) {
		mParentNode->childAddAt( this, Pos );
	}
}

void Node::onVisibilityChange() {
	sendCommonEvent( Event::OnVisibleChange );
	invalidateDraw();
}

void Node::onEnabledChange() {
	EventDispatcher* eventDispatcher = NULL != mSceneNode ? mSceneNode->getEventDispatcher() : NULL;

	if ( !isEnabled() && NULL != eventDispatcher && NULL != eventDispatcher->getFocusNode() ) {
		if ( isChild( eventDispatcher->getFocusNode() ) ) {
			eventDispatcher->setFocusNode( NULL );
		}
	}

	sendCommonEvent( Event::OnEnabledChange );
	invalidateDraw();
}

void Node::onPositionChange() {
	sendCommonEvent( Event::OnPositionChange );
	invalidateDraw();
}

void Node::onSizeChange() {
	updateOriginPoint();
	applyRotationOrigin();
	applyScaleOrigin();

	invalidateDraw();
}

Rectf Node::getScreenBounds() const {
	return Rectf( mScreenPos.trunc(),
				  Sizef( std::trunc( mSize.getWidth() ), std::trunc( mSize.getHeight() ) ) );
}

Rectf Node::getLocalBounds() const {
	return Rectf( 0, 0, mSize.getWidth(), mSize.getHeight() );
}

void Node::setNodeFlags( const Uint32& flags ) {
	mNodeFlags = flags;
}

void Node::drawChildren() {
	if ( isReverseDraw() ) {
		Node* child = mChildLast;

		while ( NULL != child ) {
			if ( child->mVisible ) {
				child->nodeDraw();
			}

			child = child->mPrev;
		}
	} else {
		Node* child = mChild;

		while ( NULL != child ) {
			if ( child->mVisible ) {
				child->nodeDraw();
			}

			child = child->mNext;
		}
	}
}

bool Node::subtreeFitsBounds() {
	if ( mSubtreeFit > SubtreeFit::Drawn )
		return mSubtreeFit >= SubtreeFit::Fits;

	static constexpr Uint32 UnboundedFlags = NODE_FLAG_ROTATED | NODE_FLAG_SCALED |
											 NODE_FLAG_FRAME_BUFFER | NODE_FLAG_SCENENODE |
											 NODE_FLAG_WINDOW;
	// Written so that a NaN doesn't fit. An out of view clipped node draws none of its children.
	const auto fits = [this]( Node* child ) {
		return ( child->mNodeFlags & NODE_FLAG_UINODE ) &&
			   !( child->mNodeFlags & UnboundedFlags ) && child->mPosition.x >= 0.f &&
			   child->mPosition.y >= 0.f && child->mSize.x >= 0.f && child->mSize.y >= 0.f &&
			   child->mPosition.x + child->mSize.x <= mSize.x &&
			   child->mPosition.y + child->mSize.y <= mSize.y &&
			   !( child->mEventConnectionState &&
				  child->mEventConnectionState->listeners( Event::OnUpdateScreenPosition ) ) &&
			   ( child->isClipped() || child->subtreeFitsBounds() );
	};

	mSubtreeFit = SubtreeFit::Fits;
	for ( Node* child = mChild; child; child = child->mNext ) {
		if ( child->mVisible && !fits( child ) ) {
			mSubtreeFit = SubtreeFit::Overflows;
			break;
		}
	}
	return mSubtreeFit == SubtreeFit::Fits;
}

void Node::nodeDraw() {
	if ( mVisible ) {
		if ( mNodeFlags & NODE_FLAG_POSITION_DIRTY )
			updateScreenPos();

		matrixSet();

		bool needsClipPlanes = isClipped() && isMeOrParentTreeScaledOrRotatedOrFrameBuffer();

		clipStart( needsClipPlanes );

		draw();

		drawChildren();

		clipEnd( needsClipPlanes );

		matrixUnset();
	}
}

Uint32 Node::forceKeyDown( const KeyEvent& event ) {
	return onKeyDown( event );
}

Uint32 Node::foceKeyUp( const KeyEvent& event ) {
	return onKeyUp( event );
}

Uint32 Node::forceTextInput( const TextInputEvent& event ) {
	return onTextInput( event );
}

const Vector2f& Node::getScreenPos() const {
	if ( mNodeFlags & NODE_FLAG_POSITION_DIRTY )
		const_cast<Node*>( this )->updateScreenPos();
	return mScreenPos;
}

Rectf Node::getScreenRect() const {
	return Rectf( getScreenPos(), getPixelsSize() );
}

void Node::clipStart( bool needsClipPlanes ) {
	if ( mVisible && isClipped() ) {
		clipSmartEnable( mScreenPos.x, mScreenPos.y, mSize.getWidth(), mSize.getHeight(),
						 needsClipPlanes );
	}
}

void Node::clipEnd( bool needsClipPlanes ) {
	if ( mVisible && isClipped() ) {
		clipSmartDisable( needsClipPlanes );
	}
}

void Node::matrixSet() {
	if ( mNodeFlags & ( NODE_FLAG_SCALED | NODE_FLAG_ROTATED ) ) {
		GlobalBatchRenderer::instance()->draw();

		GLi->pushMatrix();

		Vector2f scaleCenter = getScaleCenter();
		GLi->translatef( scaleCenter.x, scaleCenter.y, 0.f );
		GLi->scalef( getScale().x, getScale().y, 1.0f );
		GLi->translatef( -scaleCenter.x, -scaleCenter.y, 0.f );

		Vector2f rotationCenter = getRotationCenter();
		GLi->translatef( rotationCenter.x, rotationCenter.y, 0.f );
		GLi->rotatef( getRotation(), 0.0f, 0.0f, 1.0f );
		GLi->translatef( -rotationCenter.x, -rotationCenter.y, 0.f );
	}
}

void Node::matrixUnset() {
	if ( mNodeFlags & ( NODE_FLAG_SCALED | NODE_FLAG_ROTATED ) ) {
		GlobalBatchRenderer::instance()->draw();

		GLi->popMatrix();
	}
}

void Node::childDeleteAll() {
	while ( NULL != mChild ) {
		eeDelete( mChild );
	}
}

void Node::childAdd( Node* node ) {
	if ( NULL == mChild ) {
		mChild = node;
		mChildLast = node;
		mChild->mPrev = NULL;
		mChild->mNext = NULL;
	} else {
		mChildLast->mNext = node;
		node->mPrev = mChildLast;
		node->mNext = NULL;
		mChildLast = node;
	}

	eeASSERT( !( NULL == mChildLast && NULL != mChild ) );
	invalidateSubtreeFit();

	onChildCountChange( node, false );
}

void Node::childAddAt( Node* node, Uint32 index ) {
	eeASSERT( NULL != node );
	const bool reparenting = node->mParentNode != this;
	if ( !reparenting ) {
		// Detect no-ops before unlinking. Stop at the requested index, so moving to index zero
		// stays constant-time even when the child is near the end of a large list.
		Node* child = mChild;
		Uint32 position = 0;
		while ( child && child != node && position < index ) {
			child = child->mNext;
			++position;
		}
		if ( child == node && ( position == index || node == mChildLast ) )
			return;
	}

	const bool hadParent = node->mParentNode != nullptr;
	const bool checkContext =
		reparenting && ( node->mChild != nullptr ||
						 ( node->mNodeFlags & NODE_FLAG_PROVIDES_PARENT_TREE_CONTEXT ) );
	const Uint32 previousContext =
		checkContext && hadParent ? node->mParentNode->getParentTreeContext() : 0;

	// Reparent directly at the requested index, not via setParent()'s intermediate append.
	if ( node->mParentNode )
		node->mParentNode->childRemove( node );
	node->assignParent( this );
	if ( reparenting )
		node->updateDrawInvalidator();

	// Source-removal callbacks can reorder or delete destination siblings. Locate the insertion
	// slot after they return rather than keeping a sibling pointer across those callbacks.
	Node* nodeLoop = mChild;

	if ( nodeLoop == NULL ) {
		mChild = node;
		mChildLast = node;
		node->mNext = NULL;
		node->mPrev = NULL;
	} else {
		if ( index == 0 ) {
			if ( NULL != mChild )
				mChild->mPrev = node;

			node->mNext = mChild;
			node->mPrev = NULL;
			mChild = node;

			if ( mChild->mNext == NULL )
				mChildLast = mChild;
		} else {
			Uint32 i = 0;

			while ( NULL != nodeLoop->mNext && ++i < index ) {
				nodeLoop = nodeLoop->mNext;
			}

			Node* ChildTmp = nodeLoop->mNext;
			nodeLoop->mNext = node;
			node->mPrev = nodeLoop;
			node->mNext = ChildTmp;

			if ( NULL != ChildTmp ) {
				ChildTmp->mPrev = node;
			} else {
				mChildLast = node;
			}
		}
	}

	eeASSERT( !( NULL == mChildLast && NULL != mChild ) );
	invalidateSubtreeFit();
	if ( !reparenting )
		SceneNode::notifyNodeParentChange( node, false );
	onChildCountChange( node, false );
	if ( reparenting ) {
		// Match setParent()'s lifecycle, but let scene and parent hooks see the final index.
		node->setDirty();
		// Scene-specific rebinding constraints belong to onSceneChange(), as in setParent().
		if ( node->mSceneNode != node->findSceneNode() )
			node->onSceneChange();
		// Indexed insertion must refresh inherited state just like setParent(), but only after
		// the final sibling links and scene binding are in place.
		const Uint32 nextContext = checkContext && hadParent ? getParentTreeContext() : 0;
		if ( !checkContext || !hadParent || previousContext != nextContext ||
			 ( ( previousContext | nextContext ) & ParentTreeContextUnstable ) ) {
			node->onParentTreeChange();
		}
		node->onParentChange();
		SceneNode::notifyNodeParentChange( node, false );
	}
}

void Node::childRemove( Node* node ) {
	// Observers capture the old hierarchy before unlinking. With no observer, this is one
	// relaxed load without a call, allocation or dependency on higher-level node types.
	SceneNode::notifyNodeParentChange( node, true );
	if ( node == mChild ) {
		mChild = mChild->mNext;

		if ( NULL != mChild ) {
			mChild->mPrev = NULL;

			if ( node == mChildLast )
				mChildLast = mChild;
		} else {
			mChildLast = NULL;
		}
	} else {
		if ( mChildLast == node )
			mChildLast = mChildLast->mPrev;

		if ( node->mPrev )
			node->mPrev->mNext = node->mNext;

		if ( NULL != node->mNext ) {
			node->mNext->mPrev = node->mPrev;
			node->mNext = NULL;
		}

		node->mPrev = NULL;
	}

	eeASSERT( !( NULL == mChildLast && NULL != mChild ) );
	invalidateSubtreeFit();

	onChildCountChange( node, true );
}

void Node::closeAllChildren() {
	Node* childLoop = mChild;
	writeNodeFlag( NODE_FLAG_CLOSING_CHILDREN, 1 );
	while ( NULL != childLoop ) {
		childLoop->close();
		childLoop = childLoop->mNext;
	}
	writeNodeFlag( NODE_FLAG_CLOSING_CHILDREN, 0 );
}

const std::string& Node::getId() const {
	return mId;
}

Node* Node::setId( const std::string& id ) {
	mId = id;
	mIdHash = String::hash( id );
	onIdChange();
	return this;
}

void Node::onIdChange() {
	sendCommonEvent( Event::OnIdChange );
}

bool Node::inClosingTree() const {
	if ( isClosing() )
		return true;
	Node* parent = mParentNode;
	while ( parent != nullptr ) {
		if ( parent->isClosing() )
			return true;
		parent = parent->mParentNode;
	}
	return false;
}

static bool isNestedSceneBoundary( const Node* child ) {
	return child->isSceneNode() && child->getSceneNode() == child;
}

Node* Node::findIdHash( const String::HashType& idHash ) const {
	if ( !isClosing() && mIdHash == idHash && !inClosingTree() ) {
		return const_cast<Node*>( this );
	} else {
		Node* child = mChild;

		while ( NULL != child ) {
			if ( !child->isClosing() && child->getIdHash() == idHash && !child->inClosingTree() )
				return child;
			if ( isNestedSceneBoundary( child ) ) {
				child = child->mNext;
				continue;
			}
			Node* foundNode = child->findIdHash( idHash );

			if ( NULL != foundNode )
				return foundNode;

			child = child->mNext;
		}
	}

	return NULL;
}

Node* Node::find( const std::string& id ) const {
	return findIdHash( String::hash( id ) );
}

Node* Node::hasChildHash( const String::HashType& idHash ) const {
	Node* child = mChild;
	while ( NULL != child ) {
		if ( child->getIdHash() == idHash )
			return child;
		child = child->mNext;
	}
	return nullptr;
}

Node* Node::hasChild( const std::string& id ) const {
	return hasChildHash( String::hash( id ) );
}

Node* Node::findByType( const Uint32& type ) const {
	if ( !isClosing() && isType( type ) && !inClosingTree() ) {
		return const_cast<Node*>( this );
	} else {
		Node* child = mChild;
		while ( NULL != child ) {
			if ( !child->isClosing() && child->isType( type ) && !child->inClosingTree() )
				return child;
			if ( isNestedSceneBoundary( child ) ) {
				child = child->mNext;
				continue;
			}
			Node* foundNode = child->findByType( type );
			if ( NULL != foundNode )
				return foundNode;
			child = child->mNext;
		}
	}

	return NULL;
}

std::vector<Node*> Node::findAllByType( const Uint32& type ) const {
	std::vector<Node*> nodes;

	if ( !isClosing() && isType( type ) && !inClosingTree() )
		nodes.push_back( const_cast<Node*>( this ) );

	Node* child = mChild;
	while ( NULL != child ) {
		if ( isNestedSceneBoundary( child ) ) {
			if ( !child->isClosing() && child->isType( type ) && !child->inClosingTree() )
				nodes.push_back( child );
			child = child->mNext;
			continue;
		}
		std::vector<Node*> foundNode = child->findAllByType( type );
		if ( !foundNode.empty() )
			nodes.insert( nodes.end(), foundNode.begin(), foundNode.end() );
		child = child->mNext;
	}

	return nodes;
}

bool Node::inNodeTree( Node* node ) const {
	if ( this == node ) {
		return true;
	} else {
		Node* child = mChild;
		while ( NULL != child ) {
			if ( child->inNodeTree( node ) )
				return true;
			child = child->mNext;
		}
	}

	return false;
}

bool Node::isChild( Node* child ) const {
	Node* childLoop = mChild;

	while ( NULL != childLoop ) {
		if ( child == childLoop )
			return true;

		childLoop = childLoop->mNext;
	}

	return false;
}

bool Node::inParentTreeOf( Node* child ) const {
	Node* node = child->mParentNode;
	while ( NULL != node ) {
		if ( node == this )
			return true;
		node = node->mParentNode;
	}
	return false;
}

bool Node::inParentTreeOfType( Uint32 type ) const {
	Node* node = mParentNode;
	while ( NULL != node ) {
		if ( node->isType( type ) )
			return true;
		node = node->mParentNode;
	}
	return false;
}

Node* Node::getParentOfType( Uint32 type ) const {
	Node* node = mParentNode;
	while ( NULL != node ) {
		if ( node->isType( type ) )
			return node;
		node = node->mParentNode;
	}
	return nullptr;
}

void Node::setLoadingState( bool loading ) {
	writeNodeFlag( NODE_FLAG_LOADING, loading ? 1 : 0 );
}

Uint32 Node::getChildCount() const {
	Node* child = mChild;
	Uint32 count = 0;
	while ( NULL != child ) {
		child = child->mNext;
		count++;
	}
	return count;
}

Uint32 Node::getChildOfTypeCount( const Uint32& type ) const {
	Node* childLoop = mChild;
	Uint32 count = 0;

	while ( NULL != childLoop ) {
		if ( childLoop->getType() == type ) {
			count++;
		}
		childLoop = childLoop->mNext;
	}

	return count;
}

Node* Node::getChildAt( Uint32 index ) const {
	Node* child = mChild;

	while ( NULL != child && index ) {
		child = child->mNext;
		index--;
	}

	return child;
}

Uint32 Node::getNodeIndex() const {
	Uint32 nodeIndex = 0;
	if ( NULL != mParentNode ) {
		Node* parentChild = mParentNode->mChild;
		while ( parentChild != NULL ) {
			if ( parentChild == this )
				return nodeIndex;
			parentChild = parentChild->mNext;
			nodeIndex++;
		};
	}
	return nodeIndex;
}

Uint32 Node::getNodeOfTypeIndex() const {
	Uint32 nodeIndex = 0;
	Uint32 type = getType();
	if ( NULL != mParentNode ) {
		Node* parentChild = mParentNode->mChild;
		while ( parentChild != NULL ) {
			if ( parentChild == this )
				return nodeIndex;
			if ( parentChild->getType() == type )
				nodeIndex++;
			parentChild = parentChild->mNext;
		};
	}
	return nodeIndex;
}

Node* Node::overFind( const Vector2f& point ) {
	Node* pOver = NULL;

	if ( ( mNodeFlags & NODE_FLAG_OVER_FIND_ALLOWED ) && mEnabled && mVisible ) {
		updateWorldPolygon();

		if ( mWorldBounds.contains( point ) && mPoly.pointInside( point ) ) {
			Node* child = mChildLast;

			while ( NULL != child ) {
				Node* childOver = child->overFind( point );

				if ( NULL != childOver ) {
					pOver = childOver;

					break; // Search from top to bottom, so the first over will be the topmost
				}

				child = child->mPrev;
			}

			if ( NULL == pOver )
				pOver = this;
		}
	}

	return pOver;
}

void Node::detach() {
	if ( mParentNode ) {
		mParentNode->childRemove( this );
		assignParent( nullptr );
	}
}

void Node::forEachNode( std::function<void( Node* )> func ) {
	func( this );
	Node* node = mChild;
	while ( node ) {
		node->forEachNode( func );
		node = node->getNextNode();
	}
}

void Node::forEachChild( std::function<void( Node* )> func ) {
	Node* node = mChild;
	while ( node ) {
		func( node );
		node = node->getNextNode();
	}
}

void Node::onSceneChange() {
	auto* previousScene = mSceneNode;
	mSceneNode = findSceneNode();
	// A closed node is deleted by the scene it is in: its close leaves the scene it left, which
	// would otherwise delete it under its new owner, and joins the one it enters.
	if ( previousScene != mSceneNode && ( mNodeFlags & NODE_FLAG_CLOSE ) ) {
		if ( previousScene && previousScene != this ) {
			previousScene->forgetClose( this );
		}
		if ( mSceneNode && mSceneNode != this )
			mSceneNode->mCloseList.insert( this );
	}
	// The previous scene would keep calling scheduledUpdate() on the node, even after another
	// scene destroys it.
	// Its actions too, which the previous scene would keep running after another scene destroys
	// the node: they move with it.
	if ( previousScene && previousScene != mSceneNode && previousScene != this &&
		 previousScene->getActionManager() ) {
		previousScene->getActionManager()->moveActionsFromTarget(
			this, mSceneNode ? mSceneNode->getActionManager() : nullptr );
	}
	if ( previousScene != mSceneNode && ( mNodeFlags & NODE_FLAG_SCHEDULED_UPDATE ) ) {
		if ( previousScene )
			previousScene->unsubscribeScheduledUpdate( this );
		if ( mSceneNode )
			mSceneNode->subscribeScheduledUpdate( this );
	}
	if ( ( mRotationOriginPoint.mCustomFromDp || mScaleOriginPoint.mCustomFromDp ) && !isUINode() &&
		 previousScene && mSceneNode && previousScene != mSceneNode )
		rescaleLogicalOrigins( mSceneNode->getPixelDensity() / previousScene->getPixelDensity() );

	Node* child = mChild;

	while ( NULL != child ) {
		child->onSceneChange();
		child = child->mNext;
	}
}

bool Node::isMeOrParentTreeVisible() const {
	const Node* node = this;
	while ( NULL != node ) {
		if ( !node->isVisible() )
			return false;
		node = node->getParent();
	}
	return true;
}

bool Node::isMeOrParentTreeRotated() const {
	const Node* node = this;
	while ( NULL != node ) {
		if ( node->isRotated() )
			return true;
		node = node->getParent();
	}
	return false;
}

bool Node::isMeOrParentTreeScaled() const {
	const Node* node = this;
	while ( NULL != node ) {
		if ( node->isScaled() )
			return true;
		node = node->getParent();
	}
	return false;
}

bool Node::isMeOrParentTreeScaledOrRotated() const {
	const Node* node = this;
	while ( NULL != node ) {
		if ( node->mNodeFlags & ( NODE_FLAG_SCALED | NODE_FLAG_ROTATED ) )
			return true;
		node = node->getParent();
	}
	return false;
}

bool Node::isMeOrParentTreeScaledOrRotatedOrFrameBuffer() const {
	const Node* node = this;
	while ( NULL != node ) {
		if ( node->mNodeFlags & ( NODE_FLAG_SCALED | NODE_FLAG_ROTATED | NODE_FLAG_FRAME_BUFFER ) )
			return true;
		node = node->mParentNode;
	}
	return false;
}

const Polygon2f& Node::getWorldPolygon() {
	if ( mNodeFlags & NODE_FLAG_POLYGON_DIRTY )
		updateWorldPolygon();

	return mPoly;
}

const Rectf& Node::getWorldBounds() {
	if ( mNodeFlags & NODE_FLAG_POLYGON_DIRTY )
		updateWorldPolygon();

	return mWorldBounds;
}

void Node::updateWorldPolygon() {
	if ( !( mNodeFlags & NODE_FLAG_POLYGON_DIRTY ) )
		return;

	if ( mNodeFlags & NODE_FLAG_POSITION_DIRTY )
		updateScreenPos();

	mPoly = Polygon2f( Rectf( mScreenPos.x, mScreenPos.y, mScreenPos.x + mSize.getWidth(),
							  mScreenPos.y + mSize.getHeight() ) );

	mPoly.rotate( getRotation(), getRotationCenter() );
	mPoly.scale( getScale(), getScaleCenter() );

	Node* tParent = getParent();

	while ( tParent ) {
		mPoly.rotate( tParent->getRotation(), tParent->getRotationCenter() );
		mPoly.scale( tParent->getScale(), tParent->getScaleCenter() );

		tParent = tParent->getParent();
	};

	mWorldBounds = mPoly.getBounds();

	mNodeFlags &= ~NODE_FLAG_POLYGON_DIRTY;
}

void Node::updateCenter() {
	mCenter = Vector2f( mScreenPos.x + (Float)mSize.getWidth() * 0.5f,
						mScreenPos.y + (Float)mSize.getHeight() * 0.5f );
}

Uint32 Node::addEventListener( const Uint32& eventType, const EventCallback& callback ) {
	if ( !mEventConnectionState )
		mEventConnectionState = std::make_shared<EventConnectionState>();
	if ( eventType == Event::OnUpdateScreenPosition )
		invalidateParentSubtreeFit();
	return mEventConnectionState->add( eventType, callback );
}

Uint32 Node::on( const Uint32& eventType, const EventCallback& callback ) {
	return addEventListener( eventType, callback );
}

EventConnection Node::connect( const Uint32& eventType, EventCallback callback ) {
	if ( !mEventConnectionState )
		mEventConnectionState = std::make_shared<EventConnectionState>();
	if ( eventType == Event::OnUpdateScreenPosition )
		invalidateParentSubtreeFit();
	auto callbackId = mEventConnectionState->add( eventType, std::move( callback ) );
	return EventConnection( mEventConnectionState, eventType, callbackId );
}

Uint32 Node::onClick( const std::function<void( const MouseEvent* )>& callback,
					  const MouseButton& button ) {
	return on( Event::MouseClick, [callback, button]( const Event* event ) {
		if ( event->asMouseEvent()->getFlags() & ( EE_BUTTON_MASK( button ) ) ) {
			callback( event->asMouseEvent() );
		}
	} );
}

Uint32 Node::onDoubleClick( const std::function<void( const MouseEvent* )>& callback,
							const MouseButton& button ) {
	return on( Event::MouseDoubleClick, [callback, button]( const Event* event ) {
		if ( event->asMouseEvent()->getFlags() & ( EE_BUTTON_MASK( button ) ) ) {
			callback( event->asMouseEvent() );
		}
	} );
}

bool Node::hasEventsOfType( const Uint32& eventType ) const {
	if ( !mEventConnectionState )
		return false;
	return mEventConnectionState->hasListeners( eventType );
}

bool Node::hasEventListener( Uint32 eventType, Uint32 callbackId ) const {
	return mEventConnectionState && mEventConnectionState->contains( eventType, callbackId );
}

void Node::removeEventsOfType( const Uint32& eventType ) {
	if ( mEventConnectionState )
		mEventConnectionState->removeAll( eventType );
}

void Node::removeEventListener( const Uint32& callbackId ) {
	if ( mEventConnectionState )
		mEventConnectionState->remove( callbackId );
}

void Node::removeEventListener( const std::vector<Uint32>& callbacksIds ) {
	if ( !mEventConnectionState )
		return;
	for ( auto& cbId : callbacksIds )
		mEventConnectionState->remove( cbId );
}

void Node::clearEventListener() {
	if ( mEventConnectionState )
		mEventConnectionState->clear();
}

bool Node::sendEvent( const Event* event ) {
	if ( !mEventConnectionState )
		return false;
	auto* listeners = mEventConnectionState->listeners( event->getType() );
	if ( nullptr == listeners )
		return false;
	// Listeners of a node in a live scene expect the main thread.
	if ( NULL != mSceneNode && !Window::Engine::isMainThread() )
		Window::Private::IdleDiagnostics::reportOffThreadEvent( typeid( *this ), mId,
																event->getType() );
	// The listeners run in place; the scope defers the changes they make to the registry (see
	// EventConnectionState), so none of them is copied and the dispatch does not allocate. A
	// listener may delete this node (UIMarkdownView supports it for OnDocumentChanged): keep the
	// registry alive until the dispatch ends.
	std::shared_ptr<EventConnectionState> state( mEventConnectionState );
	EventConnectionState::DispatchScope scope( *state );
	bool invoked = false;
	for ( auto& listener : *listeners ) {
		if ( listener.removed )
			continue;
		invoked = true;
		const_cast<Event*>( event )->mCallbackId = listener.id;
		listener.callback( event );
	}
	return invoked;
}

void Node::onParentChange() {
	invalidateDraw();
}

void Node::onParentTreeChange() {
	if ( isSceneNode() )
		return;
	Node* child = mChild;
	while ( child ) {
		child->onParentTreeChange();
		child = child->mNext;
	}
}

Uint32 Node::getParentTreeContext() const {
	if ( isSceneNode() )
		return 0;
	const Node* node = mParentNode;
	while ( node && !node->isSceneNode() ) {
		if ( node->mNodeFlags & NODE_FLAG_PROVIDES_PARENT_TREE_CONTEXT )
			return node->getParentTreeContext();
		node = node->mParentNode;
	}
	return 0;
}

void Node::updateScreenPos() {
	if ( !( mNodeFlags & NODE_FLAG_POSITION_DIRTY ) )
		return;

	// Keep the dirty-tree invariant intact when a descendant is queried before its ancestors are
	// drawn. Once this node becomes position-clean, every ancestor must also be position-clean;
	// otherwise a later ancestor move can early-out in setDirty() without reaching this node.
	if ( mParentNode && ( mParentNode->mNodeFlags & NODE_FLAG_POSITION_DIRTY ) )
		mParentNode->updateScreenPos();

	Vector2f Pos( mPosition );

	nodeToWorldTranslation( Pos );

	mScreenPos = Pos;

	updateCenter();

	mNodeFlags &= ~NODE_FLAG_POSITION_DIRTY;

	sendCommonEvent( Event::OnUpdateScreenPosition );
}

void Node::writeNodeFlag( const Uint32& Flag, const Uint32& Val ) {
	BitOp::setBitFlagValue( &mNodeFlags, Flag, Val );
}

void Node::onParentSizeChange( const Vector2f& ) {
	sendCommonEvent( Event::OnParentSizeChange );
	invalidateDraw();
}

void Node::onChildCountChange( Node* child, const bool& removed ) {
	ChildCountChangedEvent event( this, Event::OnChildCountChanged, child, removed );
	sendEvent( &event );
	invalidateDraw();
}

void Node::worldToNode( Vector2i& pos ) const {
	Vector2f toPos( convertToNodeSpace( Vector2f( pos.x, pos.y ) ) );
	pos = Vector2i( toPos.x, toPos.y );
}

void Node::nodeToWorld( Vector2i& pos ) const {
	Vector2f toPos( convertToWorldSpace( Vector2f( pos.x, pos.y ) ) );
	pos = Vector2i( toPos.x, toPos.y );
}

void Node::worldToNode( Vector2f& pos ) const {
	Vector2f toPos( convertToNodeSpace( pos ) );
	pos = Vector2f( toPos.x, toPos.y );
}

void Node::nodeToWorld( Vector2f& pos ) const {
	Vector2f toPos( convertToWorldSpace( Vector2f( pos.x, pos.y ) ) );
	pos = Vector2f( toPos.x, toPos.y );
}

void Node::setReverseDraw( bool reverseDraw ) {
	if ( reverseDraw == ( 0 != ( mNodeFlags & NODE_FLAG_REVERSE_DRAW ) ) )
		return;
	writeNodeFlag( NODE_FLAG_REVERSE_DRAW, reverseDraw ? 1 : 0 );
	invalidateDraw();
}

void Node::invalidateDraw() {
	if ( !Window::Engine::isMainThread() ) {
		// Any thread: the next scene update applies it on the main thread (the request wakes a
		// sleeping loop). Repeated requests before then are one. No node state is read here: the
		// main thread changes the node's invalidator as it moves between scenes. A node in no
		// scene (UI built on a worker) is ignored when the request is applied.
		Private::OffThreadDrawInvalidations::request( this );
		return;
	}
	if ( NULL != mNodeDrawInvalidator )
		mNodeDrawInvalidator->invalidate( this );
}

SceneNode* Node::findSceneNode() {
	Node* node = mParentNode;
	while ( node != NULL ) {
		if ( node->isSceneNode() )
			return static_cast<SceneNode*>( node );
		node = node->getParent();
	}
	return isSceneNode() ? reinterpret_cast<SceneNode*>( this ) : NULL;
}

EventDispatcher* Node::getEventDispatcher() const {
	return NULL != mSceneNode ? mSceneNode->getEventDispatcher() : NULL;
}

void Node::updateOriginPoint() {
	switch ( mRotationOriginPoint.OriginType ) {
		case OriginPoint::OriginCenter:
			mRotationOriginPoint.x = mSize.x * 0.5f;
			mRotationOriginPoint.y = mSize.y * 0.5f;
			break;
		case OriginPoint::OriginTopLeft:
			mRotationOriginPoint.x = mRotationOriginPoint.y = 0;
			break;
		default: {
		}
	}

	switch ( mScaleOriginPoint.OriginType ) {
		case OriginPoint::OriginCenter:
			mScaleOriginPoint.x = mSize.x * 0.5f;
			mScaleOriginPoint.y = mSize.y * 0.5f;
			break;
		case OriginPoint::OriginTopLeft:
			mScaleOriginPoint.x = mScaleOriginPoint.y = 0;
			break;
		default: {
		}
	}

	eeASSERT( !std::isnan( mScaleOriginPoint.x ) && !std::isnan( mScaleOriginPoint.y ) );

	setDirty();
}

void Node::setDirty() {
	if ( ( mNodeFlags & NODE_FLAG_POSITION_DIRTY ) && ( mNodeFlags & NODE_FLAG_POLYGON_DIRTY ) )
		return;

	mNodeFlags |= NODE_FLAG_POSITION_DIRTY | NODE_FLAG_POLYGON_DIRTY;

	setChildrenDirty();
}

void Node::setChildrenDirty() {
	Node* ChildLoop = mChild;

	while ( NULL != ChildLoop ) {
		ChildLoop->setDirty();

		ChildLoop = ChildLoop->mNext;
	}
}

void Node::onAngleChange() {
	sendCommonEvent( Event::OnAngleChange );
	invalidateDraw();
}

void Node::onScaleChange() {
	sendCommonEvent( Event::OnScaleChange );
	invalidateDraw();
}

void Node::onAlphaChange() {
	sendCommonEvent( Event::OnAlphaChange );
	invalidateDraw();
}

Color Node::getColor( const Color& Col ) {
	return Color( Col.r, Col.g, Col.b, static_cast<Uint8>( (Float)Col.a * ( mAlpha / 255.f ) ) );
}

const OriginPoint& Node::getRotationOriginPoint() const {
	return mRotationOriginPoint;
}

void Node::applyRotationOrigin() {
	const Vector2f origin( getRotationOriginPoint().x, getRotationOriginPoint().y );
	if ( origin != getRotationOrigin() ) {
		Transformable::setRotationOrigin( origin.x, origin.y );
		setDirty();
		invalidateDraw();
	}
}

void Node::applyScaleOrigin() {
	// In node coordinates, as Transformable applies it. getScaleCenter() is in screen coordinates.
	const Vector2f origin( getScaleOriginPoint().x, getScaleOriginPoint().y );
	if ( origin != getScaleOrigin() ) {
		Transformable::setScaleOrigin( origin.x, origin.y );
		setDirty();
		invalidateDraw();
	}
}

void Node::rescaleLogicalOrigins( Float ratio ) {
	if ( ratio == 1.f )
		return;
	if ( mRotationOriginPoint.OriginType == OriginPoint::OriginCustom &&
		 mRotationOriginPoint.mCustomFromDp ) {
		mRotationOriginPoint *= ratio;
		applyRotationOrigin();
	}
	if ( mScaleOriginPoint.OriginType == OriginPoint::OriginCustom &&
		 mScaleOriginPoint.mCustomFromDp ) {
		mScaleOriginPoint *= ratio;
		applyScaleOrigin();
	}
}

void Node::setRotationOriginPointPixels( const OriginPoint& center ) {
	mRotationOriginPoint = center;
	mRotationOriginPoint.mCustomFromDp = false;
	updateOriginPoint();
	applyRotationOrigin();
}

void Node::setRotationOriginPoint( const OriginPoint& center ) {
	mRotationOriginPoint = PixelDensity::dpToPx( center );
	mRotationOriginPoint.mCustomFromDp = center.OriginType == OriginPoint::OriginCustom;
	updateOriginPoint();
	applyRotationOrigin();
}

void Node::setRotationOriginPointX( const std::string& xEq ) {
	mRotationOriginPoint.setXEq( xEq );
	updateOriginPoint();
	applyRotationOrigin();
}

void Node::setRotationOriginPointY( const std::string& yEq ) {
	mRotationOriginPoint.setYEq( yEq );
	updateOriginPoint();
	applyRotationOrigin();
}

Vector2f Node::getRotationCenter() const {
	switch ( mRotationOriginPoint.OriginType ) {
		case OriginPoint::OriginCenter:
			return mCenter;
		case OriginPoint::OriginTopLeft:
			return mScreenPos;
		case OriginPoint::OriginCustom:
		default:
			return mScreenPos + mRotationOriginPoint;
	}
}

void Node::setRotation( float angle ) {
	updateOriginPoint();

	// The origin counts as a change too: a resize only updates the origin point, so this is what
	// applies it. The angle is compared as Transformable will store it.
	const Vector2f origin( getRotationOriginPoint().x, getRotationOriginPoint().y );
	if ( static_cast<float>( std::fmod( angle, 360.f ) ) == getRotation() &&
		 origin == getRotationOrigin() )
		return;

	Transformable::setRotation( angle );
	Transformable::setRotationOrigin( origin.x, origin.y );

	if ( getRotation() != 0.f ) {
		mNodeFlags |= NODE_FLAG_ROTATED;
	} else {
		if ( mNodeFlags & NODE_FLAG_ROTATED )
			mNodeFlags &= ~NODE_FLAG_ROTATED;
	}
	invalidateParentSubtreeFit();

	setDirty();

	onAngleChange();
}

void Node::setRotation( const Float& angle, const OriginPoint& center ) {
	mRotationOriginPoint = PixelDensity::dpToPx( center );
	mRotationOriginPoint.mCustomFromDp = center.OriginType == OriginPoint::OriginCustom;
	updateOriginPoint();
	setRotation( angle );
}

void Node::setScale( const Vector2f& scale ) {
	eeASSERT( !std::isnan( scale.x ) && !std::isnan( scale.y ) );
	updateOriginPoint();

	// Like setRotation(): the origin counts as a change too.
	const Vector2f origin( getScaleOriginPoint().x, getScaleOriginPoint().y );
	if ( scale == getScale() && origin == getScaleOrigin() )
		return;

	Transformable::setScale( scale.x, scale.y );
	Transformable::setScaleOrigin( origin.x, origin.y );

	if ( getScale() != 1.f ) {
		mNodeFlags |= NODE_FLAG_SCALED;
	} else {
		if ( mNodeFlags & NODE_FLAG_SCALED )
			mNodeFlags &= ~NODE_FLAG_SCALED;
	}
	invalidateParentSubtreeFit();

	setDirty();

	onScaleChange();
}

const OriginPoint& Node::getScaleOriginPoint() const {
	return mScaleOriginPoint;
}

void Node::setScaleOriginPointPixels( const OriginPoint& center ) {
	mScaleOriginPoint = center;
	mScaleOriginPoint.mCustomFromDp = false;
	updateOriginPoint();
	applyScaleOrigin();
}

void Node::setScaleOriginPoint( const OriginPoint& center ) {
	mScaleOriginPoint = PixelDensity::dpToPx( center );
	mScaleOriginPoint.mCustomFromDp = center.OriginType == OriginPoint::OriginCustom;
	updateOriginPoint();
	applyScaleOrigin();
}

void Node::setScaleOriginPointX( const std::string& xEq ) {
	mScaleOriginPoint.setXEq( xEq );
	updateOriginPoint();
	applyScaleOrigin();
}

void Node::setScaleOriginPointY( const std::string& yEq ) {
	mScaleOriginPoint.setYEq( yEq );
	updateOriginPoint();
	applyScaleOrigin();
}

Vector2f Node::getScaleCenter() const {
	switch ( mScaleOriginPoint.OriginType ) {
		case OriginPoint::OriginCenter:
			return mCenter;
		case OriginPoint::OriginTopLeft:
			return mScreenPos;
		case OriginPoint::OriginCustom:
		default:
			return mScreenPos + mScaleOriginPoint;
	}
}

void Node::setScale( const Vector2f& scale, const OriginPoint& center ) {
	mScaleOriginPoint = PixelDensity::dpToPx( center );
	mScaleOriginPoint.mCustomFromDp = center.OriginType == OriginPoint::OriginCustom;
	setScale( Vector2f( scale.x, scale.y ) );
}

void Node::setScale( const Float& scale, const OriginPoint& center ) {
	setScale( Vector2f( scale, scale ), center );
}

void Node::setScale( const Float& scale ) {
	setScale( Vector2f( scale, scale ) );
}

const Float& Node::getAlpha() const {
	return mAlpha;
}

void Node::setAlpha( const Float& alpha ) {
	if ( mAlpha != alpha ) {
		mAlpha = alpha;
		invalidateDraw();
		onAlphaChange();
	}
}

void Node::setChildrenAlpha( const Float& alpha ) {
	Node* child = mChild;
	while ( NULL != child ) {
		child->setAlpha( alpha );
		child->setChildrenAlpha( alpha );
		child = child->getNextNode();
	}
}

ActionManager* Node::getActionManager() const {
	return mSceneNode->getActionManager();
}

Node* Node::runAction( Action* action ) {
	if ( NULL != action ) {
		action->setTarget( this );

		action->start();

		getActionManager()->addAction( action );
	}

	return this;
}

bool Node::removeAction( Action* action ) {
	return getActionManager()->removeAction( action );
}

bool Node::removeActions( const std::vector<Action*>& actions ) {
	return getActionManager()->removeActions( actions );
}

bool Node::removeActionsByTag( const Action::UniqueID& tag ) {
	return getActionManager()->removeActionsByTagFromTarget( this, tag );
}

std::vector<Action*> Node::getActions() {
	return getActionManager()->getActionsFromTarget( this );
}

std::vector<Action*> Node::getActionsByTag( const Action::UniqueID& tag ) {
	return getActionManager()->getActionsByTagFromTarget( this, tag );
}

void Node::getActionsByTag( const Action::UniqueID& tag, SmallVector<Action*, 4>& actions ) {
	getActionManager()->getActionsByTagFromTarget( this, tag, actions );
}

void Node::clearActions() {
	getActionManager()->removeAllActionsFromTarget( this );
}

void Node::runOnMainThread( Actions::Runnable::RunnableFunc runnable, const Time& delay,
							const Action::UniqueID& uniqueIdentifier ) {
	Action* action = Actions::Runnable::New( std::move( runnable ), delay );
	action->setTag( uniqueIdentifier );
	runAction( action );
}

bool Node::ensureMainThread( Actions::Runnable::RunnableFunc runnable,
							 const Action::UniqueID& uniqueIdentifier ) {
	if ( Engine::isMainThread() ) {
		runnable();
		return true;
	} else {
		Action* action = Actions::Runnable::New( std::move( runnable ) );
		action->setTag( uniqueIdentifier );
		runAction( action );
	}
	return false;
}

void Node::setTimeout( Actions::Runnable::RunnableFunc runnable, const Time& delay,
					   const Action::UniqueID& uniqueIdentifier ) {
	Action* action = Actions::Runnable::New( std::move( runnable ), delay );
	action->setTag( uniqueIdentifier );
	runAction( action );
}

void Node::debounce( Actions::Runnable::RunnableFunc runnable, const Time& delay,
					 const Action::UniqueID& uniqueIdentifier ) {
	Action* prevAction =
		getActionManager()->getActionByTagFromTarget( this, uniqueIdentifier, true );
	if ( prevAction ) {
		auto* action = static_cast<Actions::Runnable*>( prevAction );
		action->setCallback( std::move( runnable ) );
		action->restart();
	} else {
		setTimeout( std::move( runnable ), delay, uniqueIdentifier );
	}
}

void Node::setInterval( Actions::Runnable::RunnableFunc runnable, const Time& interval,
						const Action::UniqueID& uniqueIdentifier ) {
	Action* action = Actions::Runnable::New( std::move( runnable ), interval, true );
	action->setTag( uniqueIdentifier );
	runAction( action );
}

Transform Node::getLocalTransform() const {
	return getTransform();
}

Transform Node::getGlobalTransform() const {
	return NULL != mParentNode ? mParentNode->getGlobalTransform() * getTransform()
							   : getTransform();
}

Transform Node::getNodeToWorldTransform() const {
	return getGlobalTransform();
}

Transform Node::getWorldToNodeTransform() const {
	return getNodeToWorldTransform().getInverse();
}

Vector2f Node::convertToNodeSpace( const Vector2f& worldPoint ) const {
	return getWorldToNodeTransform().transformPoint( worldPoint.x, worldPoint.y );
}

Vector2f Node::convertToWorldSpace( const Vector2f& nodePoint ) const {
	return getNodeToWorldTransform().transformPoint( nodePoint.x, nodePoint.y );
}

void Node::setScale( float factorX, float factorY ) {
	setScale( Vector2f( factorX, factorY ) );
}

void Node::setScaleOrigin( float x, float y ) {
	setScaleOriginPoint( OriginPoint( x, y ) );
}

void Node::setRotationOrigin( float x, float y ) {
	setRotationOriginPoint( OriginPoint( x, y ) );
}

Uint32 Node::onFocus( NodeFocusReason reason ) {
	mNodeFlags |= NODE_FLAG_HAS_FOCUS;

	FocusEvent event( this, Event::OnFocus, reason );
	sendEvent( &event );

	invalidateDraw();

	return 1;
}

Uint32 Node::onFocusLoss() {
	mNodeFlags &= ~NODE_FLAG_HAS_FOCUS;

	sendCommonEvent( Event::OnFocusLoss );

	invalidateDraw();

	return 1;
}

bool Node::hasFocusWithin() const {
	return hasFocus() || inParentTreeOf( getEventDispatcher()->getFocusNode() );
}

Node* Node::setFocus( NodeFocusReason ) {
	return this;
}

Node* Node::getFirstWidget() const {
	Node* child = mChild;
	while ( NULL != child ) {
		if ( child->isWidget() ) {
			return child;
		}
		child = child->getNextNode();
	}
	return NULL;
}

Node* Node::getParentWidget() const {
	Node* parentNode = mParentNode;

	while ( NULL != parentNode ) {
		if ( parentNode->isWidget() ) {
			return parentNode;
		}

		parentNode = parentNode->getParent();
	}

	return NULL;
}

void Node::sendParentSizeChange( const Vector2f& sizeChange ) {
	if ( reportSizeChangeToChildren() ) {
		Node* child = mChild;

		while ( NULL != child ) {
			child->onParentSizeChange( sizeChange );
			child = child->getNextNode();
		}
	}
}

bool Node::reportSizeChangeToChildren() const {
	return 0 != ( mNodeFlags & NODE_FLAG_REPORT_SIZE_CHANGE_TO_CHILDREN );
}

void Node::enableReportSizeChangeToChildren() {
	writeNodeFlag( NODE_FLAG_REPORT_SIZE_CHANGE_TO_CHILDREN, 1 );
}

void Node::disableReportSizeChangeToChildren() {
	writeNodeFlag( NODE_FLAG_REPORT_SIZE_CHANGE_TO_CHILDREN, 0 );
}

Node* Node::centerHorizontal() {
	Node* node = getParent();
	if ( NULL != node ) {
		setPosition( eefloor( ( node->getSize().getWidth() - getSize().getWidth() ) * 0.5f ),
					 getPosition().y );
	}
	return this;
}

Node* Node::centerVertical() {
	Node* node = getParent();
	if ( NULL != node ) {
		setPosition( getPosition().x,
					 eefloor( node->getSize().getHeight() - getSize().getHeight() ) * 0.5f );
	}
	return this;
}

Node* Node::center() {
	Node* node = getParent();
	if ( NULL != node ) {
		setPosition( eefloor( ( node->getSize().getWidth() - getSize().getWidth() ) * 0.5f ),
					 eefloor( node->getSize().getHeight() - getSize().getHeight() ) * 0.5f );
	}
	return this;
}

Node* Node::clipEnable() {
	writeNodeFlag( NODE_FLAG_CLIP_ENABLE, 1 );
	invalidateParentSubtreeFit();
	return this;
}

Node* Node::clipDisable() {
	writeNodeFlag( NODE_FLAG_CLIP_ENABLE, 0 );
	invalidateParentSubtreeFit();
	return this;
}

void Node::clipSmartEnable( const Int32& x, const Int32& y, const Uint32& Width,
							const Uint32& Height, bool needsClipPlanes ) {
	if ( needsClipPlanes ) {
		GLi->getClippingMask()->clipPlaneEnable( x, y, Width, Height );
	} else {
		GLi->getClippingMask()->clipEnable( x, y, Width, Height );
	}
}

void Node::clipSmartDisable( bool needsClipPlanes ) {
	if ( needsClipPlanes ) {
		GLi->getClippingMask()->clipPlaneDisable();
	} else {
		GLi->getClippingMask()->clipDisable();
	}
}

void Node::clipSmartEnable( const Int32& x, const Int32& y, const Uint32& Width,
							const Uint32& Height ) {
	clipSmartEnable( x, y, Width, Height, isMeOrParentTreeScaledOrRotatedOrFrameBuffer() );
}

void Node::clipSmartDisable() {
	clipSmartDisable( isMeOrParentTreeScaledOrRotatedOrFrameBuffer() );
}

Node* Node::getDrawInvalidator() {
	Node* node = mParentNode;
	while ( node != NULL ) {
		if ( node->isDrawInvalidator() )
			return node;
		node = node->getParent();
	}
	return isDrawInvalidator() ? this : NULL;
}

bool Node::isDrawInvalidator() const {
	return false;
}

void Node::invalidate( Node* ) {
	if ( mVisible && mAlpha != 0.f ) {
		writeNodeFlag( NODE_FLAG_VIEW_DIRTY, 1 );
	}
}

bool Node::invalidated() const {
	return 0 != ( mNodeFlags & NODE_FLAG_VIEW_DIRTY );
}

}} // namespace EE::Scene
