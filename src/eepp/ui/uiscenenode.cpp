#include "../window/windowinitialization.hpp"
#include "accessibility/accessibilitybackend.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <eepp/core/small_vector.hpp>
#include <eepp/core/string.hpp>
#include <eepp/graphics/fontservice.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/systemfontresolver.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/network/cookiemanager.hpp>
#include <eepp/network/http.hpp>
#include <eepp/network/uri.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/base64.hpp>
#include <eepp/system/color.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/functionstring.hpp>
#include <eepp/system/packfileindex.hpp>
#include <eepp/system/packregistry.hpp>
#include <eepp/system/regex.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/accessibility/accessibilitymanager.hpp>
#include <eepp/ui/colorschemepreferences.hpp>
#include <eepp/ui/css/mediaquery.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/uieventdispatcher.hpp>
#include <eepp/ui/uiiconthememanager.hpp>
#include <eepp/ui/uilayout.hpp>
#include <eepp/ui/uiroot.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uitheme.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uitooltip.hpp>
#include <eepp/ui/uitouchdraggablewidget.hpp>
#include <eepp/ui/uiwebview.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/ui/webresourcecache.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/platformhelper.hpp>
#include <eepp/window/window.hpp>
#include <mutex>

#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

using namespace EE::Graphics;
using namespace EE::Network;
using namespace EE::Scene;

namespace EE { namespace UI {

namespace {

struct PendingAsyncResourceMainThread {
	std::shared_ptr<UISceneNode::AsyncResourceLoadState> resourceState;
	Uint64 generation{ 0 };
	UISceneNode::AsyncResourceMainThreadFunc func;
	Time delay{ Time::Zero };
	Clock clock;
};

enum class AsyncResourceMainThreadQueueState : Uint8 { Closed, Open, Closing };

std::mutex sAsyncResourceMainThreadMutex;
using AsyncResourceMainThreadQueue = SmallVector<PendingAsyncResourceMainThread, 4>;
AsyncResourceMainThreadQueue sAsyncResourceMainThreadQueue;
std::atomic<AsyncResourceMainThreadQueueState> sAsyncResourceMainThreadQueueState{
	AsyncResourceMainThreadQueueState::Closed };
// Only a hint for the lock-free idle path: the queue itself remains mutex-protected. Every
// write is under that mutex, so draining cannot clear a concurrent producer's pending work.
std::atomic<bool> sAsyncResourceMainThreadPending{};

void drainAsyncResourceMainThreadQueue() {
	if ( !sAsyncResourceMainThreadPending.load( std::memory_order_acquire ) )
		return;

	AsyncResourceMainThreadQueue pending;
	{
		std::lock_guard<std::mutex> lock( sAsyncResourceMainThreadMutex );
		if ( sAsyncResourceMainThreadQueueState.load( std::memory_order_relaxed ) !=
			 AsyncResourceMainThreadQueueState::Open )
			return;
		pending.swap( sAsyncResourceMainThreadQueue );
		sAsyncResourceMainThreadPending.store( false, std::memory_order_relaxed );
	}

	AsyncResourceMainThreadQueue delayed;
	for ( auto& item : pending ) {
		if ( !UISceneNode::isAsyncResourceLoadCurrent( item.resourceState, item.generation ) )
			continue;

		if ( item.delay > Time::Zero && item.clock.getElapsedTime() < item.delay ) {
			delayed.emplace_back( std::move( item ) );
			continue;
		}

		UISceneNode* owner = item.resourceState->owner.load( std::memory_order_acquire );
		if ( owner && item.func ) {
			auto context = owner->makeCurrent();
			item.func( owner );
		}
	}

	if ( !delayed.empty() ) {
		std::lock_guard<std::mutex> lock( sAsyncResourceMainThreadMutex );
		if ( sAsyncResourceMainThreadQueueState.load( std::memory_order_relaxed ) !=
			 AsyncResourceMainThreadQueueState::Closed ) {
			for ( auto& item : delayed )
				sAsyncResourceMainThreadQueue.emplace_back( std::move( item ) );
			sAsyncResourceMainThreadPending.store( true, std::memory_order_release );
		}
	}
}

std::optional<Time> asyncResourceMainThreadNextTime() {
	if ( !sAsyncResourceMainThreadPending.load( std::memory_order_acquire ) )
		return std::nullopt;
	std::lock_guard<std::mutex> lock( sAsyncResourceMainThreadMutex );
	std::optional<Time> next;
	for ( const auto& item : sAsyncResourceMainThreadQueue ) {
		const Time elapsed = item.clock.getElapsedTime();
		const Time due = elapsed >= item.delay ? UpdateSchedule::dueNow() : item.delay - elapsed;
		if ( !next || due < *next )
			next = due;
	}
	return next;
}

} // namespace

static void refreshWebViewDocumentLayoutAfterStyleChange( UIWidget* root ) {
	if ( !root )
		return;

	// A stylesheet combine is a document-level style mutation: inherited font metrics,
	// table sizing, percentage constraints, and root/body dimensions can all change after the
	// first HTML layout pass. UIWebView already performs this html/body reset when the viewport
	// size changes; deferred CSS needs the same document-boundary invalidation even if the
	// viewport did not move. Keeping it scoped to WebView documents avoids reopening the generic
	// RichText parent-recompute storm, while the final html dirty mark gives the normal layout
	// queue one coalesced pass from the document root.
	Node* parent = root;
	while ( parent ) {
		if ( parent->isType( UI_TYPE_WEBVIEW ) ) {
			parent->asType<UIWebView>()->invalidateDocumentLayout(
				LayoutInvalidation::Document |
				toLayoutInvalidationFlags( LayoutInvalidationReason::Style ) );
			break;
		}
		parent = parent->getParent();
	}

	auto webViews = root->findAllByType( UI_TYPE_WEBVIEW );
	for ( auto webViewNode : webViews ) {
		auto* webView = webViewNode->asType<UIWebView>();
		webView->invalidateDocumentLayout(
			LayoutInvalidation::Document |
			toLayoutInvalidationFlags( LayoutInvalidationReason::Style ) );
	}

	auto htmls = root->findAllByType( UI_TYPE_HTML_HTML );
	for ( auto html : htmls ) {
		if ( html->isLayout() )
			html->asType<UILayout>()->setLayoutDirty( LayoutInvalidation::Document );
	}
}

UISceneNode* UISceneNode::New( EE::Window::Window* window, bool importDefaultResources,
							   std::shared_ptr<ThreadPool> threadPool ) {
	if ( !window )
		window = Engine::instance()->getCurrentWindow();
	// Theme managers resolve their default metrics in the initializer list, before the scene
	// constructor can enter makeCurrent(). Use the target window even inside another scene.
	auto densityContext = PixelDensity::makeCurrent( window ? window->getPixelDensity()
															: PixelDensity::getPixelDensity() );
	return eeNew( UISceneNode, ( window, importDefaultResources, std::move( threadPool ) ) );
}

const Float& UISceneNode::getPixelDensity() const {
	return mPixelDensity;
}

bool UISceneNode::hasPixelDensityOverride() const {
	return mPixelDensityOverride > 0.f;
}

UISceneNode* UISceneNode::setPixelDensity( Float density ) {
	mPixelDensityOverride = std::isfinite( density ) && density > 0.f ? density : 0.f;
	refreshPixelDensity();
	return this;
}

UISceneNode* UISceneNode::clearPixelDensityOverride() {
	return setPixelDensity( 0.f );
}

void UISceneNode::refreshPixelDensity() {
	if ( mDensityTransition || mApplyingDensityRebinds )
		return;
	if ( unlikely( !mPendingDensityRebinds.empty() ) )
		applyPendingDensityRebinds();
	const Float density = mPixelDensityOverride > 0.f ? mPixelDensityOverride
						  : mHostUISceneNode		  ? mHostUISceneNode->getPixelDensity()
													  : mWindow->getPixelDensity();
	const bool densityChanged = density != mPixelDensity;
	const bool displayChanged = mWindow->getDisplayMetricsVersion() != mWindowDisplayMetricsVersion;
	const bool resized = mHostUISceneNode && mFollowParentSize && mParentNode &&
						 mSize != mParentNode->getPixelsSize();
	if ( ( !densityChanged && !displayChanged && !resized ) || mRefreshingChildScenes )
		return;
	if ( densityChanged ) {
		onPixelDensityChange( mPixelDensity, density );
		return;
	}

	auto context = makeCurrent();
	if ( displayChanged )
		refreshDisplayDPI();
	if ( resized )
		resizeToParent();
	else
		onMediaChanged();
	refreshChildSceneMetrics();
}

void UISceneNode::refreshDisplayDPI() {
	mWindowDisplayMetricsVersion = mWindow->getDisplayMetricsVersion();
	if ( auto* display = Engine::instance()->getDisplayManager()->getDisplayIndex(
			 mWindow->getCurrentDisplayIndex() ) )
		mDPI = display->getDPI();
}

void UISceneNode::refreshChildSceneMetrics() {
	if ( mChildUISceneNodes.empty() )
		return;
	SmallVector<UISceneNode*, 4> children( mChildUISceneNodes.begin(), mChildUISceneNodes.end() );
	ScopedOp reset( nullptr, [this] { mRefreshingChildScenes = nullptr; } );
	mRefreshingChildScenes = &children;
	for ( auto* child : children ) {
		if ( child )
			child->refreshPixelDensity();
	}
}

struct UISceneNode::DensityTransitionState {
	struct Restore {
		// The snapshot slot stays in place through reflow and is cleared on deletion or rebinding.
		UINode* const* widget;
		UIDensityReflow::RestoreCallback callback;
	};
	SmallVector<UINode*, 64> densityNodes;
	// The levels of the repair after the layout pass: a node deleted meanwhile is cleared here.
	SmallVector<UINode*, 64> repairLevel;
	SmallVector<UINode*, 64> repairNext;
	SmallVector<Restore, 8> restores;
	size_t densityNodesStarted{ 0 };
	Float previousDensity;
};

bool UIDensityReflow::isWidgetCurrent() const {
	return mScene && mWidget && mWidget->getUISceneNode() == mScene && !mWidget->isClosing();
}

void UIDensityReflow::queueRestore( RestoreCallback callback ) {
	if ( callback && isWidgetCurrent() )
		mScene->mDensityTransition->restores.push_back( { &mWidget, std::move( callback ) } );
}

bool UISceneNode::isDensityTransitionNode( const UINode* node ) const {
	return mDensityTransition && std::find( mDensityTransition->densityNodes.begin(),
											mDensityTransition->densityNodes.end(),
											node ) != mDensityTransition->densityNodes.end();
}

Float UISceneNode::removeDensityTransitionNode( UINode* node ) {
	if ( !mDensityTransition )
		return mPixelDensity;
	Float density = mPixelDensity;
	for ( auto* level : { &mDensityTransition->repairLevel, &mDensityTransition->repairNext } )
		std::replace( level->begin(), level->end(), node, static_cast<UINode*>( nullptr ) );
	auto& nodes = mDensityTransition->densityNodes;
	for ( size_t i = 0; i < nodes.size(); ++i ) {
		if ( nodes[i] == node ) {
			nodes[i] = nullptr;
			if ( i >= mDensityTransition->densityNodesStarted )
				density = mDensityTransition->previousDensity;
			break;
		}
	}
	return density;
}

Float UISceneNode::cancelDensityRebind( UINode* node ) {
	for ( auto& rebind : mPendingDensityRebinds ) {
		if ( rebind.node == node ) {
			rebind.node = nullptr;
			return rebind.previousDensity;
		}
	}
	return 0.f;
}

void UISceneNode::applyPendingDensityRebinds() {
	if ( mPendingDensityRebinds.empty() || mApplyingDensityRebinds || mDensityTransition )
		return;
	BoolScopedOp applying( mApplyingDensityRebinds, true );
	auto context = makeCurrent();
	const size_t count = mPendingDensityRebinds.size();
	// Scene rebinding walks descendants before their parents. Repair geometry in the opposite
	// order so children resolve anchors against the destination parent's repaired bounds.
	for ( auto& rebind : mPendingDensityRebinds ) {
		if ( rebind.node ) {
			for ( auto* parent = rebind.node->getParent(); parent && parent != this;
				  parent = parent->getParent() )
				++rebind.depth;
		}
	}
	std::sort( mPendingDensityRebinds.begin(), mPendingDensityRebinds.end(),
			   []( const DensityRebind& a, const DensityRebind& b ) { return a.depth < b.depth; } );
	for ( size_t i = 0; i < count; ++i ) {
		const auto [node, previousDensity, depth] = mPendingDensityRebinds[i];
		if ( !node || node->isClosing() )
			continue;
		mPendingDensityRebinds[i].previousDensity = mPixelDensity;
		node->onPixelDensityChange( previousDensity, mPixelDensity );
		if ( mPendingDensityRebinds[i].node && node->isLayout() )
			node->asType<UILayout>()->setLayoutDirty( LayoutInvalidation::Document );
	}
	for ( size_t i = 0; i < count; ++i ) {
		auto* node = mPendingDensityRebinds[i].node;
		if ( node && !node->isClosing() && node->isWidget() )
			node->asType<UIWidget>()->reloadStyle( false, true, true, true, true );
	}
	mPendingDensityRebinds.erase( mPendingDensityRebinds.begin(),
								  mPendingDensityRebinds.begin() + count );
}

void UISceneNode::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	DensityTransitionState state;
	state.previousDensity = oldDensity;
	auto& densityNodes = state.densityNodes;
	const auto visitDescendants = []( auto&& self, Node* parent, const auto& visit ) -> void {
		for ( Node* child = parent->getFirstChild(); child; child = child->getNextNode() ) {
			if ( child->isUISceneNode() )
				continue;
			visit( child );
			self( self, child, visit );
		}
	};
	bool hasPlainNodes = false;
	visitDescendants( visitDescendants, this, [&]( Node* node ) {
		if ( node->isUINode() )
			densityNodes.push_back( node->asType<UINode>() );
		else
			hasPlainNodes = true;
	} );
	ScopedOp resetTransition( nullptr, [this] {
		mDensityTransition = nullptr;
		mSettlingDensityGeometry = false;
	} );
	mDensityTransition = &state;
	mSettlingDensityGeometry = true;
	// The scene context follows mPixelDensity when the transition installs the new value.
	auto context = makeCurrent();
	for ( UINode*& node : densityNodes ) {
		UIDensityReflow reflow( this, node, oldDensity, newDensity );
		if ( reflow.isWidgetCurrent() )
			node->onBeforePixelDensityReflow( reflow );
	}

	mPixelDensity = newDensity;
	refreshDisplayDPI();
	if ( hasPlainNodes ) {
		const Float ratio = newDensity / oldDensity;
		visitDescendants( visitDescendants, this, [ratio]( Node* node ) {
			if ( !node->isUINode() )
				node->rescaleLogicalOrigins( ratio );
		} );
	}
	if ( !mHostUISceneNode )
		mSize = mWindow->getSize().asFloat();
	else if ( mFollowParentSize && mParentNode )
		mSize = mParentNode->getPixelsSize();
	mDpSize = PixelDensity::pxToDp( mSize );
	updateCenter();
	setDirty();
	mUIThemeManager->onPixelDensityChange( newDensity );
	// Hooks can create rows/controls under the new environment. Only nodes which existed in the
	// old environment need cache repair; newly created nodes already have the new metrics.
	for ( UINode*& node : densityNodes ) {
		++state.densityNodesStarted;
		if ( !node || node->getUISceneNode() != this || node->isClosing() )
			continue;
		node->onPixelDensityChange( oldDensity, newDensity );
		if ( node && node->isLayout() )
			node->asType<UILayout>()->setLayoutDirty( LayoutInvalidation::Document );
	}
	mStyleSheet.updateMediaLists( getMediaFeatures() );
	reloadStyle( true, true, true );
	refreshWebViewDocumentLayoutAfterStyleChange( mRoot );
	flushDirtyStyleAndLayout();
	// The layout pass gave every node its final size: geometry that depends on the final size of
	// others (anchors, limits) is repaired now, through the normal setters, level by level from
	// the top, each level followed by a layout pass. A level resolves against the pass that
	// followed the repair of the levels above, so nested layouts settle in one walk. The live tree
	// is walked: widgets created during the change are repaired too.
	auto& level = state.repairLevel;
	auto& next = state.repairNext;
	const auto isCurrent = [this]( UINode* node ) {
		return node && node->getUISceneNode() == this && !node->isClosing();
	};
	const auto collectChildren = [&next]( auto&& self, Node* parent ) -> void {
		for ( Node* child = parent->getFirstChild(); child; child = child->getNextNode() ) {
			if ( child->isUISceneNode() )
				continue;
			if ( child->isUINode() )
				next.push_back( child->asType<UINode>() );
			else
				self( self, child );
		}
	};
	collectChildren( collectChildren, this );
	while ( !next.empty() ) {
		std::swap( level, next );
		next.clear();
		for ( size_t i = 0; i < level.size(); ++i ) {
			if ( isCurrent( level[i] ) )
				level[i]->onAfterPixelDensityLayout();
		}
		flushDirtyStyleAndLayout();
		for ( size_t i = 0; i < level.size(); ++i ) {
			if ( isCurrent( level[i] ) )
				collectChildren( collectChildren, level[i] );
		}
	}
	mSettlingDensityGeometry = false;
	for ( auto& restore : state.restores ) {
		UIDensityReflow reflow( this, *restore.widget, oldDensity, newDensity );
		if ( reflow.isWidgetCurrent() )
			restore.callback( reflow );
	}
	updateRootHitTestTraversalBounds();
	refreshChildSceneMetrics();
	invalidateDraw();
}

UISceneNode::UISceneNode( EE::Window::Window* window, bool importDefaultResources,
						  std::shared_ptr<ThreadPool> threadPool ) :
	SceneNode( window ),
	mRoot( NULL ),
	mPixelDensity( mWindow->getPixelDensity() ),
	mWindowDisplayMetricsVersion( mWindow->getDisplayMetricsVersion() ),
	mIsLoading( false ),
	mUpdatingLayouts( false ),
	mUIThemeManager( UIThemeManager::New() ),
	mUIIconThemeManager( UIIconThemeManager::New()->setFallbackThemeManager( mUIThemeManager ) ),
	mAsyncResourceLoadState( std::make_shared<AsyncResourceLoadState>() ),
	mImportDefaultResources( importDefaultResources ),
	mResourceScope( ResourceScope::New() ),
	mDrawableResolver( *this ),
	mWebResourceCache( WebResourceCache::New() ),
	mKeyBindings( mWindow->getInput() ),
	mThreadPool( std::move( threadPool ) ),
	mCookieManager( std::make_shared<CookieManager>() ) {
	// Scoped scene lookup must recognize this as a UI scene before creating its root widgets.
	mNodeFlags |= NODE_FLAG_UISCENENODE | NODE_FLAG_OVER_FIND_ALLOWED;
	auto context = makeCurrent();
	if ( mImportDefaultResources )
		mResourceScope->importCatalog( defaultResourceScope().getLocalCatalog() );

	// Reset size since the SceneNode already set it but needs to set the size from zero to emit
	// the required events to its children.
	mSize = Sizef();
	mDpSize = Sizef();

	// Update only UI elements that requires it.
	setUpdateAllChildren( false );

	setEventDispatcher( UIEventDispatcher::New( this ) );

	mRoot = UIRoot::New();
	mRoot->setParent( this )->setPosition( 0, 0 )->setId( "uiscenenode_root_node" );
	mRoot->enableReportSizeChangeToChildren();
	mAsyncResourceLoadState->owner.store( this, std::memory_order_release );
	mDocumentSessionId = mWebResourceCache->createSession();
	mUIThemeManager->setResourceScope( mResourceScope );
	if ( const char* scheme = std::getenv( "EEPP_COLOR_SCHEME" ) ) {
		const std::string_view value( scheme );
		if ( value == "light" || value == "dark" || value == "system" )
			setColorSchemePreference( ColorSchemePreferences::fromStringExt( value ) );
	}

	resizeNode( mWindow );
}

UISceneNode::~UISceneNode() {
	PixelDensity::snapshotBindings( &mPixelDensity );
	mNodeFlags |= NODE_FLAG_CLOSE;
	onClose();
	// Native backends must detach while their scene and semantic root are still alive.
	// Descendant destructors must not rediscover or register a half-destroyed ancestor.
	if ( mHostUISceneNode ) {
		// This scene is already closing, so ask the host for the manager it shares.
		if ( auto* manager = mHostUISceneNode->getExistingAccessibilityManager() )
			manager->onSubtreeRemoved( mRoot );
	}
	mAccessibilityManager.reset();
	setAccessibilityClientActive( false );
	if ( mAsyncResourceLoadState ) {
		mAsyncResourceLoadState->owner.store( nullptr, std::memory_order_release );
		mAsyncResourceLoadState->alive.store( false, std::memory_order_release );
		mAsyncResourceLoadState->generation.fetch_add( 1, std::memory_order_acq_rel );
	}

	if ( mHostUISceneNode )
		mHostUISceneNode->unregisterChildUISceneNode( this );

	clearFontFaces();
	if ( mWebResourceCache && mDocumentSessionId )
		mWebResourceCache->destroySession( mDocumentSessionId );

	eeSAFE_DELETE( mUIThemeManager );
	eeSAFE_DELETE( mUIIconThemeManager );

	// UISceneNode can now destroy the ThreadPool shared to him. If that's the case,
	// We need to ensure that the children are destroyed before the thread pool,
	// since its children could be consuming it and need to uninitialize gracefully.
	childDeleteAll();
	mRoot = nullptr;

	if ( mOwnsEventDispatcher ) {
		eeSAFE_DELETE( mEventDispatcher );
	} else {
		// Children can leave the shared dispatcher pointing at this embedded scene. Its Node
		// destructor cannot clear that reference after mEventDispatcher is detached here.
		if ( mEventDispatcher ) {
			if ( mEventDispatcher->getMouseOverNode() == this )
				mEventDispatcher->setMouseOverNode( mEventDispatcher->getSceneNode() );
			if ( mEventDispatcher->getFocusNode() == this )
				mEventDispatcher->setFocusNode( mEventDispatcher->getSceneNode() );
			if ( mEventDispatcher->getLastFocusNode() == this )
				mEventDispatcher->setLastFocusNode( mEventDispatcher->getSceneNode() );
			if ( mEventDispatcher->getMouseDownNode() == this )
				mEventDispatcher->resetMouseDownNode();
		}
		mEventDispatcher = nullptr;
	}
}

void UISceneNode::resizeNode( EE::Window::Window* ) {
	if ( mParentNode )
		return;
	auto context = makeCurrent();
	setPixelsSize( mWindow->getSize().asFloat() );
	onMediaChanged();
	sendMsg( this, NodeMessage::WindowResize );
}

void UISceneNode::resetTooltips( Node* node ) {
	if ( node->isWidget() ) {
		UIWidget* widget = node->asType<UIWidget>();

		if ( NULL != widget->getTooltip() ) {
			widget->getTooltip()->resetTextToStringBuffer();
			widget->getTooltip()->setVisible( false );
		}
	}

	Node* child = node->getFirstChild();

	while ( NULL != child ) {
		resetTooltips( child );
		child = child->getNextNode();
	}
}

const std::vector<UITooltip*>& UISceneNode::getOpenTooltips() const {
	return mOpenTooltips;
}

void UISceneNode::hideTooltips() {
	// Without effects they close at once, which changes the list.
	const auto tooltips = mOpenTooltips;
	for ( auto* tooltip : tooltips )
		tooltip->hide();
}

void UISceneNode::onTooltipOpened( UITooltip* tooltip ) {
	onTooltipClosed( tooltip );
	if ( tooltip->isExclusive() ) {
		const auto tooltips = mOpenTooltips;
		for ( auto* other : tooltips ) {
			// A widget inside of an interactive tooltip can have a tooltip.
			const auto* widget = tooltip->getTooltipOf();
			if ( other->isExclusive() && !( widget && other->isParentOf( widget ) ) )
				other->hide();
		}
	}
	mOpenTooltips.push_back( tooltip );
}

void UISceneNode::onTooltipClosed( UITooltip* tooltip ) {
	std::erase( mOpenTooltips, tooltip );
}

void UISceneNode::hideOrphanTooltips() {
	const auto tooltips = mOpenTooltips;
	for ( auto* tooltip : tooltips ) {
		const Node* node = tooltip->getTooltipOf();
		if ( !node )
			continue;
		while ( node->isVisible() && node->getParent() )
			node = node->getParent();
		// The top of the tree is a scene, unless the widget was removed from it.
		if ( !node->isVisible() || !node->isSceneNode() )
			tooltip->setVisible( false );
	}
}

void UISceneNode::onDrawDebugDataChange() {
	if ( !mDrawDebugData ) {
		resetTooltips( mRoot );
	}
}

Node* UISceneNode::setFocus( NodeFocusReason reason ) {
	if ( NULL != getEventDispatcher() )
		getEventDispatcher()->setFocusNode( mRoot, reason );
	return this;
}

void UISceneNode::nodeToWorldTranslation( Vector2f& Pos ) const {
	Node* ParentLoop = mParentNode;

	while ( NULL != ParentLoop ) {
		const Vector2f& ParentPos = ParentLoop->isUINode()
										? ParentLoop->asType<UINode>()->getPixelsPosition()
										: ParentLoop->getPosition();

		Pos += ParentPos;

		ParentLoop = ParentLoop->getParent();
	}
}

void UISceneNode::onParentChange() {
	SceneNode::onParentChange();

	if ( mCurParent && mCurOnSizeChangeListener )
		mCurParent->removeEventListener( mCurOnSizeChangeListener );
	mCurOnSizeChangeListener = 0;

	if ( !mCurParent && mOwnsEventDispatcher )
		eeSAFE_DELETE( mEventDispatcher );

	mCurParent = mParentNode;
	updateHostUISceneNode();

	if ( !mParentNode ) {
		setEventDispatcher( UIEventDispatcher::New( this ) );
		mOwnsEventDispatcher = true;
		refreshPixelDensity();
		return;
	}

	initializeEmbeddedFromHost( mHostUISceneNode );

	if ( mHostUISceneNode && hasActiveAccessibilityClients() ) {
		// A populated embedded scene can move without reparenting any of its widgets. Refresh
		// the host hierarchy even when their accessibility identities keep the same owner.
		auto* manager = getAccessibilityManager();
		manager->notify( manager->getRoot(), AccessibilityEvent::ChildrenChanged );
	}

	setDirty();
	updateParentSizeListener();
}

void UISceneNode::onSceneChange() {
	mSceneNode = this;
	eeASSERT( mCloseList.find( this ) == mCloseList.end() );
	updateHostUISceneNode();
	initializeEmbeddedFromHost( mHostUISceneNode );

	Node* child = getFirstChild();
	while ( NULL != child ) {
		child->onSceneChange();
		child = child->getNextNode();
	}
}

UISceneNode* UISceneNode::getHostUISceneNode() const {
	const Node* node = getParent();
	while ( node ) {
		SceneNode* sceneNode = node->getSceneNode();
		if ( sceneNode && sceneNode->isUISceneNode() && sceneNode != this )
			return static_cast<UISceneNode*>( sceneNode );
		if ( node->isUISceneNode() && node != this )
			return const_cast<Node*>( node )->asType<UISceneNode>();
		node = node->getParent();
	}
	return nullptr;
}

void UISceneNode::initializeEmbeddedFromHost( UISceneNode* hostScene ) {
	if ( !hostScene || hostScene == this )
		return;

	if ( mWindow != hostScene->getWindow() ) {
		if ( mResizeCb != -1 && Engine::instance()->existsWindow( mWindow ) )
			mWindow->popResizeCallback( mResizeCb );
		mWindow = hostScene->getWindow();
		mResizeCb = mWindow->pushResizeCallback( [this]( auto* window ) { resizeNode( window ); } );
	}
	refreshPixelDensity();
	mDPI = hostScene->getDPI();
	EventDispatcher* hostDispatcher = hostScene->getEventDispatcher();
	if ( mOwnsEventDispatcher && mEventDispatcher != hostDispatcher )
		eeSAFE_DELETE( mEventDispatcher );
	mEventDispatcher = hostDispatcher;
	mOwnsEventDispatcher = false;
	mThreadPool = hostScene->getThreadPool();
	mColorSchemePreference = hostScene->getColorSchemePreference();
	mContrastPreference = hostScene->getContrastPreference();
	mDefaultTextHints = hostScene->getDefaultTextHints();
	const FontService& hostFontService = hostScene->getResourceScope()->getFontService();
	FontService& fontService = mResourceScope->getFontService();
	fontService.setHinting( hostFontService.getHinting() );
	fontService.setAntialiasing( hostFontService.getAntialiasing() );

	UIThemeManager* hostThemeManager = hostScene->getUIThemeManager();
	if ( hostThemeManager ) {
		mUIThemeManager->setDefaultFont( hostThemeManager->getDefaultFont() );
		mUIThemeManager->mFallbackFontSizeDp =
			hostThemeManager->getDefaultFontSize() / hostScene->getPixelDensity();
		mUIThemeManager->setDefaultTheme( hostThemeManager->getDefaultThemeHandle() );
		mUIThemeManager->setAutoApplyDefaultTheme( hostThemeManager->getAutoApplyDefaultTheme() );
		mUIThemeManager->setDefaultEffectsEnabled( hostThemeManager->getDefaultEffectsEnabled() );
		mUIThemeManager->setWidgetsFadeInTime( hostThemeManager->getWidgetsFadeInTime() );
		mUIThemeManager->setWidgetsFadeOutTime( hostThemeManager->getWidgetsFadeOutTime() );
		mUIThemeManager->setTooltipTimeToShow( hostThemeManager->getTooltipTimeToShow() );
		mUIThemeManager->setTooltipFollowMouse( hostThemeManager->getTooltipFollowMouse() );
		mUIThemeManager->setCursorSize( hostThemeManager->getCursorSize() );
	}

	mUIIconThemeManager->setFallbackThemeManager( mUIThemeManager );
}

const std::vector<UISceneNode*>& UISceneNode::getChildUISceneNodes() const {
	return mChildUISceneNodes;
}

void UISceneNode::setDefaultTextHints( Uint32 textHints ) {
	textHints &= TextHints::OpenTypeFeatures;
	if ( mDefaultTextHints == textHints )
		return;
	mDefaultTextHints = textHints;
	const auto notifyTextHintsChanged = []( auto&& self, Node* node ) -> void {
		if ( node->isType( UI_TYPE_WIDGET ) ) {
			UIWidget* widget = static_cast<UIWidget*>( node );
			widget->onTextHintsChanged();
			if ( widget->getTooltip() )
				widget->getTooltip()->onTextHintsChanged();
		}
		for ( Uint32 i = 0; i < node->getChildCount(); ++i )
			self( self, node->getChildAt( i ) );
	};
	notifyTextHintsChanged( notifyTextHintsChanged, this );
	for ( auto* sceneNode : mChildUISceneNodes )
		sceneNode->setDefaultTextHints( textHints );
}

Uint32 UISceneNode::getDefaultTextHints() const {
	return mDefaultTextHints;
}

UISceneNode* UISceneNode::setSmoothScrollEnabled( bool enabled, bool applyNow ) {
	UISceneNode* rootScene = this;
	while ( rootScene->mHostUISceneNode )
		rootScene = rootScene->mHostUISceneNode;

	rootScene->mSmoothScrollEnabled = enabled;
	if ( applyNow ) {
		const auto applyToScene = [enabled]( auto&& self, UISceneNode* scene ) -> void {
			for ( auto* widget :
				  scene->findAllByType<UITouchDraggableWidget>( UI_TYPE_TOUCH_DRAGGABLE_WIDGET ) )
				widget->setSmoothScrollEnabled( enabled );
			for ( auto* childScene : scene->mChildUISceneNodes )
				self( self, childScene );
		};
		applyToScene( applyToScene, rootScene );
	}

	return this;
}

bool UISceneNode::isSmoothScrollEnabled() const {
	const UISceneNode* rootScene = this;
	while ( rootScene->mHostUISceneNode )
		rootScene = rootScene->mHostUISceneNode;
	return rootScene->mSmoothScrollEnabled;
}

Uint32 UISceneNode::resolveTextHints( Uint32 defaultHints, Uint32 overrideValue,
									  Uint32 overrideMask ) {
	const Uint32 featureMask = TextHints::OpenTypeFeatures;
	overrideMask &= featureMask;
	return ( defaultHints & featureMask & ~overrideMask ) | ( overrideValue & overrideMask );
}

void UISceneNode::setHighlightOverRecursive( bool highlight ) {
	setHighlightOver( highlight );

	for ( auto* sceneNode : mChildUISceneNodes )
		sceneNode->setHighlightOverRecursive( highlight );
}

void UISceneNode::setHighlightFocusRecursive( bool highlight ) {
	setHighlightFocus( highlight );

	for ( auto* sceneNode : mChildUISceneNodes )
		sceneNode->setHighlightFocusRecursive( highlight );
}

void UISceneNode::setDrawBoxesRecursive( bool draw ) {
	setDrawBoxes( draw );

	for ( auto* sceneNode : mChildUISceneNodes )
		sceneNode->setDrawBoxesRecursive( draw );
}

void UISceneNode::setDrawDebugDataRecursive( bool debug ) {
	setDrawDebugData( debug );

	for ( auto* sceneNode : mChildUISceneNodes )
		sceneNode->setDrawDebugDataRecursive( debug );
}

void UISceneNode::updateHostUISceneNode() {
	UISceneNode* hostScene = getHostUISceneNode();

	if ( mHostUISceneNode == hostScene )
		return;

	auto* previousManager = getExistingAccessibilityManager();
	auto* nextManager = hostScene ? hostScene->getExistingAccessibilityManager() : nullptr;
	if ( previousManager && previousManager != nextManager && mRoot ) {
		// Embedded descendants keep this local scene pointer while its host changes. Invalidate
		// their old-owner identities before updating the host used by getAccessibilityManager().
		previousManager->onSubtreeRemoved( mRoot );
	}

	if ( mHostUISceneNode )
		mHostUISceneNode->unregisterChildUISceneNode( this );

	mHostUISceneNode = hostScene;

	if ( mHostUISceneNode ) {
		mAccessibilityManager.reset();
		setAccessibilityClientActive( false );
		mHostUISceneNode->registerChildUISceneNode( this );
	}
}

void UISceneNode::registerChildUISceneNode( UISceneNode* sceneNode ) {
	if ( !sceneNode || sceneNode == this ||
		 std::find( mChildUISceneNodes.begin(), mChildUISceneNodes.end(), sceneNode ) !=
			 mChildUISceneNodes.end() )
		return;

	mChildUISceneNodes.push_back( sceneNode );
}

void UISceneNode::unregisterChildUISceneNode( UISceneNode* sceneNode ) {
	auto it = std::find( mChildUISceneNodes.begin(), mChildUISceneNodes.end(), sceneNode );

	if ( it != mChildUISceneNodes.end() )
		mChildUISceneNodes.erase( it );
	if ( mRefreshingChildScenes ) {
		// Propagation callbacks can remove siblings or attach new scenes at a reused address.
		auto& childScenes = *mRefreshingChildScenes;
		auto snapshot = std::find( childScenes.begin(), childScenes.end(), sceneNode );
		if ( snapshot != childScenes.end() )
			*snapshot = nullptr;
	}
}

void UISceneNode::updateParentSizeListener() {
	if ( !mParentNode || !mFollowParentSize )
		return;

	auto context = makeCurrent();
	resizeToParent();
	mCurOnSizeChangeListener = getParent()->on( Event::OnSizeChange, [this]( const Event* ) {
		auto context = makeCurrent();
		setDirty();
		resizeToParent();
	} );
}

void UISceneNode::resizeToParent() {
	const Sizef previousViewport = getViewportPixelsSize();
	setPixelsSize( getParent()->getPixelsSize() );
	if ( previousViewport != getViewportPixelsSize() ) {
		onViewportPixelsSizeChange();
	} else {
		onMediaChanged();
		sendMsg( this, NodeMessage::WindowResize );
	}
}

void UISceneNode::setTranslator( Translator translator ) {
	mTranslator = translator;
}

void UISceneNode::setTranslator( Translator&& translator ) {
	mTranslator = std::move( translator );
}

const Translator& UISceneNode::getTranslator() const {
	return mTranslator;
}

Translator& UISceneNode::getTranslator() {
	return mTranslator;
}

String UISceneNode::getTranslatorString( const std::string& str ) {
	if ( str.size() >= 8 && String::startsWith( str, "@string" ) ) {
		if ( str[7] == '/' ) {
			String tstr = mTranslator.getString( str.substr( 8 ) );

			if ( !tstr.empty() )
				return tstr;
		} else if ( str[7] == '(' ) {
			FunctionString fun( FunctionString::parse( str ) );
			if ( !fun.isEmpty() ) {
				String tstr( mTranslator.getString( fun.getParameters()[0] ) );
				if ( !tstr.empty() )
					return tstr;
				if ( fun.getParameters().size() >= 2 )
					return fun.getParameters()[1];
			}
		}
	}
	return String( str );
}

String UISceneNode::getTranslatorString( const std::string& str, const String& defaultValue ) {
	if ( str.size() >= 8 && String::startsWith( str, "@string" ) ) {
		if ( str[7] == '/' ) {
			return mTranslator.getString( str.substr( 8 ), defaultValue );
		} else if ( str[7] == '(' ) {
			FunctionString fun( FunctionString::parse( str ) );
			if ( !fun.isEmpty() ) {
				if ( !defaultValue.empty() )
					return mTranslator.getString( fun.getParameters()[0], defaultValue );
				if ( fun.getParameters().size() >= 2 )
					return mTranslator.getString( fun.getParameters()[0], fun.getParameters()[1] );
			}
		}
	}
	return defaultValue;
}

String UISceneNode::getTranslatorStringFromKey( const std::string& key,
												const String& defaultValue ) {
	return mTranslator.getString( key, defaultValue );
}

String UISceneNode::i18n( const std::string& key, const String& defaultValue ) {
	return getTranslatorStringFromKey( key, defaultValue );
}

void UISceneNode::setFocusLastWindow( UIWindow* window ) {
	if ( NULL != mParentNode || NULL == mEventDispatcher )
		return;
	// Reusable windows remain registered while hidden and must not take focus on dialog close.
	for ( auto* candidate : mWindowsList ) {
		if ( candidate != window && candidate->isVisible() && candidate->isEnabled() ) {
			mEventDispatcher->setFocusNode( candidate );
			return;
		}
	}
	mEventDispatcher->setFocusNode( this );
}

void UISceneNode::windowAdd( UIWindow* win ) {
	if ( !windowExists( win ) ) {
		mWindowsList.insert( mWindowsList.begin(), win );
		WindowEvent wevent( this, win, Event::OnWindowAdded );
		sendEvent( &wevent );
	} else {
		//! Send to front
		auto found = std::find( mWindowsList.begin(), mWindowsList.end(), win );
		if ( found != mWindowsList.end() ) {
			mWindowsList.erase( found );
			mWindowsList.insert( mWindowsList.begin(), win );
		}
	}
}

void UISceneNode::windowRemove( UIWindow* win ) {
	if ( windowExists( win ) ) {
		WindowEvent wevent( this, win, Event::OnWindowRemoved );
		sendEvent( &wevent );
		auto found = std::find( mWindowsList.begin(), mWindowsList.end(), win );
		if ( found != mWindowsList.end() )
			mWindowsList.erase( found );
	}
}

bool UISceneNode::windowExists( UIWindow* win ) {
	return mWindowsList.end() != std::find( mWindowsList.begin(), mWindowsList.end(), win );
}

// The document of the nodes loaded into parent.
static URI documentOf( const UISceneNode& scene, const Node* parent ) {
	return parent->isWidget() ? static_cast<const UIWidget*>( parent )->getDocumentURI()
							  : scene.getDocumentURI();
}

SmallVector<UIWidget*, 8> UISceneNode::loadNode( pugi::xml_node node, Node* parent,
												 const Uint32& marker ) {
	Uint32 oldMarker = mCurrentMarker;
	mCurrentMarker = marker;

	SmallVector<UIWidget*, 8> rootWidgets;

	if ( NULL == parent )
		parent = this;

	Clock clock;
	for ( pugi::xml_node widget = node; widget; widget = widget.next_sibling() ) {
		clock.restart();

		if ( String::iequals( widget.name(), "style" ) ) {
			std::string styleContent;
			for ( pugi::xml_node child = widget.first_child(); child;
				  child = child.next_sibling() ) {
				if ( child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata ) {
					styleContent += child.value();
				}
			}

			combineDocumentStyleSheet( styleContent, marker, documentOf( *this, parent ) );
			continue;
		} else if ( String::iequals( widget.name(), "link" ) ) {
			auto type = widget.attribute( "type" );
			auto href = widget.attribute( "href" );
			auto rel = widget.attribute( "rel" );
			auto defer = widget.attribute( "defer" );
			if ( !href.empty() &&
				 ( String::iequals( type.value(), "text/css" ) ||
				   String::icontains( std::string_view{ rel.value() }, "stylesheet" ) ) ) {
				loadCSS( href.as_string(), Milliseconds( defer.as_int() ),
						 mStyleSheet.reserveSourceOrder(), documentOf( *this, parent ) );
			}
			continue;
		} else if ( String::iequals( widget.name(), "meta" ) ) {
			// Ignored for now
			continue;
		} else if ( String::iequals( widget.name(), "title" ) ) {
			// Ignored for now
			continue;
		} else if ( String::iequals( widget.name(), "script" ) ) {
			// No plans to support it
			continue;
		}

		UIWidget* uiwidget = UIWidgetCreator::createFromName( widget.name() );

		if ( NULL != uiwidget ) {
			rootWidgets.push_back( uiwidget );

			uiwidget->setParent( parent );
			uiwidget->loadFromXmlNode( widget );
			uiwidget->getUIStyle()->applyInheritedProperties();

			if ( mVerbose ) {
				std::string name( widget.name() );
				pugi::xml_attribute idAttr( widget.attribute( "id" ) );
				pugi::xml_attribute classAttr( widget.attribute( "class" ) );

				if ( !idAttr.empty() ) {
					name += "#" + std::string( idAttr.as_string() );
				}

				if ( !classAttr.empty() ) {
					std::string classes( String::trim( std::string( classAttr.as_string() ) ) );
					String::replaceAll( classes, " ", "." );
					name += "." + classes;
				}

				mTimes.push_back( std::make_pair<Float, std::string>(
					clock.getElapsedTime().asMilliseconds(), std::string( name ) ) );
			}

			if ( widget.first_child() && !uiwidget->loadsItsChildren() ) {
				loadNode( widget.first_child(), uiwidget, marker );
			}

			uiwidget->onWidgetCreated();
		}
	}

	mCurrentMarker = oldMarker;
	return rootWidgets;
}

UIWidget* UISceneNode::loadLayoutNodes( pugi::xml_node node, Node* parent, const Uint32& marker ) {
	Clock clock;
	auto context = makeCurrent();
	std::string id( node.attribute( "id" ).as_string() );
	mIsLoading = true;
	Clock innerClock;
	SmallVector<UIWidget*, 8> widgets = loadNode( node, parent, marker );

	if ( mVerbose ) {
		std::sort(
			mTimes.begin(), mTimes.end(),
			[]( const std::pair<Float, std::string>& left,
				const std::pair<Float, std::string>& right ) { return left.first < right.first; } );

		for ( auto& time : mTimes ) {
			Log::debug( "Widget %s created in %.2f ms", time.second.c_str(), time.first );
		}

		mTimes.clear();

		Log::debug( "UISceneNode::loadLayoutNodes loaded nodes%s in: %.2f ms",
					id.empty() ? "" : std::string( " (id=" + id + ")" ).c_str(),
					innerClock.getElapsedTimeAndReset().asMilliseconds() );
	}

	bool styleChangedDuringLoad = mStyleDuringLoad;
	if ( styleChangedDuringLoad ) {
		updateStyleSheet( false );
		mStyleDuringLoad = false;
	}

	for ( auto& widget : widgets )
		widget->reloadStyle( true, true, true );

	if ( styleChangedDuringLoad )
		refreshWebViewDocumentLayoutAfterStyleChange( mRoot );

	if ( mVerbose ) {
		Log::debug( "UISceneNode::loadLayoutNodes reloaded styles in: %.2f ms",
					innerClock.getElapsedTimeAndReset().asMilliseconds() );
	}

	mIsLoading = false;

	if ( mVerbose ) {
		Log::debug( "UISceneNode::loadLayoutNodes loaded in: %.2f ms",
					clock.getElapsedTime().asMilliseconds() );
	}

	return widgets.empty() ? NULL : widgets[0];
}

void UISceneNode::setStyleSheet( const CSS::StyleSheet& styleSheet, bool loadStyle ) {
	mStyleSheet = styleSheet;
	processStyleSheetAtRules( styleSheet );
	if ( loadStyle ) {
		onMediaChanged();
		reloadStyle();
	}
}

void UISceneNode::setStyleSheet( const std::string& inlineStyleSheet ) {
	CSS::StyleSheetParser parser;

	if ( parser.loadFromString( inlineStyleSheet ) )
		setStyleSheet( parser.getStyleSheet() );
}

void UISceneNode::updateStyleSheet( bool forceReloadStyle ) {
	bool mediaChanged = false;
	if ( !mStyleSheet.isMediaQueryListEmpty() &&
		 mStyleSheet.updateMediaLists( getMediaFeatures() ) ) {
		mediaChanged = true;
	}

	if ( mRoot && mRoot->getUIStyle() )
		mRoot->getUIStyle()->resetGlobalDefinition();

	auto bodies = mRoot->findAllByType( UI_TYPE_HTML_BODY );
	for ( auto body : bodies )
		body->asType<UIWidget>()->getUIStyle()->resetGlobalDefinition();

	auto htmls = mRoot->findAllByType( UI_TYPE_HTML_HTML );
	for ( auto html : htmls )
		html->asType<UIWidget>()->getUIStyle()->resetGlobalDefinition();

	if ( mRoot && mediaChanged )
		mRoot->reportStyleStateChangeRecursive( false, false );

	if ( forceReloadStyle )
		reloadStyle();
}

void UISceneNode::combineStyleSheet( const CSS::StyleSheet& styleSheet, bool forceReloadStyle,
									 URI baseURI,
									 std::optional<CSS::StyleSheet::SourceOrder> sourceOrder,
									 const URI& document ) {
	mStyleSheet.combineStyleSheet( styleSheet,
								   sourceOrder ? *sourceOrder : mStyleSheet.reserveSourceOrder() );

	processStyleSheetAtRules( styleSheet, baseURI, document );

	if ( mIsLoading ) {
		mStyleDuringLoad = true;
		return;
	}

	updateStyleSheet( forceReloadStyle );
	if ( forceReloadStyle )
		refreshWebViewDocumentLayoutAfterStyleChange( mRoot );
}

void UISceneNode::combineStyleSheet( const std::string& inlineStyleSheet, bool forceReloadStyle,
									 const Uint32& marker, URI baseURI,
									 std::optional<CSS::StyleSheet::SourceOrder> sourceOrder,
									 const URI& document ) {
	CSS::StyleSheetParser parser;
	parser.setBaseURI( baseURI );
	parser.setDeferRemoteImports( mWebResourceCache && mDocumentSessionId );
	parser.setAllowLocalImports( canLoadFiles( document ) );

	if ( parser.loadFromString( inlineStyleSheet ) ) {
		if ( deferStyleSheetImports( parser, inlineStyleSheet, marker, baseURI, sourceOrder,
									 document ) )
			return;
		parser.getStyleSheet().setMarker( marker );
		parser.getStyleSheet().resolveRelativeURLs( baseURI.empty() ? mURI : baseURI );
		combineStyleSheet( parser.getStyleSheet(), forceReloadStyle, baseURI, sourceOrder,
						   document );
	}
}

void UISceneNode::combineDocumentStyleSheet( const std::string& css, Uint32 marker,
											 const URI& document ) {
	CSS::StyleSheetParser parser;
	parser.setBaseURI( mURI );
	parser.setDeferRemoteImports( mWebResourceCache && mDocumentSessionId );
	parser.setAllowLocalImports( canLoadFiles( document ) );
	if ( !parser.loadFromString( css ) ||
		 deferStyleSheetImports( parser, css, marker, mURI, {}, document ) )
		return;
	parser.getStyleSheet().setMarker( marker );
	combineStyleSheet( parser.getStyleSheet(), false, {}, {}, document );
}

bool UISceneNode::deferStyleSheetImports( const CSS::StyleSheetParser& parser,
										  const std::string& css, Uint32 marker, URI baseURI,
										  std::optional<CSS::StyleSheet::SourceOrder> sourceOrder,
										  const URI& document ) {
	struct PendingImports {
		CSS::StyleSheetParser::Imports sources;
		std::size_t remaining;
		std::string css;
		URI baseURI;
		Uint32 marker;
		CSS::StyleSheet::SourceOrder sourceOrder;
		URI document;
	};

	// Without a cache nothing would answer the requests.
	if ( !mWebResourceCache || !mDocumentSessionId )
		return false;
	std::vector<std::string> urls;
	for ( const auto& url : parser.getMissingImports() ) {
		if ( canRequestFor( URI( url ), document ) &&
			 std::find( urls.begin(), urls.end(), url ) == urls.end() )
			urls.push_back( url );
	}
	if ( urls.empty() )
		return false;

	auto pending = std::make_shared<PendingImports>(
		PendingImports{ parser.getImports(), urls.size(), css, std::move( baseURI ), marker,
						// Keep the place of this style sheet in the cascade.
						sourceOrder ? *sourceOrder : mStyleSheet.reserveSourceOrder(), document } );
	auto resourceState = mAsyncResourceLoadState;
	const Uint64 resourceGeneration =
		resourceState ? resourceState->generation.load( std::memory_order_acquire ) : 0;
	mPendingRemoteStyleSheetLoads++;
	for ( const auto& url : urls ) {
		WebResourceRequest request;
		request.uri = URI( url );
		request.kind = WebResourceKind::StyleSheet;
		requestWebResource( std::move( request ), [pending, url, resourceState, resourceGeneration](
													  const WebResourceResult& result ) {
			std::string source;
			if ( result.success && result.data )
				source = *result.data;
			else
				Log::debug( "UISceneNode: could not import the style sheet %s - %s", url,
							result.error );
			UISceneNode::runAsyncResourceOnMainThread(
				resourceState, resourceGeneration,
				[pending, url, source = std::move( source )]( UISceneNode* scene ) mutable {
					pending->sources[url] = std::move( source );
					if ( --pending->remaining == 0 ) {
						scene->combineRemoteStyleSheet(
							pending->css, pending->marker, pending->baseURI, pending->sourceOrder,
							pending->document, std::move( pending->sources ) );
					}
				} );
		} );
	}
	return true;
}

CSS::StyleSheet& UISceneNode::getStyleSheet() {
	return mStyleSheet;
}

bool UISceneNode::hasStyleSheet() {
	return !mStyleSheet.isEmpty();
}

void UISceneNode::reloadStyle( bool disableAnimations, bool forceReApplyProperties,
							   bool resetPropertiesCache ) {
	UIStyle::TreeReloadScope scope;
	const auto reload = [&]( auto&& self, Node* node ) -> void {
		if ( node->isUISceneNode() )
			return;
		if ( node->isWidget() ) {
			node->asType<UIWidget>()->reloadStyle( false, disableAnimations, true,
												   forceReApplyProperties, resetPropertiesCache );
		}
		for ( Node* child = node->getFirstChild(); child; child = child->getNextNode() )
			self( self, child );
	};
	for ( Node* child = getFirstChild(); child; child = child->getNextNode() )
		reload( reload, child );
}

bool UISceneNode::hasThreadPool() const {
	return mThreadPool != nullptr;
}

std::shared_ptr<ThreadPool> UISceneNode::getThreadPool() {
	return mThreadPool;
}

void UISceneNode::setThreadPool( const std::shared_ptr<ThreadPool>& threadPool ) {
	mThreadPool = threadPool;
}

const ResourceScopePtr& UISceneNode::getResourceScope() const {
	return mResourceScope;
}

UISceneNode* UISceneNode::setResourceScope( ResourceScopePtr resourceScope ) {
	mResourceScope = resourceScope ? std::move( resourceScope ) : ResourceScope::New();
	if ( mImportDefaultResources )
		mResourceScope->importCatalog( defaultResourceScope().getLocalCatalog() );
	mUIThemeManager->setResourceScope( mResourceScope );
	return this;
}

void UISceneNode::setCookieManager( std::shared_ptr<CookieManager> manager ) {
	mCookieManager = manager ? std::move( manager ) : std::make_shared<CookieManager>();
}

UISceneNode* UISceneNode::setWebResourceCache( WebResourceCachePtr cache,
											   CachePartitionId partition ) {
	if ( !cache )
		cache = WebResourceCache::New();
	if ( cache == mWebResourceCache &&
		 ( partition == 0 || partition == cache->getSessionPartition( mDocumentSessionId ) ) )
		return this;
	if ( mWebResourceCache && mDocumentSessionId )
		mWebResourceCache->destroySession( mDocumentSessionId );
	mWebResourceCache = std::move( cache );
	mDocumentSessionId = mWebResourceCache->createSession( partition );
	return this;
}

Uint64 UISceneNode::beginDocumentNavigation( const URI& uri ) {
	mPendingRemoteStyleSheetLoads = 0;
	mRemoteStyleSheetChanged = false;
	return mWebResourceCache && mDocumentSessionId
			   ? mWebResourceCache->beginNavigation( mDocumentSessionId, uri )
			   : 0;
}

Uint64 UISceneNode::getDocumentGeneration() const {
	return mWebResourceCache && mDocumentSessionId
			   ? mWebResourceCache->getSessionGeneration( mDocumentSessionId )
			   : 0;
}

static void storeWebResourceCookies( CookieManager& cookies, const WebResourceResult& result ) {
	for ( const auto& received : result.cookies )
		cookies.storeCookiesFromHeader( received.authority, received.setCookie );
}

bool UISceneNode::canRequestResource( const URI& uri ) const {
	return canRequestResource( uri, getDocumentURI() );
}

bool UISceneNode::canLoadFiles( const URI& document ) {
	return document.getScheme().empty() || document.getScheme() == "file";
}

bool UISceneNode::canRequestResource( const URI& uri, const URI& document ) const {
	const std::string& scheme = uri.getScheme();
	if ( scheme.empty() || scheme == "file" || scheme == "data" )
		return false;
	if ( WebResourceCache::isHTTP( uri ) )
		return true;
	if ( WebResourceCache::isHTTP( document ) || !mWebResourceCache ||
		 !mWebResourceCache->canFetch( uri ) )
		return false;
	if ( canLoadFiles( document ) )
		return true;
	return scheme == document.getScheme() && uri.getUserInfo() == document.getUserInfo() &&
		   String::iequals( uri.getHost(), document.getHost() ) &&
		   uri.getPort() == document.getPort();
}

void UISceneNode::addDocumentHeaders( WebResourceRequest& request ) const {
	if ( !WebResourceCache::isHTTP( request.uri ) )
		return;
	// The location of a document that isn't from the web tells the server about the computer or
	// the network of the user.
	if ( WebResourceCache::isHTTP( mReferer ) ) {
		// Its credentials are only for its own server, and the fragment is never sent.
		URI referer( mReferer );
		referer.setUserInfo( "" );
		referer.setFragment( "" );
		request.headers.emplace( "referer", referer.toString() );
	}
	std::string cookie = getCookieManager().getCookieHeader( request.uri.getAuthority() );
	if ( !cookie.empty() )
		request.headers["Cookie"] = std::move( cookie );
}

void UISceneNode::requestWebResource( WebResourceRequest request,
									  WebResourceCache::Callback callback ) {
	if ( !mWebResourceCache || !mDocumentSessionId ||
		 ( request.kind != WebResourceKind::Document && !canRequestResource( request.uri ) ) )
		return;
	addDocumentHeaders( request );
	auto resourceState = mAsyncResourceLoadState;
	Uint64 resourceGeneration =
		resourceState ? resourceState->generation.load( std::memory_order_acquire ) : 0;
	// Data requests complete on a worker, where the scene can be destroyed at any moment: keep the
	// cookie jar in place of asking the scene for it.
	auto wrapped = [resourceState, resourceGeneration, cookies = mCookieManager,
					callback = std::move( callback )]( const WebResourceResult& result ) {
		if ( !UISceneNode::isAsyncResourceLoadCurrent( resourceState, resourceGeneration ) )
			return;
		storeWebResourceCookies( *cookies, result );
		if ( callback )
			callback( result );
	};
	mWebResourceCache->requestData( mDocumentSessionId, getDocumentGeneration(),
									std::move( request ), std::move( wrapped ) );
}

TexturePtr UISceneNode::requestWebTexture( WebResourceRequest request,
										   WebResourceCache::Callback callback ) {
	if ( !mWebResourceCache || !mDocumentSessionId || !canRequestResource( request.uri ) )
		return {};
	const bool automaticScale = request.svgScale == 1.f;
	if ( automaticScale )
		request.svgScale = getPixelDensity();
	request.kind = WebResourceKind::Image;
	addDocumentHeaders( request );
	auto resourceState = mAsyncResourceLoadState;
	Uint64 resourceGeneration =
		resourceState ? resourceState->generation.load( std::memory_order_acquire ) : 0;
	request.completionDispatcher = [resourceState,
									resourceGeneration]( std::function<void()> completion ) {
		UISceneNode::runAsyncResourceOnMainThread(
			resourceState, resourceGeneration,
			[completion = std::move( completion )]( UISceneNode* ) { completion(); } );
	};
	// Data requests complete on a worker, where the scene can be destroyed at any moment: keep the
	// cookie jar in place of asking the scene for it.
	auto wrapped = [resourceState, resourceGeneration, cookies = mCookieManager,
					callback = std::move( callback )]( const WebResourceResult& result ) {
		if ( !UISceneNode::isAsyncResourceLoadCurrent( resourceState, resourceGeneration ) )
			return;
		storeWebResourceCookies( *cookies, result );
		if ( callback )
			callback( result );
	};
	return mWebResourceCache->request( mDocumentSessionId, getDocumentGeneration(),
									   std::move( request ), std::move( wrapped ), true,
									   automaticScale );
}

static std::string getErrorContext( size_t offset, std::string_view content ) {
	static constexpr std::size_t CONTEXT_LENGTH = 50;
	std::size_t minVal = offset >= CONTEXT_LENGTH ? offset - CONTEXT_LENGTH : 0;
	std::size_t maxVal = offset + CONTEXT_LENGTH;
	std::size_t left = std::max( static_cast<std::size_t>( 0ul ), minVal );
	std::size_t right = std::min( content.size(), maxVal );
	return std::string{ content.substr( left, right - left ) };
}

UIWidget* UISceneNode::loadLayoutFromFile( const std::string& layoutPath, Node* parent,
										   const Uint32& marker ) {
	if ( FileSystem::fileExists( layoutPath ) ) {
		pugi::xml_document doc;
		pugi::xml_parse_result result =
			doc.load_file( layoutPath.c_str(), pugi::parse_default | pugi::parse_ws_pcdata );

		if ( result ) {
			return loadLayoutNodes( doc.first_child(), NULL != parent ? parent : this, marker );
		} else {
			Log::error( "Couldn't load UI Layout: %s", layoutPath.c_str() );
			Log::error( "Error description: %s", result.description() );
			Log::error( "Error offset: %d", result.offset );
			std::string data;
			FileSystem::fileGet( layoutPath, data );
			Log::error( "Error context: %s", getErrorContext( result.offset, data ) );
		}
	} else if ( PackRegistry::instance()->isFallbackToPacksActive() ) {
		std::string path( layoutPath );
		Pack* pack = PackRegistry::instance()->exists( path );

		if ( NULL != pack ) {
			return loadLayoutFromPack( pack, path, parent );
		}
	}

	return NULL;
}

UIWidget* UISceneNode::loadLayoutFromString( const char* layoutString, Node* parent,
											 const Uint32& marker ) {
	pugi::xml_document doc;
	pugi::xml_parse_result result =
		doc.load_string( layoutString, pugi::parse_default | pugi::parse_ws_pcdata );

	if ( result ) {
		return loadLayoutNodes( doc.first_child(), NULL != parent ? parent : this, marker );
	} else {
		Log::error( "Couldn't load UI Layout from string: %s", layoutString );
		Log::error( "Error description: %s", result.description() );
		Log::error( "Error offset: %d", result.offset );
		Log::error( "Error context: %s", getErrorContext( result.offset, layoutString ) );
	}

	return NULL;
}

UIWidget* UISceneNode::loadLayoutFromString( const std::string& layoutString, Node* parent,
											 const Uint32& marker ) {
	return loadLayoutFromString( layoutString.c_str(), parent, marker );
}

UIWidget* UISceneNode::loadLayoutFromMemory( const void* buffer, Int32 bufferSize, Node* parent,
											 const Uint32& marker ) {
	pugi::xml_document doc;
	std::string_view layoutString( static_cast<const char*>( buffer ), bufferSize );
	pugi::xml_parse_result result =
		doc.load_buffer( buffer, bufferSize, pugi::parse_default | pugi::parse_ws_pcdata );

	if ( result ) {
		return loadLayoutNodes( doc.first_child(), NULL != parent ? parent : this, marker );
	} else {
		Log::error( "Couldn't load UI Layout from memory: %s", layoutString.data() );
		Log::error( "Error description: %s", result.description() );
		Log::error( "Error offset: %d", result.offset );
		Log::error( "Error context: %s",
					getErrorContext( result.offset,
									 std::string_view{ static_cast<const char*>( buffer ),
													   static_cast<std::size_t>( bufferSize ) } ) );
	}

	return NULL;
}

UIWidget* UISceneNode::loadLayoutFromStream( IOStream& stream, Node* parent,
											 const Uint32& marker ) {
	if ( !stream.isOpen() )
		return NULL;

	ios_size bufferSize = stream.getSize();
	TScopedBuffer<char> scopedBuffer( bufferSize );
	stream.read( scopedBuffer.get(), scopedBuffer.length() );

	pugi::xml_document doc;
	std::string_view layoutString( scopedBuffer.get(), scopedBuffer.length() );
	std::string_view contents;
	pugi::xml_parse_result result = doc.load_buffer( scopedBuffer.get(), scopedBuffer.length(),
													 pugi::parse_default | pugi::parse_ws_pcdata );
	contents = std::string_view( scopedBuffer.get(), scopedBuffer.length() );

	if ( result ) {
		return loadLayoutNodes( doc.first_child(), NULL != parent ? parent : this, marker );
	} else {
		Log::error( "Couldn't load UI Layout from stream: %s", layoutString.data() );
		Log::error( "Error description: %s", result.description() );
		Log::error( "Error offset: %d", result.offset );
		Log::error( "Error context: %s", getErrorContext( result.offset, contents ) );
	}

	return NULL;
}

UIWidget* UISceneNode::loadLayoutFromPack( Pack* pack, const std::string& FilePackPath,
										   Node* parent ) {
	ScopedBuffer buffer;

	if ( pack->isOpen() && pack->extractFileToMemory( FilePackPath, buffer ) ) {
		return loadLayoutFromMemory( buffer.get(), buffer.length(), parent );
	}

	return NULL;
}

void UISceneNode::setInternalSize( const Sizef& size ) {
	if ( size != mDpSize ) {
		mDpSize = size;
		mSize = PixelDensity::dpToPx( size );
		updateCenter();
		onSizeChange();
		updateRootHitTestTraversalBounds();
		sendCommonEvent( Event::OnSizeChange );
		invalidateDraw();
	}
}

Node* UISceneNode::setSize( const Sizef& Size ) {
	if ( Size != mDpSize ) {
		Vector2f sizeChange( Size.x - mDpSize.x, Size.y - mDpSize.y );

		setInternalSize( Size );

		if ( reportSizeChangeToChildren() ) {
			sendParentSizeChange( sizeChange );
		}
	}

	return this;
}

Node* UISceneNode::setSize( const Float& Width, const Float& Height ) {
	return setSize( Vector2f( Width, Height ) );
}

const Sizef& UISceneNode::getSize() const {
	return mDpSize;
}

UISceneNode* UISceneNode::setPixelsSize( const Sizef& size ) {
	if ( size != mSize ) {
		Vector2f sizeChange( size.x - mSize.x, size.y - mSize.y );

		setInternalPixelsSize( size );

		if ( reportSizeChangeToChildren() ) {
			sendParentSizeChange( PixelDensity::pxToDp( sizeChange ) );
		}
	}

	return this;
}

UISceneNode* UISceneNode::setPixelsSize( const Float& x, const Float& y ) {
	return setPixelsSize( Sizef( x, y ) );
}

void UISceneNode::setViewportPixelsSize( const Sizef& size ) {
	if ( mHasViewportPixelsSize && mViewportPixelsSize == size )
		return;

	mViewportPixelsSize = size;
	mHasViewportPixelsSize = true;
	mRoot->setPixelsSize( getRootPixelsSize() );
	updateRootHitTestTraversalBounds();
	onViewportPixelsSizeChange();
}

void UISceneNode::clearViewportPixelsSize() {
	if ( !mHasViewportPixelsSize )
		return;

	mHasViewportPixelsSize = false;
	mRoot->setPixelsSize( getRootPixelsSize() );
	updateRootHitTestTraversalBounds();
	onViewportPixelsSizeChange();
}

void UISceneNode::onViewportPixelsSizeChange() {
	onMediaChanged();
	reloadStyle( true, true, true );
	sendMsg( this, NodeMessage::WindowResize );
}

const Sizef& UISceneNode::getViewportPixelsSize() const {
	return mHasViewportPixelsSize ? mViewportPixelsSize : getPixelsSize();
}

void UISceneNode::setVisibleBoundsNode( Node* node ) {
	mVisibleBoundsNode = node;
}

const Rectf& UISceneNode::getVisibleWorldBounds() {
	return mVisibleBoundsNode ? mVisibleBoundsNode->getWorldBounds() : getWorldBounds();
}

void UISceneNode::setLayoutViewportPixelsSize( const Sizef& size ) {
	if ( mHasLayoutViewportPixelsSize && mLayoutViewportPixelsSize == size )
		return;

	mLayoutViewportPixelsSize = size;
	mHasLayoutViewportPixelsSize = true;
	mRoot->setPixelsSize( getRootPixelsSize() );
	updateRootHitTestTraversalBounds();
	sendMsg( this, NodeMessage::WindowResize );
}

void UISceneNode::clearLayoutViewportPixelsSize() {
	if ( !mHasLayoutViewportPixelsSize )
		return;

	mHasLayoutViewportPixelsSize = false;
	mRoot->setPixelsSize( getRootPixelsSize() );
	updateRootHitTestTraversalBounds();
	sendMsg( this, NodeMessage::WindowResize );
}

const Sizef& UISceneNode::getLayoutViewportPixelsSize() const {
	return mHasLayoutViewportPixelsSize ? mLayoutViewportPixelsSize : getViewportPixelsSize();
}

void UISceneNode::setFollowParentSize( bool followParentSize ) {
	if ( mFollowParentSize == followParentSize )
		return;

	mFollowParentSize = followParentSize;
	if ( mCurParent && mCurOnSizeChangeListener ) {
		mCurParent->removeEventListener( mCurOnSizeChangeListener );
		mCurOnSizeChangeListener = 0;
	}
	updateParentSizeListener();
}

bool UISceneNode::followsParentSize() const {
	return mFollowParentSize;
}

void UISceneNode::flushDirtyStyleAndLayout() {
	updateDirtyStyles();
	updateDirtyStyleStates();
	updateDirtyLayouts();

	int invalidationDepth = mMaxInvalidationDepth;
	while ( ( !mDirtyStyle.empty() || !mDirtyStyleState.empty() || !mDirtyLayouts.empty() ) &&
			invalidationDepth > 0 ) {
		updateDirtyStyles();
		updateDirtyStyleStates();
		updateDirtyLayouts();
		invalidationDepth--;
	}
}

bool UISceneNode::isStyleAndLayoutReady() const {
	return !mIsLoading && !mUpdatingLayouts && mDirtyStyle.empty() && mDirtyStyleState.empty() &&
		   mDirtyLayouts.empty() && mPendingDensityRebinds.empty();
}

EventConnection UISceneNode::onLayoutReady( std::function<void()> callback ) {
	if ( !callback )
		return {};
	mLayoutReadyWaiterAdded = true;
	return connect( Event::OnLayoutReady,
					[this, callback = std::move( callback )]( const Event* event ) {
						// Event dispatch copies listeners. An earlier callback can cancel this
						// waiter or dirty geometry, so validate both immediately before consuming
						// the subscription.
						if ( !hasEventListener( Event::OnLayoutReady, event->getCallbackId() ) ||
							 !isStyleAndLayoutReady() )
							return;
						removeEventListener( event->getCallbackId() );
						callback();
					} );
}

void UISceneNode::update( const Time& elapsed ) {
	mWindow->updateDisplayMetrics();
	refreshPixelDensity();
	if ( unlikely( WindowInitialization::isPending() && !mHostUISceneNode ) )
		WindowInitialization::beginUpdate( getWindow() );
	auto context = makeCurrent();
	// Native accessibility calls can invoke user callbacks that change policy. Resetting their
	// manager immediately would destroy the backend while it is still executing or replying.
	// Apply the last deferred request at the next update, after dispatch has unwound; an update
	// re-entered from a callback leaves it pending because the dispatch nesting count is nonzero.
	if ( mAccessibilityManager && mAccessibilityManager->mHasDeferredPolicy &&
		 mAccessibilityManager->mDispatchDepth == 0 ) {
		const auto policy = mAccessibilityManager->mDeferredPolicy;
		mAccessibilityManager->mHasDeferredPolicy = false;
		setAccessibilityPolicy( policy );
	}

	// Only root scenes own native backends; nested scenes use their host's manager. Create it
	// lazily for Auto/Enabled policies, so Disabled scenes do not initialize native integration.
	if ( !mHostUISceneNode && !mAccessibilityManager &&
		 getAccessibilityPolicy() != AccessibilityPolicy::Disabled )
		mAccessibilityManager = std::make_unique<AccessibilityManager>( this );
	// Service native requests/queued notifications before the ordinary widget update. A manager
	// explicitly created by a query may also exist under Disabled policy (with a null backend).
	// Refresh the scene's cached activity bit, which keeps dormant widget notification hooks cheap.
	if ( mAccessibilityManager ) {
		mAccessibilityManager->update();
		setAccessibilityClientActive( mAccessibilityManager->hasActiveNativeClients() );
	}

	drainAsyncResourceMainThreadQueue();

	if ( mFirstUpdate && mVerbose ) {
		mClock.restart();
	}

	updateDirtyStyles();
	updateDirtyStyleStates();
	updateDirtyLayouts();

	if ( mFirstUpdate && mVerbose ) {
		Log::debug( "UISceneNode::update first update dirty took: %.2f ms",
					mClock.getElapsedTime().asMilliseconds() );
	}

	updateScene( elapsed );

	if ( !mOpenTooltips.empty() )
		hideOrphanTooltips();

	if ( mFirstUpdate && mVerbose ) {
		Log::debug( "UISceneNode::update first SceneNode::update update took: %.2f ms",
					mClock.getElapsedTime().asMilliseconds() );
	}

	// We process again all the dirty states since the update could have created new dirty states
	// that we want to process BEFORE drawing the scene, since we can avoid some resizes/animations
	// glitches. Also after the SceneNode::update (having run updated the actions, responded to
	// events, and updating the nodes means that new nodes could have been added and need to be
	// ready before being drawn. Also the reverse case could happen, we need to have the styles and
	// layouts updated before and after the update to avoid weird issues. The cost of doing this is
	// minimal and the benefit is huge and simplifies implementation.
	// invalidationDepth allows to retry to apply any pending state as many times as set.
	// This is required in some very edge cases where widgets are being created during the update
	// of any of these 3 steps. Usually during the layout update, this could trigger resizes that
	// provokes the creation of dynamic elements. This is the case of the UIListBox for example
	// that creates children dynamically only when they are visible.
	int invalidationDepth = mMaxInvalidationDepth;
	while ( ( !mDirtyStyle.empty() || !mDirtyStyleState.empty() || !mDirtyLayouts.empty() ||
			  !mPendingDensityRebinds.empty() ) &&
			invalidationDepth > 0 ) {
		applyPendingDensityRebinds();
		updateDirtyStyles();
		updateDirtyStyleStates();
		updateDirtyLayouts();
		invalidationDepth--;
	}

	// Readiness work runs outside scheduled-widget traversal and only while waiters exist.
	// Normal invalidation limits still apply: an unsettled scene waits for another tick.
	if ( isStyleAndLayoutReady() && hasEventsOfType( Event::OnLayoutReady ) ) {
		// Waiters added by these callbacks set it again.
		mLayoutReadyWaiterAdded = false;
		sendCommonEvent( Event::OnLayoutReady );
	}

	if ( mFirstUpdate && mVerbose ) {
		mFirstUpdate = false;
		Log::debug( "UISceneNode::update first update took: %.2f ms",
					mClock.getElapsedTime().asMilliseconds() );
	}
	if ( unlikely( WindowInitialization::isPending() && !mHostUISceneNode ) )
		WindowInitialization::endUpdate( getWindow() );
}

void UISceneNode::onWidgetDelete( Node* node ) {
	if ( node->isWidget() ) {
		UIWidget* widget = node->asType<UIWidget>();
		// UIWidget already invalidated its subtree before setting the destroying flag. Do not
		// look up its manager again from the later dirty-state cleanup.
		if ( !node->isDestroying() ) {
			if ( auto* manager = getExistingAccessibilityManager() )
				manager->onWidgetDelete( widget );
		}

		removeWidgetFromDirtyQueues( widget );
	}
}

void UISceneNode::removeWidgetFromDirtyQueues( UIWidget* widget ) {
	if ( widget->isLayout() )
		mDirtyLayouts.erase( widget->asType<UILayout>() );
	mDirtyStyle.erase( widget );
	mDirtyStyleState.erase( widget );
	mDirtyStyleStateCSSAnimations.erase( widget );
}

void UISceneNode::onWidgetAccessibilitySourceDelete( UIWidget* widget ) {
	if ( mHostUISceneNode ) {
		mHostUISceneNode->onWidgetAccessibilitySourceDelete( widget );
	} else if ( mAccessibilityManager ) {
		mAccessibilityManager->onWidgetAccessibilitySourceDelete( widget );
	}
}

bool UISceneNode::isLoading() const {
	return mIsLoading;
}

UIThemeManager* UISceneNode::getUIThemeManager() const {
	return mUIThemeManager;
}

void UISceneNode::applyDefaultFont( Font* font, Float size ) {
	UITheme* theme = mUIThemeManager->getDefaultTheme();
	mUIThemeManager->setDefaultFontSize( size );
	if ( theme )
		theme->setDefaultFontSize( size, getPixelDensity() );
	if ( font ) {
		mUIThemeManager->setDefaultFont( font );
		if ( theme )
			theme->setDefaultFont( font );
	}
	forEachNode( [font, size]( Node* node ) {
		if ( node->isUINode() )
			node->asType<UINode>()->onDefaultFontChange( font, size );
	} );
}

void UISceneNode::setFontRendering( FontHinting hinting, FontAntialiasing antialiasing ) {
	for ( FontService* service :
		  { &defaultResourceScope().getFontService(), &mResourceScope->getFontService() } ) {
		service->setHinting( hinting );
		service->setAntialiasing( antialiasing );
	}
	if ( mRoot )
		mRoot->invalidateDraw();
}

void UISceneNode::setTheme( UITheme* theme ) {
	setTheme( theme, mRoot );
}

void UISceneNode::setTheme( UITheme* theme, Node* to ) {
	to->forEachChild( [theme, this]( Node* node ) {
		if ( node->isWidget() )
			node->asType<UIWidget>()->setTheme( theme );
		setTheme( theme, node );
	} );
}

UIWidget* UISceneNode::getRoot() const {
	return mRoot;
}

AccessibilityManager* UISceneNode::getAccessibilityManager() {
	if ( mNodeFlags & NODE_FLAG_CLOSE )
		return nullptr;
	if ( mHostUISceneNode )
		return mHostUISceneNode->getAccessibilityManager();
	if ( !mAccessibilityManager )
		mAccessibilityManager = std::make_unique<AccessibilityManager>( this );
	return mAccessibilityManager.get();
}

void UISceneNode::setAccessibilityClientActive( bool active ) {
	if ( ( ( mAccessibilityState & AccessibilityClientActive ) != 0 ) == active )
		return;
	if ( active ) {
		mAccessibilityState |= AccessibilityClientActive;
	} else {
		mAccessibilityState &= ~AccessibilityClientActive;
	}
	Accessibility::onSceneClientActivityChanged( active );
	if ( !active ) {
		if ( mAccessibilityManager )
			mAccessibilityManager->onClientsDisconnected();
	}
	if ( isAccessibilityTraceEnabled() )
		std::fprintf( stderr, "eepp accessibility: scene %p client %s\n",
					  static_cast<void*>( this ), active ? "active" : "inactive" );
}

UISceneNode* UISceneNode::setAccessibilityPolicy( AccessibilityPolicy policy ) {
	if ( mHostUISceneNode ) {
		mHostUISceneNode->setAccessibilityPolicy( policy );
		return this;
	}
	if ( mAccessibilityManager && mAccessibilityManager->mDispatchDepth != 0 ) {
		mAccessibilityManager->mDeferredPolicy = policy;
		// A policy-only callback need not dirty the scene. Ensure an event-driven application
		// gets another update instead of sleeping indefinitely with the reset pending.
		if ( !mAccessibilityManager->mHasDeferredPolicy )
			EE::Window::Input::wakeUpEventLoop();
		mAccessibilityManager->mHasDeferredPolicy = true;
		return this;
	}
	// An explicit request outside dispatch supersedes an earlier deferred request, even when
	// it keeps the current policy and needs no backend replacement.
	if ( mAccessibilityManager )
		mAccessibilityManager->mHasDeferredPolicy = false;
	if ( getAccessibilityPolicy() == policy )
		return this;
	mAccessibilityManager.reset();
	setAccessibilityClientActive( false );
	mAccessibilityState = static_cast<Uint8>( policy );
	return this;
}

void UISceneNode::announceForAccessibility( const String& message, AccessibilityLive priority ) {
	if ( !hasActiveAccessibilityClients() )
		return;
	if ( auto* manager = getAccessibilityManager() )
		manager->announce( message, priority );
}

AccessibilityPolicy UISceneNode::getAccessibilityPolicy() const {
	return mHostUISceneNode
			   ? mHostUISceneNode->getAccessibilityPolicy()
			   : static_cast<AccessibilityPolicy>( mAccessibilityState & AccessibilityPolicyMask );
}

void UISceneNode::setDirection( UIDirection direction ) {
	if ( mRoot )
		mRoot->setDirection( direction );
}

UIDirection UISceneNode::getDirection() const {
	return mRoot ? mRoot->getDirection() : UIDirection::LeftToRight;
}

bool UISceneNode::hasDirtyWidgetAncestor( const UIWidget* widget,
										  const UnorderedSet<UIWidget*>& dirty ) {
	// Recursive style passes visit widget children. A non-widget parent breaks that coverage.
	for ( Node* parent = widget->getParent(); parent && parent->isWidget();
		  parent = parent->getParent() ) {
		if ( dirty.count( parent->asType<UIWidget>() ) > 0 )
			return true;
	}
	return false;
}

void UISceneNode::invalidateStyle( UIWidget* node, bool tryReinsert ) {
	eeASSERT( NULL != node );

	if ( node->isClosing() )
		return;

	// An empty set needs neither a membership lookup nor a walk through the widget's ancestors.
	if ( !mDirtyStyle.empty() ) {
		bool alreadyExists = ( mDirtyStyle.count( node ) > 0 );
		if ( alreadyExists && !tryReinsert )
			return;

		if ( hasDirtyWidgetAncestor( node, mDirtyStyle ) )
			return;
	}

	mDirtyStyle.insert( node );
}

void UISceneNode::invalidateStyleState( UIWidget* node, bool disableCSSAnimations,
										bool tryReinsert ) {
	eeASSERT( NULL != node );

	if ( node->isClosing() )
		return;

	if ( !mDirtyStyleState.empty() ) {
		bool alreadyExists = mDirtyStyleState.count( node ) > 0;
		if ( alreadyExists && !tryReinsert )
			return;

		if ( hasDirtyWidgetAncestor( node, mDirtyStyleState ) )
			return;
	}

	mDirtyStyleState.insert( node );
	mDirtyStyleStateCSSAnimations[node] = disableCSSAnimations;
}

void UISceneNode::invalidateLayout( UILayout* node, LayoutInvalidationFlags reasons ) {
	eeASSERT( NULL != node );

	if ( node->isClosing() )
		return;

	if ( mDirtyLayouts.count( node ) > 0 ) {
		node->mDirtyReasons |= reasons;
		return;
	}

	// 1. Walk UP the tree.
	// If any ancestor is already dirty AND the path to it is entirely layouts,
	// merge the descendant reasons into the ancestor and skip adding this node.
	Node* ancestorIt = node->getParent();
	while ( ancestorIt != nullptr ) {
		if ( !ancestorIt->isLayout() ) {
			// The invalidation path is broken by a non-layout node.
			// Any dirty layouts above this will not automatically update this node.
			break;
		}

		if ( mDirtyLayouts.count( ancestorIt->asType<UILayout>() ) > 0 ) {
			ancestorIt->asType<UILayout>()->mDirtyReasons |= reasons;
			return;
		}

		ancestorIt = ancestorIt->getParent();
	}

	// A leaf cannot contain dirty descendants. In particular, newly constructed layouts
	// invalidate themselves before attachment; scanning the growing dirty set for each leaf
	// makes document construction quadratic. Preserve the ancestor coalescing above.
	if ( node->getFirstChild() != nullptr ) {
		// 2. Find the dirty layouts below this one.
		// Remove any already-dirty layouts that will be naturally updated by THIS node,
		// merging their reasons into this node.
		SmallVector<UILayout*> eraseList;

		// Search the layouts below the node first, for as long as that is cheaper than walking the
		// whole dirty list. A tree built before attaching it gets its parents dirty after their
		// children, and walking the list for each of them would cost the square of their number.
		SmallVector<UILayout*, 32> pending;
		size_t budget = mDirtyLayouts.size();
		const auto addChildLayouts = [&]( const UILayout* parent ) {
			if ( parent->mLayouts.size() > budget )
				return false;
			budget -= parent->mLayouts.size();
			for ( UILayout* child : parent->mLayouts )
				pending.push_back( child );
			return true;
		};
		bool searched = addChildLayouts( node );
		while ( searched && !pending.empty() ) {
			UILayout* layout = pending.back();
			pending.pop_back();
			if ( mDirtyLayouts.count( layout ) > 0 ) {
				reasons |= layout->mDirtyReasons;
				eraseList.push_back( layout );
			}
			searched = addChildLayouts( layout );
		}

		// Otherwise walk up from each layout of the dirty list.
		if ( !searched ) {
			eraseList.clear();
			for ( auto layout : mDirtyLayouts ) {
				if ( NULL == layout ) {
					eraseList.push_back( layout );
					continue;
				}

				// Traverse up from the already-dirty layout to the new node. Coalescing is valid
				// only when every intermediate node is a layout, because updateLayoutTree()
				// recursively walks layout children but does not cross arbitrary widget boundaries.
				Node* it = layout->getParent();
				bool isValidPath = false;

				while ( it != nullptr ) {
					if ( it == node ) {
						// We reached node, and every node in between was a layout.
						isValidPath = true;
						break;
					}
					if ( !it->isLayout() ) {
						// The invalidation path is broken, or node is not an ancestor.
						break;
					}
					it = it->getParent();
				}

				if ( isValidPath ) {
					reasons |= layout->mDirtyReasons;
					eraseList.push_back( layout );
				}
			}
		}

		for ( auto layout : eraseList )
			mDirtyLayouts.erase( layout );
	}

	// 3. Insert the coalesced layout after preserving any descendant reasons removed above.
	node->mDirtyReasons |= reasons;
	mDirtyLayouts.insert( node );
}

void UISceneNode::setIsLoading( bool isLoading ) {
	mIsLoading = isLoading;
}

void UISceneNode::updateDirtyLayouts() {
	if ( !mDirtyLayouts.empty() ) {
		Clock clock;

		// Process a snapshot instead of iterating mDirtyLayouts directly. Layout is allowed to
		// invalidate more layouts while this pass is running: size changes can happen as children
		// are measured, async resources can resolve, and HTML/RichText can discover that a parent
		// needs another pass. Those new invalidations must remain in mDirtyLayouts for the outer
		// invalidation-depth loop to process next. If we iterate the live set and clear it at the
		// end, any invalidation created during layout is silently lost; if we force everything to
		// update synchronously instead, RichText/block layout can re-enter the same parent many
		// times and rebuild the same inline stream repeatedly.
		//
		// Keep the snapshot as reusable storage instead of moving mDirtyLayouts into a temporary
		// set. Moving the set transfers its bucket/node allocation and frees it at the end of this
		// function, which makes large documents rebuild the dirty-set allocation on every layout
		// wave. Copying only layout pointers into a SmallVector keeps common passes inline, lets
		// large bursts grow once and retain capacity, and mDirtyLayouts.clear() preserves the set
		// buckets for invalidations produced by the current pass.
		mDirtyLayoutsSnapshot.clear();
		mDirtyLayoutsSnapshot.reserve( mDirtyLayouts.size() );
		for ( auto layout : mDirtyLayouts )
			mDirtyLayoutsSnapshot.push_back( layout );
		mDirtyLayouts.clear();

		mUpdatingLayouts = true;

		for ( UILayout* layout : mDirtyLayoutsSnapshot ) {
			layout->updateLayoutTree();
		}

		mUpdatingLayouts = false;

		if ( mVerbose )
			Log::debug( "Layout tree updated in %.2f ms", clock.getElapsedTime().asMilliseconds() );
	}
}

void UISceneNode::updateDirtyStyles() {
	if ( !mDirtyStyle.empty() ) {
		Clock clock;

		// Coalesce only once per pass. Eagerly searching the complete dirty set for descendants on
		// every invalidation makes bursts quadratic and repeatedly pointer-chases unrelated widget
		// ancestry. Retaining descendant entries until this point turns queueing into an ancestor
		// walk plus an O(1) insertion. The current tree also naturally resolves reparented widgets.
		//
		// Clear the live set before applying styles: style application may create widgets or change
		// selectors, and those invalidations must remain queued for the next invalidation-depth
		// pass.
		mDirtyStylesSnapshot.clear();
		mDirtyStylesSnapshot.reserve( mDirtyStyle.size() );
		for ( UIWidget* node : mDirtyStyle ) {
			if ( node != nullptr && !hasDirtyWidgetAncestor( node, mDirtyStyle ) )
				mDirtyStylesSnapshot.emplace_back( node, false );
		}
		mDirtyStyle.clear();

		for ( const auto& dirtyStyle : mDirtyStylesSnapshot )
			dirtyStyle.first->reloadStyle( true, false, false );

		if ( mVerbose )
			Log::info( "CSS Styles Reloaded in %.2f ms", clock.getElapsedTime().asMilliseconds() );
	}
}

void UISceneNode::updateDirtyStyleStates() {
	if ( !mDirtyStyleState.empty() ) {
		Clock clock;

		// Applying a style state can create widgets (for example a button icon). Coalesce the
		// current roots into the shared snapshot, then leave new invalidations queued for the outer
		// invalidation-depth loop. When both an ancestor and descendant are dirty, the ancestor's
		// animation policy wins, matching the previous eager-coalescing behavior.
		mDirtyStylesSnapshot.clear();
		mDirtyStylesSnapshot.reserve( mDirtyStyleState.size() );
		for ( UIWidget* node : mDirtyStyleState ) {
			if ( node != nullptr && !hasDirtyWidgetAncestor( node, mDirtyStyleState ) ) {
				auto animations = mDirtyStyleStateCSSAnimations.find( node );
				mDirtyStylesSnapshot.emplace_back(
					node, animations != mDirtyStyleStateCSSAnimations.end() && animations->second );
			}
		}
		mDirtyStyleState.clear();
		mDirtyStyleStateCSSAnimations.clear();

		for ( const auto& dirtyState : mDirtyStylesSnapshot )
			dirtyState.first->reportStyleStateChangeRecursive( dirtyState.second );

		if ( mVerbose )
			Log::debug( "CSS Style State Invalidated, reapplied state in %.2f ms",
						clock.getElapsedTime().asMilliseconds() );
	}
}

bool UISceneNode::isUpdatingLayouts() const {
	return mUpdatingLayouts;
}

UIIconThemeManager* UISceneNode::getUIIconThemeManager() const {
	return mUIIconThemeManager;
}

UIIcon* UISceneNode::findIcon( const std::string& iconName ) {
	return getUIIconThemeManager()->findIcon( iconName );
}

DrawablePtr UISceneNode::findIconDrawable( const std::string& iconName,
										   const size_t& drawableSize ) {
	UIIcon* icon = findIcon( iconName );
	return icon ? icon->createDrawable( drawableSize ) : DrawablePtr{};
}

DrawableResolver& UISceneNode::getDrawableResolver() {
	return mDrawableResolver;
}

const DrawableResolver& UISceneNode::getDrawableResolver() const {
	return mDrawableResolver;
}

CSS::MediaFeatures UISceneNode::getMediaFeatures() const {
	auto densityContext = PixelDensity::makeCurrent( getPixelDensity() );
	CSS::MediaFeatures media;
	const Sizef& viewportSize = getViewportPixelsSize();
	media.type = media_type_screen;
	media.width = PixelDensity::pxToDp( viewportSize.getWidth() );
	media.height = PixelDensity::pxToDp( viewportSize.getHeight() );
	media.deviceWidth = PixelDensity::pxToDp( mWindow->getDesktopResolution().getWidth() );
	media.deviceHeight = PixelDensity::pxToDp( mWindow->getDesktopResolution().getHeight() );
	media.color = 8;
	media.monochrome = 0;
	media.colorIndex = 256;
	media.pixelDensity = PixelDensity::getPixelDensity();
	media.resolution = media.pixelDensity * 96.f;
	media.prefersColorScheme =
		mColorSchemePreference == ColorSchemePreference::Dark ? "dark" : "light";
	media.prefersContrast = ContrastPreferences::toString( mContrastPreference );
	return media;
}

bool UISceneNode::onMediaChanged( bool forceReApplyStyles ) {
	if ( !mStyleSheet.isMediaQueryListEmpty() ) {
		if ( mStyleSheet.updateMediaLists( getMediaFeatures() ) ) {
			mRoot->reportStyleStateChangeRecursive( false, forceReApplyStyles );
			return true;
		}
	}
	return false;
}

void UISceneNode::onChildCountChange( Node* child, const bool& removed ) {
	if ( !removed && child != mRoot ) {
		child->setParent( mRoot );
	}
}

void UISceneNode::onSizeChange() {
	SceneNode::onSizeChange();

	mRoot->setPixelsSize( getRootPixelsSize() );

	// Widgets do not report their own bounds changes (clients query bounds on demand). A window
	// resize is the one layout change worth announcing, once, on the window's root.
	if ( !mHostUISceneNode && hasActiveAccessibilityClients() ) {
		if ( auto* manager = getAccessibilityManager() )
			manager->notify( manager->getRoot(), AccessibilityEvent::BoundsChanged );
	}
}

const Sizef& UISceneNode::getRootPixelsSize() const {
	return mHasLayoutViewportPixelsSize ? mLayoutViewportPixelsSize : getViewportPixelsSize();
}

void UISceneNode::processStyleSheetAtRules( const StyleSheet& styleSheet, URI baseURI,
											const URI& document ) {
	loadFontFaces( styleSheet.getStyleSheetStyleByAtRule( AtRuleType::FontFace ), baseURI,
				   document );
	loadGlyphIcon( styleSheet.getStyleSheetStyleByAtRule( AtRuleType::GlyphIcon ) );
}

void UISceneNode::loadGlyphIcon( const StyleSheetStyleVector& styles ) {
	for ( auto& style : styles ) {
		auto family = style->getPropertyById( PropertyId::FontFamily );
		auto name = style->getPropertyById( PropertyId::Name );
		auto glyph = style->getPropertyById( PropertyId::Glyph );
		if ( name == nullptr || family == nullptr || glyph == nullptr )
			return;
		CSS::StyleSheetProperty familyProp( *family );
		CSS::StyleSheetProperty nameProp( *name );
		CSS::StyleSheetProperty glyphProp( *glyph );

		if ( !familyProp.isEmpty() && !nameProp.isEmpty() && !glyphProp.isEmpty() ) {
			Font* fontSearch = mResourceScope->findFont( familyProp.getValue() ).get();

			if ( nullptr == fontSearch )
				continue;

			if ( nullptr == getUIIconThemeManager()->getCurrentTheme() ||
				 fontSearch->getType() != FontType::TTF )
				break;

			Uint32 codePoint = 0;
			std::string buffer( glyphProp.asString() );
			Uint32 value;
			if ( String::startsWith( buffer, "0x" ) ) {
				if ( String::fromString( value, buffer, 16 ) )
					codePoint = value;
			} else if ( String::fromString( value, buffer ) ) {
				codePoint = value;
			}

			if ( codePoint )
				getUIIconThemeManager()->getCurrentTheme()->add( UIGlyphIcon::New(
					nameProp.asString(), static_cast<FontTrueType*>( fontSearch ), codePoint ) );
		}
	}
}

static std::string trimFontFaceFamily( std::string_view family ) {
	std::string normalized{ String::trim( family, ' ' ) };
	normalized = String::trim( normalized, '\'' );
	normalized = String::trim( normalized, '"' );
	return normalized;
}

static std::string normalizeFontFaceFamily( std::string_view family ) {
	std::string normalized{ trimFontFaceFamily( family ) };
	return String::toLower( normalized );
}

static std::string makeFontFaceAliasKey( std::string_view family, Uint32 fontStyle,
										 FontWeight weight ) {
	FontWeight resolvedWeight =
		weight != FontWeight::Normal
			? weight
			: ( ( fontStyle & Text::Bold ) ? FontWeight::Bold : FontWeight::Normal );
	return String::format( "%s#%u#%u", normalizeFontFaceFamily( family ).c_str(), fontStyle,
						   static_cast<Uint32>( resolvedWeight ) );
}

void UISceneNode::registerFontFaceAlias( std::string_view family, Uint32 fontStyle,
										 FontWeight weight, Font* font ) {
	if ( family.empty() || font == nullptr || !font->loaded() )
		return;

	mFontFaceAliases[makeFontFaceAliasKey( family, fontStyle, weight )] = font;
	mFontFaceFamilies[font] = trimFontFaceFamily( family );
}

Font* UISceneNode::getFontFaceAlias( std::string_view family, Uint32 fontStyle,
									 FontWeight weight ) const {
	// Making the key is slow, and most applications have no font faces to look for.
	if ( mFontFaceAliases.empty() )
		return nullptr;

	auto aliasIt = mFontFaceAliases.find( makeFontFaceAliasKey( family, fontStyle, weight ) );
	if ( aliasIt != mFontFaceAliases.end() )
		return aliasIt->second;

	if ( weight != FontWeight::Normal ) {
		aliasIt =
			mFontFaceAliases.find( makeFontFaceAliasKey( family, fontStyle, FontWeight::Normal ) );
		if ( aliasIt != mFontFaceAliases.end() )
			return aliasIt->second;
	}

	if ( fontStyle != 0 ) {
		aliasIt = mFontFaceAliases.find( makeFontFaceAliasKey( family, 0, weight ) );
		if ( aliasIt != mFontFaceAliases.end() )
			return aliasIt->second;
	}

	return nullptr;
}

void UISceneNode::loadFontFaces( const StyleSheetStyleVector& styles, URI baseURI,
								 const URI& document ) {
	auto loadFont = [this, baseURI, &document]( const std::string& authorFamily,
												const CSS::StyleSheetProperty& srcProp,
												Uint32 fontStyle, FontWeight fontWeight ) {
		auto makeInternalFontName = [this]( const std::string& familyName, Uint32 fontStyle,
											FontWeight fontWeight ) {
			return String::format( "__eepp_font_face_%p_%zu_%s_%u_%u", this,
								   mFontFaces.size() + mFontFaceAliases.size(), familyName.c_str(),
								   fontStyle, static_cast<Uint32>( fontWeight ) );
		};
		auto registerLoadedFont = [this, authorFamily, fontStyle,
								   fontWeight]( FontTrueTypePtr font ) {
			if ( font == nullptr || !font->loaded() )
				return false;
			font->setVariableFontWeight( fontWeight );
			registerFontFaceAlias( authorFamily, fontStyle, fontWeight, font.get() );
			mFontFaces.push_back( font );
			mRoot->reloadFontFamily();
			return true;
		};
		std::string path( srcProp.getValue() );
		FunctionString func( FunctionString::parse( path ) );

		if ( !func.getParameters().empty() && func.getName() == "url" ) {
			path = func.getParameters().at( 0 );

			if ( !path.empty() && path.front() == '\'' && path.back() == '\'' )
				String::trimInPlace( path, '\'' );
			else if ( !path.empty() && path.front() == '"' && path.back() == '"' )
				String::trimInPlace( path, '"' );
		}

		if ( String::startsWith( path, "data:" ) ) {
			size_t commaPos = path.find( ',' );
			if ( commaPos != std::string::npos ) {
				std::string header = path.substr( 5, commaPos - 5 );
				std::string data = path.substr( commaPos + 1 );
				bool isBase64 = header.find( ";base64" ) != std::string::npos;

				if ( isBase64 && !data.empty() ) {
					std::string decoded;
					Base64::decode( data, decoded );
					FontTrueTypePtr font = FontTrueType::New(
						makeInternalFontName( authorFamily, fontStyle, fontWeight ),
						*mResourceScope );
					if ( font->loadFromMemory( &decoded[0], decoded.size() ) ) {
						registerLoadedFont( font );
					} else
						mResourceScope->eraseLocalFont( font.get() );
				}
			}
			return;
		}

		URI resolvedURI = solveRelativePath( path, baseURI );
		path = resolvedURI.toString();

		if ( resolvedURI.getScheme() == "file" && !canLoadFiles( document ) ) {
			Log::warning( "UISceneNode::loadFontFaces: %s can't load the local file %s",
						  document.toString(), path );
		} else if ( String::startsWith( path, "file://" ) ) {
			std::string filePath( resolvedURI.getFSPath() );

			FontTrueTypePtr font = FontTrueType::New(
				makeInternalFontName( authorFamily, fontStyle, fontWeight ), *mResourceScope );

			if ( font->loadFromFile( filePath ) ) {
				registerLoadedFont( font );
				runOnMainThread( [this] { mRoot->reloadFontFamily(); } );
			} else
				mResourceScope->eraseLocalFont( font.get() );
		} else if ( canRequestFor( resolvedURI, document ) ) {
			std::string internalFontName(
				makeInternalFontName( authorFamily, fontStyle, fontWeight ) );
			auto resourceState = mAsyncResourceLoadState;
			Uint64 resourceGeneration =
				resourceState ? resourceState->generation.load( std::memory_order_acquire ) : 0;
			WebResourceRequest request;
			request.uri = resolvedURI;
			request.kind = WebResourceKind::Font;
			request.timeout = Seconds( 5 );
			requestWebResource( std::move( request ), [resourceState, resourceGeneration,
													   internalFontName, authorFamily, fontStyle,
													   fontWeight,
													   path]( const WebResourceResult& result ) {
				if ( !UISceneNode::isAsyncResourceLoadCurrent( resourceState, resourceGeneration ) )
					return;

				if ( result.success && result.data && !result.data->empty() ) {
					std::string fontData( *result.data );
					UISceneNode::runAsyncResourceOnMainThread(
						resourceState, resourceGeneration,
						[fontData = std::move( fontData ), internalFontName, authorFamily,
						 fontStyle, fontWeight]( UISceneNode* scene ) mutable {
							FontTrueTypePtr font =
								FontTrueType::New( internalFontName, *scene->mResourceScope );
							if ( font->loadFromMemory( &fontData[0], fontData.size() ) &&
								 font->loaded() ) {
								font->setVariableFontWeight( fontWeight );
								scene->registerFontFaceAlias( authorFamily, fontStyle, fontWeight,
															  font.get() );
								scene->mFontFaces.push_back( font );
								if ( scene->mRoot )
									scene->mRoot->reloadFontFamily();
							} else {
								scene->mResourceScope->eraseLocalFont( font.get() );
							}
						} );
				} else {
					UISceneNode::runAsyncResourceOnMainThread(
						resourceState, resourceGeneration,
						[internalFontName, path, status = result.status,
						 statusDescription = result.error]( UISceneNode* ) {
							Log::error( "UISceneNode::loadFontFaces: Failed to load font "
										"\"%s\", from: %s. Request response status code: %d "
										"(%s)",
										internalFontName, path, status, statusDescription.c_str() );
						} );
				}
			} );
		} else if ( PackFileIndex::instance()->fileExists( path ) ) {
			FontTrueTypePtr font = FontTrueType::New(
				makeInternalFontName( authorFamily, fontStyle, fontWeight ), *mResourceScope );

			IOStream* stream = PackFileIndex::instance()->getFileFromPath( path );
			if ( font->loadFromStream( *stream ) ) {
				registerLoadedFont( font );
			} else
				mResourceScope->eraseLocalFont( font.get() );
		}
	};

	for ( auto& style : styles ) {
		auto family = style->getPropertyById( PropertyId::FontFamily );
		auto src = style->getPropertyById( PropertyId::Src );
		if ( src == nullptr || family == nullptr )
			return;
		auto fontStyleProp = style->getPropertyById( PropertyId::FontStyle );
		Uint32 fontStyle = fontStyleProp ? fontStyleProp->asFontStyle() : 0;
		auto fontWeightProp = style->getPropertyById( PropertyId::FontWeight );
		fontStyle |= fontWeightProp ? fontWeightProp->asFontStyle() : 0;
		FontWeight fontWeight = fontWeightProp
									? Text::stringToFontWeight( fontWeightProp->getValue() )
									: FontWeight::Normal;

		CSS::StyleSheetProperty familyProp( *family );
		CSS::StyleSheetProperty srcProp( *src );

		if ( familyProp.isEmpty() || srcProp.isEmpty() )
			return;

		std::string fontFamily( String::trim( familyProp.getValue(), '"' ) );
		String::trimInPlace( fontFamily, "'" );

		auto unicodeRange = style->getPropertyById( PropertyId::UnicodeRange );

		// We don't support unicode ranges yet
		if ( unicodeRange && unicodeRange->value().find( "U+0000-00FF" ) == std::string::npos ) {
			continue;
		}

		loadFont( fontFamily, srcProp, fontStyle, fontWeight );
	}
}

URI UISceneNode::solveRelativePath( URI uri, URI baseURI ) {
	URI base = baseURI.empty() ? mURI : baseURI;

	// Automatically handles absolute URLs, protocol-relative URLs,
	// directory merging, and ".." segment collapsing!
	base.resolve( uri );

	// If after resolution the scheme is still empty:
	// - For plain relative paths (no authority), default to "file"
	// - For protocol-relative URLs (has authority via //), default to "https"
	if ( base.getScheme().empty() ) {
		if ( base.getAuthority().empty() )
			base.setScheme( "file" );
		else
			base.setScheme( "https" );
	}

	return base;
}

void UISceneNode::loadCSS( URI uri, std::optional<Time> defer,
						   CSS::StyleSheet::SourceOrder sourceOrder, const URI& document ) {
	uri = solveRelativePath( uri );
	std::string url = uri.toString();
	Log::debug( "UISceneNode::loadCSS: %s", url );

	if ( "file" == uri.getScheme() && !canLoadFiles( document ) ) {
		Log::warning( "UISceneNode::loadCSS: %s can't load the local file %s", document.toString(),
					  url );
	} else if ( "file" == uri.getScheme() ||
				( uri.getScheme().empty() && FileSystem::fileExists( uri.getFSPath() ) ) ) {
		if ( defer && mThreadPool ) {
			auto resourceState = mAsyncResourceLoadState;
			Uint64 resourceGeneration =
				resourceState ? resourceState->generation.load( std::memory_order_acquire ) : 0;
			URI baseURL = getURIFromURL( url );
			mThreadPool->run( [resourceState, resourceGeneration, uri, url, defer, sourceOrder,
							   baseURL = std::move( baseURL ), document,
							   deferImports = mWebResourceCache && mDocumentSessionId] {
				Clock c;
				std::string filePath( uri.getFSPath() );
				std::string css;
				if ( FileSystem::fileExists( filePath ) && FileSystem::fileGet( filePath, css ) ) {
					CSS::StyleSheetParser parser;
					parser.setBaseURI( baseURL );
					parser.setDeferRemoteImports( deferImports );
					if ( parser.loadFromString( css ) ) {
						parser.getStyleSheet().setMarker( String::hash( url ) );
						parser.getStyleSheet().resolveRelativeURLs( baseURL );
						// Only needed to parse it again.
						if ( parser.getMissingImports().empty() )
							css.clear();
						auto delay = defer.has_value() ? *defer - c.getElapsedTime() : Time::Zero;
						if ( delay < Time::Zero )
							delay = Time::Zero;
						UISceneNode::runAsyncResourceOnMainThread(
							resourceState, resourceGeneration,
							[url, baseURL, sourceOrder, document, css = std::move( css ),
							 parser = std::move( parser )]( UISceneNode* scene ) mutable {
								if ( scene->deferStyleSheetImports( parser, css,
																	String::hash( url ), baseURL,
																	sourceOrder, document ) )
									return;
								scene->combineStyleSheet( parser.getStyleSheet(), true, baseURL,
														  sourceOrder, document );
								Log::debug( "UISceneNode::loadCSS: Loaded - %s", url );
							},
							delay );
					}
				}
			} );
		} else {
			std::string filePath( uri.getFSPath() );
			std::string css;
			if ( FileSystem::fileExists( filePath ) && FileSystem::fileGet( filePath, css ) ) {
				combineStyleSheet( css, true, String::hash( url ), getURIFromURL( url ),
								   sourceOrder, document );
				Log::debug( "UISceneNode::loadCSS: Loaded - %s", url );
			}
		}
	} else if ( canRequestFor( uri, document ) ) {
		mPendingRemoteStyleSheetLoads++;
		auto resourceState = mAsyncResourceLoadState;
		Uint64 resourceGeneration =
			resourceState ? resourceState->generation.load( std::memory_order_acquire ) : 0;
		URI baseURL = getURIFromURL( url );
		WebResourceRequest request;
		request.uri = uri;
		request.kind = WebResourceKind::StyleSheet;
		request.timeout = Seconds( 5 );
		requestWebResource( std::move( request ), [resourceState, resourceGeneration, url, document,
												   sourceOrder, baseURL = std::move( baseURL )](
													  const WebResourceResult& result ) {
			if ( !UISceneNode::isAsyncResourceLoadCurrent( resourceState, resourceGeneration ) )
				return;
			if ( result.success && result.data && !result.data->empty() ) {
				std::string css( *result.data );
				UISceneNode::runAsyncResourceOnMainThread(
					resourceState, resourceGeneration,
					[css = std::move( css ), url, baseURL, document,
					 sourceOrder]( UISceneNode* scene ) mutable {
						scene->combineRemoteStyleSheet( css, String::hash( url ), baseURL,
														sourceOrder, document );
						Log::debug( "UISceneNode::loadCSS: Loaded - %s", url );
					} );
			} else {
				Log::debug( "UISceneNode::loadCSS: Failed to load %s - %s", url, result.error );
				UISceneNode::runAsyncResourceOnMainThread(
					resourceState, resourceGeneration,
					[]( UISceneNode* scene ) { scene->finishRemoteStyleSheetLoad(); } );
			}
		} );
	} else if ( PackFileIndex::instance()->fileExists( uri.getPath() ) ) {
		IOStream* stream = PackFileIndex::instance()->getFileFromPath( uri.getPath() );
		CSS::StyleSheetParser parser;
		if ( parser.loadFromStream( *stream ) ) {
			parser.getStyleSheet().setMarker( String::hash( url ) );
			combineStyleSheet( parser.getStyleSheet(), true, {}, sourceOrder );
			Log::debug( "UISceneNode::loadCSS: Loaded - %s", url );
		}
	} else {
		Log::debug( "UISceneNode::loadCSS: Failed to load %s - Unknown scheme", url );
	}
}

void UISceneNode::combineRemoteStyleSheet( const std::string& css, Uint32 marker, URI baseURI,
										   CSS::StyleSheet::SourceOrder sourceOrder,
										   const URI& document,
										   CSS::StyleSheetParser::Imports imports ) {
	CSS::StyleSheetParser parser;
	parser.setBaseURI( baseURI );
	parser.setImports( std::move( imports ) );
	parser.setDeferRemoteImports( true );
	parser.setAllowLocalImports( canLoadFiles( document ) );
	if ( parser.loadFromString( css ) &&
		 !deferStyleSheetImports( parser, css, marker, baseURI, sourceOrder, document ) ) {
		parser.getStyleSheet().setMarker( marker );
		parser.getStyleSheet().resolveRelativeURLs( baseURI.empty() ? mURI : baseURI );
		mStyleSheet.combineStyleSheet( parser.getStyleSheet(), sourceOrder );
		processStyleSheetAtRules( parser.getStyleSheet(), baseURI, document );
		mRemoteStyleSheetChanged = true;
	}
	finishRemoteStyleSheetLoad();
}

void UISceneNode::finishRemoteStyleSheetLoad() {
	if ( mPendingRemoteStyleSheetLoads > 0 )
		mPendingRemoteStyleSheetLoads--;
	if ( mPendingRemoteStyleSheetLoads == 0 && mRemoteStyleSheetChanged ) {
		mRemoteStyleSheetChanged = false;
		updateStyleSheet( true );
		refreshWebViewDocumentLayoutAfterStyleChange( mRoot );
	}
}

void UISceneNode::setInternalPixelsSize( const Sizef& size ) {
	Sizef s( size );
	if ( s != mSize ) {
		mDpSize = PixelDensity::pxToDp( s ).ceil();
		mSize = s;
		mNodeFlags |= NODE_FLAG_POLYGON_DIRTY;
		updateCenter();
		onSizeChange();
		updateRootHitTestTraversalBounds();
		sendCommonEvent( Event::OnSizeChange );
		invalidateDraw();
	}
}

void UISceneNode::updateRootHitTestTraversalBounds() {
	if ( !mRoot )
		return;

	if ( mHasLayoutViewportPixelsSize ) {
		mRoot->setChildHitTestTraversalPixelsSize( mSize );
	} else {
		mRoot->clearChildHitTestTraversalPixelsSize();
	}
}

Uint32 UISceneNode::onKeyDown( const KeyEvent& event ) {
	std::string cmd = mKeyBindings.getCommandFromKeyBind( { event.getKeyCode(), event.getMod() } );
	if ( !cmd.empty() ) {
		executeKeyBindingCommand( cmd );
		return 0;
	}
	return SceneNode::onKeyDown( event );
}

KeyBindings& UISceneNode::getKeyBindings() {
	return mKeyBindings;
}

void UISceneNode::setKeyBindings( const KeyBindings& keyBindings ) {
	mKeyBindings = keyBindings;
}

void UISceneNode::addKeyBindingString( const std::string& shortcut, const std::string& command ) {
	mKeyBindings.addKeybindString( shortcut, command );
}

void UISceneNode::addKeyBinding( const KeyBindings::Shortcut& shortcut,
								 const std::string& command ) {
	mKeyBindings.addKeybind( shortcut, command );
}

void UISceneNode::replaceKeyBindingString( const std::string& shortcut,
										   const std::string& command ) {
	mKeyBindings.replaceKeybindString( shortcut, command );
}

void UISceneNode::replaceKeyBinding( const KeyBindings::Shortcut& shortcut,
									 const std::string& command ) {
	mKeyBindings.replaceKeybind( shortcut, command );
}

void UISceneNode::addKeyBindsString( const std::map<std::string, std::string>& binds ) {
	mKeyBindings.addKeybindsString( binds );
}

void UISceneNode::addKeyBinds( const KeyBindings::ShortcutMap& binds ) {
	mKeyBindings.addKeybinds( binds );
}

void UISceneNode::setKeyBindingCommand( const std::string& command,
										UISceneNode::KeyBindingCommand func ) {
	mKeyBindingCommands[command] = func;
}

void UISceneNode::removeKeyBindingCommand( const std::string& command ) {
	mKeyBindingCommands.erase( command );
}

void UISceneNode::executeKeyBindingCommand( const std::string& command ) {
	auto cmdIt = mKeyBindingCommands.find( command );
	if ( cmdIt != mKeyBindingCommands.end() ) {
		cmdIt->second();
	}
}

UIEventDispatcher* UISceneNode::getUIEventDispatcher() const {
	return static_cast<UIEventDispatcher*>( mEventDispatcher );
}

ColorSchemePreference UISceneNode::getColorSchemePreference() const {
	return mColorSchemePreference;
}

void UISceneNode::updateWindowTitleBarColor() {
#if EE_PLATFORM == EE_PLATFORM_MACOS
	auto* window = getWindow();
	if ( !window || ( mColorSchemePreference == ColorSchemePreference::Dark ) !=
						Sys::isOSUsingDarkColorScheme() )
		return;
	const auto rootStyle = mStyleSheet.getStyleFromSelector( ":root", true );
	if ( !rootStyle )
		return;
	const auto backVar = rootStyle->getVariableByName( "--back" );
	if ( backVar.isEmpty() )
		return;
	const auto backColor = Color::fromString( backVar.getValue() );
	Engine::instance()->getPlatformHelper()->setWindowTitleBarColor(
		window->getWindowHandler(), backColor.r, backColor.g, backColor.b );
#endif
}

void UISceneNode::setColorSchemePreference(
	const ColorSchemeExtPreference& colorSchemePreference ) {
	switch ( colorSchemePreference ) {
		case ColorSchemeExtPreference::Light:
			setColorSchemePreference( ColorSchemePreference::Light );
			break;
		case ColorSchemeExtPreference::Dark:
			setColorSchemePreference( ColorSchemePreference::Dark );
			break;
		case ColorSchemeExtPreference::System:
			setColorSchemePreference( Sys::isOSUsingDarkColorScheme()
										  ? ColorSchemePreference::Dark
										  : ColorSchemePreference::Light );
			break;
	}
}

void UISceneNode::setColorSchemePreference( const ColorSchemePreference& colorSchemePreference ) {
	ColorSchemePreference effective = colorSchemePreference;
	if ( const char* scheme = std::getenv( "EEPP_COLOR_SCHEME" ) ) {
		const std::string_view value( scheme );
		if ( value == "light" || value == "dark" || value == "system" )
			effective =
				ColorSchemePreferences::fromExt( ColorSchemePreferences::fromStringExt( value ) );
	}
	if ( mColorSchemePreference != effective ) {
		mColorSchemePreference = effective;
		if ( !mStyleSheet.isMediaQueryListEmpty() &&
			 mStyleSheet.updateMediaLists( getMediaFeatures() ) )
			mStyleSheet.invalidateCache();
		// light-dark() values follow the scheme too, with no media rule to change.
		if ( mRoot )
			mRoot->reloadStyle( true, true, true, true, true );
	}
}

ContrastPreference UISceneNode::getContrastPreference() const {
	return mContrastPreference;
}

void UISceneNode::setContrastPreference( const ContrastExtPreference& contrastPreference ) {
	setContrastPreference( ContrastPreferences::fromExt( contrastPreference ) );
}

void UISceneNode::setContrastPreference( const ContrastPreference& contrastPreference ) {
	if ( mContrastPreference != contrastPreference ) {
		mContrastPreference = contrastPreference;
		if ( !mStyleSheet.isMediaQueryListEmpty() ) {
			if ( mStyleSheet.updateMediaLists( getMediaFeatures() ) ) {
				mStyleSheet.invalidateCache();
				mRoot->reloadStyle( true, true, true, true, true );
			}
		}
	}
}

const Uint32& UISceneNode::getMaxInvalidationDepth() const {
	return mMaxInvalidationDepth;
}

void UISceneNode::setMaxInvalidationDepth( const Uint32& maxInvalidationDepth ) {
	mMaxInvalidationDepth = maxInvalidationDepth;
}

void UISceneNode::setURI( const URI& uri ) {
	mURI = uri;
}

URI UISceneNode::getURIFromURL( const URI& url ) const {
	URI baseURI( url );
	std::string path = baseURI.getPath();

	// If the path isn't empty and doesn't end with a directory slash...
	if ( !path.empty() && path.back() != '/' ) {
		size_t lastSlash = path.find_last_of( '/' );

		if ( lastSlash != std::string::npos ) {
			// Keep everything up to and including the last '/'
			// Example: "/assets/css/styles.html" -> "/assets/css/"
			baseURI.setPath( path.substr( 0, lastSlash + 1 ) );
		} else {
			// Fallback if there are no slashes in the path at all
			baseURI.setPath( "/" );
		}
	}

	// Clear any query strings (?foo=bar) or fragments (#section) from the base URI,
	// as they shouldn't be inherited by relative paths.
	baseURI.setQuery( "" );
	baseURI.setFragment( "" );

	return baseURI;
}

void UISceneNode::setURIFromURL( const URI& url ) {
	setURI( getURIFromURL( url ) );
	mReferer = url;
}

void UISceneNode::openURL( URI uri ) {
	navigate( NavigationRequest{ std::move( uri ) } );
}

void UISceneNode::navigate( const NavigationRequest& request ) {
	if ( !mScopedNavigationInterceptors.empty() ) {
		for ( const Node* node = request.source; node; node = node->getParent() ) {
			auto interceptor = mScopedNavigationInterceptors.find( node );
			if ( interceptor != mScopedNavigationInterceptors.end() ) {
				// A handler can unregister its own scope or register another scope while running.
				auto cb = interceptor->second;
				if ( cb( request ) )
					return;
			}
			if ( node == this )
				break;
		}
	}
	if ( mNavigationInterceptorCb && mNavigationInterceptorCb( request ) )
		return;
	Engine::instance()->openURI( request.uri.toString() );
}

bool UISceneNode::setNavigationInterceptorCb( const Node* root,
											  std::function<bool( const NavigationRequest& )> cb ) {
	if ( !root )
		return false;
	if ( !cb ) {
		// A scope may already have moved out of this tree when its owner unregisters it.
		return mScopedNavigationInterceptors.erase( root ) != 0;
	}
	if ( root != this && !isParentOf( root ) )
		return false;
	mScopedNavigationInterceptors.insert_or_assign( root, std::move( cb ) );
	return true;
}

void UISceneNode::invalidateAsyncResourceLoads() {
	if ( mAsyncResourceLoadState )
		mAsyncResourceLoadState->generation.fetch_add( 1, std::memory_order_acq_rel );
}

std::shared_ptr<UISceneNode::AsyncResourceLoadState>
UISceneNode::getAsyncResourceLoadState() const {
	return mAsyncResourceLoadState;
}

bool UISceneNode::isAsyncResourceLoadCurrent(
	const std::shared_ptr<AsyncResourceLoadState>& resourceState, Uint64 generation ) {
	if ( sAsyncResourceMainThreadQueueState.load( std::memory_order_acquire ) !=
			 AsyncResourceMainThreadQueueState::Open ||
		 !resourceState || !resourceState->alive.load( std::memory_order_acquire ) ||
		 resourceState->generation.load( std::memory_order_acquire ) != generation )
		return false;

	return resourceState->owner.load( std::memory_order_acquire ) != nullptr;
}

void UISceneNode::runAsyncResourceOnMainThread(
	const std::shared_ptr<AsyncResourceLoadState>& resourceState, Uint64 generation,
	AsyncResourceMainThreadFunc func, const Time& delay ) {
	if ( !func )
		return;

	if ( isAsyncResourceLoadCurrent( resourceState, generation ) && Engine::isMainThread() &&
		 delay <= Time::Zero ) {
		UISceneNode* owner = resourceState->owner.load( std::memory_order_acquire );
		if ( owner ) {
			auto context = owner->makeCurrent();
			func( owner );
		}
		return;
	}

	postAsyncResourceOnMainThread( resourceState, generation, std::move( func ), delay );
}

UpdateSchedule UISceneNode::getNextUpdateTime() {
	UpdateSchedule schedule = SceneNode::getNextUpdateTime();
	schedule.add( asyncResourceMainThreadNextTime() );
	// Left over when the invalidation depth ran out, or added after the update.
	if ( !mDirtyStyle.empty() || !mDirtyStyleState.empty() || !mDirtyLayouts.empty() ||
		 !mPendingDensityRebinds.empty() )
		schedule.everyFrame = true;
	if ( mAccessibilityManager && mAccessibilityManager->mHasDeferredPolicy )
		schedule.everyFrame = true;
	// Readiness waiters are served by the updates that settle the scene, and a waiter added to a
	// settled scene (e.g. by another waiter's callback) by the next one. Persistent listeners of
	// a settled scene are not pending work.
	if ( hasEventsOfType( Event::OnLayoutReady ) &&
		 ( mLayoutReadyWaiterAdded || !isStyleAndLayoutReady() ) )
		schedule.everyFrame = true;
	// Embedded scenes (a web view's document) are updated by their host's widgets, not by the
	// scene manager, so their schedules are the host's.
	for ( auto* childScene : mChildUISceneNodes )
		schedule.add( childScene->getNextUpdateTime() );
	return schedule;
}

void UISceneNode::postAsyncResourceOnMainThread(
	const std::shared_ptr<AsyncResourceLoadState>& resourceState, Uint64 generation,
	AsyncResourceMainThreadFunc func, const Time& delay ) {
	std::lock_guard<std::mutex> lock( sAsyncResourceMainThreadMutex );
	const auto queueState = sAsyncResourceMainThreadQueueState.load( std::memory_order_relaxed );
	if ( queueState == AsyncResourceMainThreadQueueState::Closing ||
		 ( queueState == AsyncResourceMainThreadQueueState::Open &&
		   isAsyncResourceLoadCurrent( resourceState, generation ) ) ) {
		sAsyncResourceMainThreadQueue.push_back(
			{ resourceState, generation, std::move( func ), delay, Clock() } );
		sAsyncResourceMainThreadPending.store( true, std::memory_order_release );
	}
	// Loader threads post here; the loop would otherwise only notice at its next timeout.
	if ( !Engine::isMainThread() )
		EE::Window::Input::tryWakeUpEventLoop();
}

void UISceneNode::openAsyncResourceMainThreadQueue() {
	AsyncResourceMainThreadQueue stale;
	{
		std::lock_guard<std::mutex> lock( sAsyncResourceMainThreadMutex );
		stale.swap( sAsyncResourceMainThreadQueue );
		sAsyncResourceMainThreadPending.store( false, std::memory_order_relaxed );
		sAsyncResourceMainThreadQueueState.store( AsyncResourceMainThreadQueueState::Open,
												  std::memory_order_release );
	}
}

void UISceneNode::beginAsyncResourceMainThreadQueueShutdown() {
	std::lock_guard<std::mutex> lock( sAsyncResourceMainThreadMutex );
	sAsyncResourceMainThreadQueueState.store( AsyncResourceMainThreadQueueState::Closing,
											  std::memory_order_release );
}

void UISceneNode::finishAsyncResourceMainThreadQueueShutdown() {
	AsyncResourceMainThreadQueue pending;
	{
		std::lock_guard<std::mutex> lock( sAsyncResourceMainThreadMutex );
		sAsyncResourceMainThreadQueueState.store( AsyncResourceMainThreadQueueState::Closed,
												  std::memory_order_release );
		pending.swap( sAsyncResourceMainThreadQueue );
		sAsyncResourceMainThreadPending.store( false, std::memory_order_relaxed );
	}
}

void UISceneNode::invalidate( Node* invalidator ) {
	Node::invalidate( invalidator );

	if ( mParentNode ) {
		UISceneNode* hostScene = getHostUISceneNode();
		if ( hostScene && hostScene != this )
			hostScene->invalidate( invalidator );
	}
}

Font* UISceneNode::getFontFromNamesList( std::string_view names, Uint32 fontStyle,
										 FontWeight weight ) const {
	Font* font = nullptr;
	String::readBySeparatorStoppable(
		names,
		[&]( std::string_view name ) {
			name = String::trim( name, ' ' );
			name = String::trim( name, '\'' );
			name = String::trim( name, '"' );

			std::string fontFamily{ name };
			font = getFontFaceAlias( fontFamily, fontStyle, weight );
			if ( font )
				return true;

			size_t size = fontFamily.size();
			if ( fontStyle )
				fontFamily.append( "#" ).append( Text::styleFlagToString( fontStyle ) );

			font = mResourceScope->findFont( fontFamily ).get();

			// Remove the font style part (ex: `Arial#bold` to `Arial`)
			// We need this for SystemFontResolver::genericFamilyFromName
			if ( fontStyle )
				fontFamily.resize( size );

			if ( font == nullptr &&
				 SystemFontResolver::genericFamilyFromName( fontFamily ) != GenericFamily::None ) {
				FontQuery query;
				query.family = fontFamily;
				query.italic = fontStyle & Text::Italic;
				query.weight =
					weight != FontWeight::Normal
						? weight
						: ( ( fontStyle & Text::Bold ) ? FontWeight::Bold : FontWeight::Normal );
				fontFamily = SystemFontResolver::instance()->resolve( query ).family;

				if ( fontStyle )
					fontFamily.append( "#" ).append( Text::styleFlagToString( fontStyle ) );

				font = mResourceScope->findFont( fontFamily ).get();
			}

			if ( font == nullptr && SystemFontResolver::isEnabled() ) {
				FontWeight resolvedWeight =
					weight != FontWeight::Normal
						? weight
						: ( ( fontStyle & Text::Bold ) ? FontWeight::Bold : FontWeight::Normal );
				FontDesc desc = SystemFontResolver::instance()->resolveFromNamesList(
					std::string{ names }, resolvedWeight, fontStyle & Text::Italic );
				if ( !desc.path.empty() ) {
					std::string family = desc.family;
					if ( fontStyle )
						family.append( "#" ).append( Text::styleFlagToString( fontStyle ) );

					if ( ( font = mResourceScope->findFont( family ).get() ) )
						return true;

					FontTrueTypePtr ttf =
						FontTrueType::New( family, desc.path, desc.faceIndex, *mResourceScope );
					if ( ttf && ttf->loaded() ) {
						font = ttf.get();
						Uint32 weightStyle = fontStyle & ( Text::Bold | Text::Italic );
						if ( weightStyle ) {
							Font* regular = mResourceScope->findFont( desc.family ).get();
							if ( regular && regular != font &&
								 regular->getType() == FontType::TTF ) {
								auto* regularFT = static_cast<FontTrueType*>( regular );
								if ( weightStyle == Text::Bold )
									regularFT->setBoldFont( ttf );
								else if ( weightStyle == Text::Italic )
									regularFT->setItalicFont( ttf );
								else
									regularFT->setBoldItalicFont( ttf );
							}
						}
					}
				}
			}

			return font != nullptr;
		},
		',' );

	return font;
}

std::string UISceneNode::getFontFamilyName( Font* font ) const {
	if ( nullptr == font )
		return "";

	auto authorFamilyIt = mFontFaceFamilies.find( font );
	if ( authorFamilyIt != mFontFaceFamilies.end() )
		return authorFamilyIt->second;

	return font->getName();
}

void UISceneNode::clearFontFaces() {
	if ( mFontFaces.empty() && mFontFaceAliases.empty() && mFontFaceFamilies.empty() )
		return;

	mFontFaceAliases.clear();
	mFontFaceFamilies.clear();
	if ( mRoot )
		mRoot->reloadFontFamily();

	for ( const FontPtr& font : mFontFaces )
		mResourceScope->eraseLocalFont( font.get() );

	mFontFaces.clear();
}

Font* UISceneNode::reevaluateFontStyle( Font* currentFont, Uint32 fontStyle,
										FontWeight weight ) const {
	if ( !currentFont )
		return nullptr;

	if ( currentFont->getType() != FontType::TTF )
		return nullptr;

	auto authorFamilyIt = mFontFaceFamilies.find( currentFont );
	auto* currentTrueTypeFont = static_cast<FontTrueType*>( currentFont );
	if ( authorFamilyIt == mFontFaceFamilies.end() ) {
		const Uint32 weightStyle = fontStyle & ( Text::Bold | Text::Italic );
		if ( ( weightStyle == Text::Bold && currentTrueTypeFont->getBoldFont() ) ||
			 ( weightStyle == Text::Italic && currentTrueTypeFont->getItalicFont() ) ||
			 ( weightStyle == ( Text::Bold | Text::Italic ) &&
			   currentTrueTypeFont->getBoldItalicFont() ) )
			return nullptr;
	}
	if ( authorFamilyIt == mFontFaceFamilies.end() && !SystemFontResolver::isEnabled() )
		return nullptr;

	std::string name =
		authorFamilyIt != mFontFaceFamilies.end() ? authorFamilyIt->second : currentFont->getName();
	size_t pos = name.find( '#' );
	if ( pos != std::string::npos )
		name = name.substr( 0, pos );

	Uint32 weightStyle = fontStyle & ( Text::Bold | Text::Italic );
	Font* newFont = getFontFromNamesList( name, weightStyle, weight );
	if ( newFont && newFont != currentFont )
		return newFont;

	return nullptr;
}

void UISceneNode::loadFontStyleVariants( Font* font, const std::string& family ) const {
	if ( !font || !SystemFontResolver::isEnabled() )
		return;
	if ( font->getType() != FontType::TTF )
		return;
	auto* ft = static_cast<FontTrueType*>( font );

	auto loadVariant = [this, family]( FontWeight weight, bool italic ) -> FontTrueTypePtr {
		Uint32 style = 0;
		if ( italic )
			style |= Text::Italic;
		if ( weight == FontWeight::Bold )
			style |= Text::Bold;
		std::string queryFamily = family;
		if ( style )
			queryFamily.append( "#" ).append( Text::styleFlagToString( style ) );
		FontPtr existingHandle = mResourceScope->findFont( queryFamily );
		Font* existing = existingHandle.get();
		if ( existing && existing->getType() == FontType::TTF )
			return std::static_pointer_cast<FontTrueType>( existingHandle );

		FontDesc desc = SystemFontResolver::instance()->resolveGeneric(
			SystemFontResolver::genericFamilyFromName( family ), weight, italic );
		if ( desc.path.empty() ) {
			FontQuery query;
			query.family = family;
			query.weight = weight;
			query.italic = italic;
			desc = SystemFontResolver::instance()->resolve( query );
		}
		if ( desc.path.empty() )
			return nullptr;

		FontTrueTypePtr ttf =
			FontTrueType::New( queryFamily, desc.path, desc.faceIndex, *mResourceScope );
		if ( !ttf || !ttf->loaded() ) {
			mResourceScope->eraseLocalFont( ttf.get() );
			return nullptr;
		}
		return ttf;
	};

	FontTrueTypePtr boldFont = loadVariant( FontWeight::Bold, false );
	if ( boldFont )
		ft->setBoldFont( boldFont );

	FontTrueTypePtr italicFont = loadVariant( FontWeight::Normal, true );
	if ( italicFont )
		ft->setItalicFont( italicFont );

	FontTrueTypePtr boldItalicFont = loadVariant( FontWeight::Bold, true );
	if ( boldItalicFont )
		ft->setBoldItalicFont( boldItalicFont );
}

void UISceneNode::loadHTMLBasicCSS() {
	UIWidgetCreator::loadHTMLBasicDefaults( mStyleSheet, String::hash( "html_defaults" ) );
}

void UISceneNode::loadHTMLBaseCSS() {
	// Load HTML defaults (idempotent - marker checks prevent duplicates)
	UIWidgetCreator::loadHTMLBaseDefaults( mStyleSheet, String::hash( "html_defaults" ) );
}

}} // namespace EE::UI
