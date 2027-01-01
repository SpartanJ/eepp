#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/network/cookiemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/doc/markdownhelper.hpp>
#include <eepp/ui/tools/htmlformatter.hpp>
#include <eepp/ui/uihtmlwidget.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uirichtext.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uiwebview.hpp>
#include <eepp/window/keycodes.hpp>

#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

#include <unordered_set>

namespace EE { namespace UI {

namespace {

const auto documentStyleMarker = String::hash( "webview_document_styles" );

class WebViewMarkdown {
  public:
	static bool isDocument( const URI& uri ) {
		if ( uri.getScheme() != "file" && !uri.getScheme().empty() )
			return false;
		const auto ext = FileSystem::fileExtension( uri.getPath() );
		return ext == "md" || ext == "markdown";
	}

	static std::string render( std::string_view source ) {
		std::string document = R"html(<html><head><style>
body { margin: 0; background-color: var(--list-back, light-dark(#fff, #20242b));
       color: var(--font, light-dark(#242933, #e5e9ef)); }
.markdown-content.webview-markdown-page { max-width: 880px; margin: 0 auto; padding: 20px 28px 32px; }
</style></head><body><main class="markdown-content webview-markdown-page">)html";
		document +=
			Doc::Markdown::toXHTML( source, Doc::Markdown::Dialect::GitHub,
									Doc::Markdown::NoHtmlBlocks | Doc::Markdown::NoHtmlSpans );
		document += "</main></body></html>";
		pugi::xml_document xml;
		if ( !xml.load_buffer( document.data(), document.size(),
							   pugi::parse_default | pugi::parse_ws_pcdata ) ) {
			document = Tools::HTMLFormatter::HTMLtoXML( document );
			if ( !xml.load_buffer( document.data(), document.size(),
								   pugi::parse_default | pugi::parse_ws_pcdata ) )
				return {};
		}

		auto html = xml.child( "html" );
		auto head = html.child( "head" );
		auto body = html.child( "body" );
		std::unordered_set<std::string> ids;
		std::string title;
		prepare( body, ids, title );
		if ( !title.empty() )
			head.append_child( "title" ).text().set( title.c_str() );

		struct Writer : pugi::xml_writer {
			std::string text;
			void write( const void* bytes, size_t size ) override {
				text.append( static_cast<const char*>( bytes ), size );
			}
		} out;
		html.print( out, "", pugi::format_raw );
		return std::move( out.text );
	}

  private:
	static void appendText( pugi::xml_node node, std::string& text ) {
		for ( auto child : node.children() ) {
			if ( child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata )
				text += child.value();
			else
				appendText( child, text );
		}
	}

	static std::string headingId( std::string_view text ) {
		std::string id;
		for ( const unsigned char c : text ) {
			if ( c >= 'A' && c <= 'Z' )
				id += static_cast<char>( c + ( 'a' - 'A' ) );
			else if ( c == ' ' || c == '\t' || c == '\n' )
				id += '-';
			else if ( ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || c >= 128 ||
					  c == '-' || c == '_' )
				id += static_cast<char>( c );
		}
		return id;
	}

	static void prepare( pugi::xml_node parent, std::unordered_set<std::string>& ids,
						 std::string& title ) {
		for ( auto node = parent.first_child(); node; ) {
			auto next = node.next_sibling();
			std::string_view tag( node.name() );
			const bool isImage = tag == "img";
			if ( tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' ) {
				std::string text;
				appendText( node, text );
				if ( title.empty() && !text.empty() )
					title = text;
				const auto base = headingId( String::trim( std::string_view( text ) ) );
				if ( !base.empty() ) {
					auto id = base;
					for ( size_t n = 1; !ids.insert( id ).second; ++n )
						id = base + "-" + std::to_string( n );
					node.append_attribute( "id" ) = id.c_str();
				}
			} else if ( isImage ) {
				// Keep local images. External images are links so local Markdown never fetches
				// them in the background when opened as an offline document.
				const char* src = node.attribute( "src" ).value();
				URI uri( src );
				if ( !uri.getScheme().empty() || !uri.getAuthority().empty() ) {
					if ( uri.getScheme() == "http" || uri.getScheme() == "https" ) {
						auto link = parent.insert_child_before( "a", node );
						link.append_attribute( "href" ) = src;
						link.text().set( node.attribute( "alt" ).as_string( src ) );
					}
					parent.remove_child( node );
				}
			}
			if ( !isImage )
				prepare( node, ids, title );
			node = next;
		}
	}
};

} // namespace

class UIWebViewDocumentContainer : public UILinearLayout {
  public:
	static UIWebViewDocumentContainer* New() { return eeNew( UIWebViewDocumentContainer, () ); }

	void clearDocumentChildren() { childDeleteAll(); }

  protected:
	UIWebViewDocumentContainer() : UILinearLayout( "webview::doc", UIOrientation::Vertical ) {}
};

static void expandDocumentContentExtent( Node* node, Vector2f offset, Sizef& extent,
										 bool hasClip = false,
										 const Sizef& clipExtent = Sizef::Zero ) {
	if ( !node || node->isClosing() || !node->isVisible() )
		return;

	Vector2f childOffset( offset );
	bool childHasClip = hasClip;
	Sizef childClipExtent = clipExtent;
	if ( node->isWidget() ) {
		UIWidget* widget = node->asType<UIWidget>();
		childOffset += widget->getPixelsPosition();
		Sizef size = widget->fitMinMaxSizePx( widget->getPixelsSize() );
		Float right = childOffset.x + size.getWidth();
		Float bottom = childOffset.y + size.getHeight();
		if ( hasClip ) {
			right = eemin( right, clipExtent.getWidth() );
			bottom = eemin( bottom, clipExtent.getHeight() );
		}
		if ( widget->getLayoutWidthPolicy() != SizePolicy::MatchParent )
			extent.x = eemax( extent.x, right );
		if ( widget->getLayoutHeightPolicy() != SizePolicy::MatchParent )
			extent.y = eemax( extent.y, bottom );

		if ( widget->getClipType() != ClipType::None ) {
			Float clipRight = childOffset.x + widget->getPixelsSize().getWidth();
			Float clipBottom = childOffset.y + widget->getPixelsSize().getHeight();
			if ( hasClip ) {
				clipRight = eemin( clipRight, clipExtent.getWidth() );
				clipBottom = eemin( clipBottom, clipExtent.getHeight() );
			}
			childClipExtent = Sizef( clipRight, clipBottom );
			childHasClip = true;
		}
	}

	Node* child = node->getFirstChild();
	while ( child ) {
		expandDocumentContentExtent( child, childOffset, extent, childHasClip, childClipExtent );
		child = child->getNextNode();
	}
}
static void expandWidgetContentExtent( UIWidget* widget, const Vector2f& offset, Sizef& extent ) {
	if ( !widget || widget->isClosing() )
		return;

	const Vector2f position = offset + widget->getPixelsPosition();
	Sizef size = widget->fitMinMaxSizePx( widget->getPixelsSize() );
	if ( widget->getLayoutWidthPolicy() != SizePolicy::MatchParent )
		extent.x = eemax( extent.x, position.x + size.getWidth() );
	if ( widget->getLayoutHeightPolicy() != SizePolicy::MatchParent )
		extent.y = eemax( extent.y, position.y + size.getHeight() );
}

static bool syncWidgetDocumentPixelsSize( UIWidget* widget, const Sizef& size ) {
	if ( !widget || widget->isClosing() || size == widget->getPixelsSize() )
		return false;

	widget->setPixelsSize( size );
	return true;
}

static Sizef computeDocumentContentExtent( UIWidget* container, const Sizef& viewport ) {
	Sizef extent( viewport.getWidth(), viewport.getHeight() );
	if ( !container )
		return extent;

	if ( auto htmlNode = container->findByType( UI_TYPE_HTML_HTML ) ) {
		UIWidget* html = htmlNode->asType<UIWidget>();
		expandWidgetContentExtent( html, Vector2f::Zero, extent );
	}

	if ( auto bodyNode = container->findByType( UI_TYPE_HTML_BODY ) ) {
		UIWidget* body = bodyNode->asType<UIWidget>();
		expandWidgetContentExtent( body, Vector2f::Zero, extent );
		expandDocumentContentExtent( body, container->getPixelsPosition(), extent );
	}

	return extent;
}

static void resetViewportDependentDocumentWidths( UIWidget* container ) {
	if ( !container )
		return;

	auto nodes = container->findAllByType( UI_TYPE_HTML_WIDGET );
	for ( Node* node : nodes ) {
		if ( node == container || !node->isWidget() )
			continue;

		UIWidget* widget = node->asType<UIWidget>();
		Node* parent = widget->getParent();
		UIWidget* parentWidget =
			parent && parent->isWidget() ? parent->asType<UIWidget>() : nullptr;
		if ( !parentWidget )
			continue;

		bool normalFlow = true;
		Rectf margin = widget->getLayoutPixelsMargin();
		if ( widget->isType( UI_TYPE_HTML_WIDGET ) ) {
			auto* htmlWidget = widget->asType<UIHTMLWidget>();
			normalFlow = !htmlWidget->isOutOfFlow();
			margin = htmlWidget->resolveUsedMargins().value;
		}

		if ( normalFlow ) {
			widget->invalidateIntrinsicSize();
		}
	}
}

Sizef UIWebView::getDocumentViewportPixelsSize() const {
	Sizef viewport = getPixelsSize();
	const Rectf& padding = getPixelsPadding();
	viewport.x -= padding.Left + padding.Right;
	viewport.y -= padding.Top + padding.Bottom;

	if ( getViewType() == ScrollViewType::Outside ) {
		if ( getVerticalScrollBar()->isVisible() )
			viewport.x -= getVerticalScrollBar()->getPixelsSize().getWidth();
		if ( getHorizontalScrollBar()->isVisible() )
			viewport.y -= getHorizontalScrollBar()->getPixelsSize().getHeight();
	}

	viewport.x = eemax( 0.f, viewport.x );
	viewport.y = eemax( 0.f, viewport.y );
	return viewport;
}

UIWebView* UIWebView::New() {
	return eeNew( UIWebView, () );
}

UIWebView::UIWebView() : UIScrollView( "webview" ) {
	mFlags |= UI_LOADS_ITS_CHILDREN;
	mTextSelectionController.setHost( this );
	mNavigationLoadState = std::make_shared<NavigationLoadState>();
	mNavigationLoadState->owner = this;

	mDocumentLayout = UILinearLayout::NewVerticalWidthMatchParent( "webview::document_layout" );
	mDocumentLayout->setClipType( ClipType::None );
	mDocumentLayout->setFlags( UI_OWNS_CHILDREN_POSITION );
	mDocumentLayout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	mDocumentLayout->setParent( this );

	mDocumentScene = UISceneNode::New();
	std::weak_ptr<NavigationLoadState> loadState( mNavigationLoadState );
	mDocumentScene->setNavigationInterceptorCb( [loadState]( const NavigationRequest& request ) {
		auto locked = loadState.lock();
		if ( !locked || !locked->alive || locked->owner == nullptr )
			return true;
		UIWebView* self = locked->owner;
		UISceneNode* docScene = self->getDocumentSceneNode();
		if ( !docScene )
			return true;
		URI uri = docScene->solveRelativePath( request.uri );
		if ( self->mLocalMarkdownEnabled && request.uri.getPath().empty() &&
			 request.uri.getScheme().empty() && !request.uri.getFragment().empty() ) {
			uri = self->getCurrentURI();
			uri.setFragment( request.uri.getFragment() );
		}
		const bool requestNewTab = request.target == NavigationRequest::Target::NewTab ||
								   ( request.mouseButtons & EE_BUTTON_MMASK ) ||
								   ( ( request.mouseButtons & EE_BUTTON_LMASK ) &&
									 ( request.modifiers & KeyMod::getDefaultModifier() ) );
		// The links of a web page can't open what the page itself can't load.
		if ( uri.getScheme() == "file" ? !UISceneNode::canLoadFiles( docScene->getDocumentURI() )
									   : ( !WebResourceCache::isHTTP( uri ) &&
										   WebResourceCache::isHTTP( docScene->getDocumentURI() ) &&
										   docScene->getWebResourceCache()->canFetch( uri ) ) ) {
			NavigationEvent blocked( self, Event::OnNavigationError, uri, false,
									 "A web page can't open this address" );
			self->sendEvent( &blocked );
			return true;
		}
		if ( requestNewTab ) {
			LinkOpenEvent event( self, uri );
			self->sendEvent( &event );
			if ( event.handled )
				return true;
		}
		self->loadURI( uri, request.method != "GET", request.method, request.body,
					   request.extraHeaders );
		return true;
	} );
	mDocumentScene->setFollowParentSize( false );
	mDocumentScene->setVisibleBoundsNode( mContainer );
	mDocumentScene->setParent( mDocumentLayout );

	mDocContainer = UIWebViewDocumentContainer::New();
	mDocContainer->setClipType( ClipType::None );
	mDocContainer->setFlags( UI_OWNS_CHILDREN_POSITION );
	mDocContainer->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::WrapContent );
	mDocContainer->setParent( mDocumentScene->getRoot() );
	mDocContainer->setBackgroundColor( Color::White );
	mTextSelectionController.setSelectionRoot( mDocContainer );
	mScrollContainerSizeChangeCb = mContainer->on( Event::OnSizeChange, [this]( const Event* ) {
		onDocumentViewportGeometryChanged();
		updateScroll();
	} );
	mVerticalScrollVisibleChangeCb = mVScroll->on(
		Event::OnVisibleChange, [this]( const Event* ) { onDocumentViewportGeometryChanged(); } );
	mHorizontalScrollVisibleChangeCb = mHScroll->on(
		Event::OnVisibleChange, [this]( const Event* ) { onDocumentViewportGeometryChanged(); } );
	mStyleSheetDefaultMarker = String::hash( "html_defaults" );
}

UIWebView::~UIWebView() {
	mTextSelectionController.onDocumentWillChange();
	if ( mNavigationLoadState ) {
		mNavigationLoadState->alive = false;
		mNavigationLoadState->owner = nullptr;
		mNavigationLoadState->generation++;
	}
	if ( mDocumentScene )
		mDocumentScene->invalidateAsyncResourceLoads();
}

Uint32 UIWebView::getType() const {
	return UI_TYPE_WEBVIEW;
}

bool UIWebView::isType( const Uint32& type ) const {
	return UIWebView::getType() == type || UIScrollView::isType( type );
}

UITextSelectionController* UIWebView::getTextSelectionController() {
	return &mTextSelectionController;
}

const UITextSelectionController* UIWebView::getTextSelectionController() const {
	return &mTextSelectionController;
}

void UIWebView::loadFromXmlNode( const pugi::xml_node& node ) {
	UIScrollView::loadFromXmlNode( node );
	for ( auto child : node.children() ) {
		if ( !String::iequals( child.name(), "html" ) )
			continue;
		struct HTMLWriter : pugi::xml_writer {
			std::string data;

			void write( const void* buffer, size_t size ) override {
				data.append( static_cast<const char*>( buffer ), size );
			}
		};
		HTMLWriter writer;
		child.print( writer, "", pugi::format_raw );
		const Uint64 generation = beginNavigationLoad();
		mIsLoading = true;
		mTitle.clear();
		URI uri = getUISceneNode()->getURI();
		NavigationEvent event( this, Event::OnNavigationStarted, uri, true );
		sendEvent( &event );
		// This subtree is already XML. Re-parsing it as HTML would turn CSS CDATA into raw text
		// and leave escaped entities in style/script elements undecoded.
		loadDocumentData( std::move( uri ), std::move( writer.data ), generation, true );
		return;
	}
}

Uint32 UIWebView::onKeyDown( const KeyEvent& event ) {
	if ( mTextSelectionController.onKeyDown( event ) )
		return 1;
	return UIScrollView::onKeyDown( event );
}

Uint32 UIWebView::onMessage( const NodeMessage* message ) {
	if ( message->getMsg() == NodeMessage::MouseUp &&
		 mTextSelectionController.onMouseUpMessage( message ) )
		return 1;
	return UIScrollView::onMessage( message );
}

void UIWebView::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UIScrollView::onPixelDensityChange( oldDensity, newDensity );
	onSizeChange();
}

void UIWebView::onSizeChange() {
	UIScrollView::onSizeChange();
	onDocumentViewportGeometryChanged();
}

void UIWebView::updateHTMLMinHeight( UIHTMLHtml* html, UIHTMLBody* body ) {
	Sizef viewport = mDocumentScene ? mDocumentScene->getViewportPixelsSize() : getPixelsSize();
	const Float h = PixelDensity::pxToDp( viewport.getHeight() );
	const Rectf bodyMargin = body->getLayoutPixelsMargin();
	const Float bodyMarginHeight = PixelDensity::pxToDp( bodyMargin.Top + bodyMargin.Bottom );
	html->setMinHeight( h );
	body->setPixelsWidth( viewport.getWidth() );
	body->setDocumentViewportMinHeight( eemax( 0.f, h - bodyMarginHeight ) );
	html->setPixelsSize( viewport );
}

void UIWebView::onSceneChange() {
	UIScrollView::onSceneChange();
	if ( mDocumentScene )
		mDocumentScene->initializeEmbeddedFromHost( getUISceneNode() );
}

void UIWebView::scheduledUpdate( const Time& time ) {
	UITouchDraggableWidget::scheduledUpdate( time );
	if ( mDocumentScene ) {
		mDocumentScene->update( time );
		updateDocumentMetricsIfNeeded();
		mWebResourceCachePruneElapsed += time;
		if ( mWebResourceCachePruneElapsed >= Seconds( 1 ) ) {
			mWebResourceCachePruneElapsed = Time::Zero;
			if ( const auto& cache = mDocumentScene->getWebResourceCache() )
				cache->prune();
		}
	}
	// Keep dragging across the embedded document scene and over gaps without text events.
	mTextSelectionController.updateSelectionDrag();
}

void UIWebView::onScrollViewSizeChange( const Event* event ) {
	UIScrollView::onScrollViewSizeChange( event );
	onDocumentViewportGeometryChanged();
}

void UIWebView::loadURI( URI uri ) {
	loadURI( uri, false, "GET", {}, {} );
}

void UIWebView::loadURI( URI uri, bool isHistoryNav ) {
	loadURI( uri, isHistoryNav, "GET", {}, {} );
}

void UIWebView::loadURI( URI uri, const std::string& method, const std::string& body,
						 const Http::Request::FieldTable& headers ) {
	loadURI( uri, false, method, body, headers );
}

void UIWebView::loadURI( URI uri, bool isHistoryNav, const std::string& method,
						 const std::string& body, const Http::Request::FieldTable& headers ) {
	Uint64 generation = beginNavigationLoad();
	mIsLoading = true;
	mTitle.clear();

	if ( !isHistoryNav )
		pushHistory( uri );

	NavigationEvent ev( this, Event::OnNavigationStarted, uri, true );
	sendEvent( &ev );

	const bool isLocal = uri.getScheme() == "file" || uri.getScheme().empty();
	if ( !isLocal && canFetchDocument( uri ) ) {
		loadDocumentAsync( uri, method, body, headers );
	} else {
		std::string data;
		if ( isLocal ) {
			std::string path = uri.getScheme() == "file"
								   ? uri.getFSPath()
								   : ( uri.getPath().empty() ? uri.toString() : uri.getPath() );
			if ( path.empty() )
				path = uri.toString();
			FileSystem::fileGet( path, data );
		}
		if ( mLocalMarkdownEnabled && WebViewMarkdown::isDocument( uri ) && !data.empty() ) {
			loadDocumentData( uri, WebViewMarkdown::render( data ), generation, true );
		} else {
			loadDocumentData( uri, std::move( data ), generation );
		}
	}
}

bool UIWebView::canFetchDocument( const URI& uri ) const {
	const UISceneNode* scene = getDocumentSceneNode();
	return WebResourceCache::isHTTP( uri ) || ( scene && scene->getWebResourceCache() &&
												scene->getWebResourceCache()->canFetch( uri ) );
}

Uint64 UIWebView::beginNavigationLoad() {
	mNavigationGeneration++;
	if ( mNavigationLoadState )
		mNavigationLoadState->generation = mNavigationGeneration;
	if ( mDocumentScene )
		mDocumentScene->invalidateAsyncResourceLoads();
	return mNavigationGeneration;
}

bool UIWebView::isNavigationLoadCurrent( Uint64 generation ) const {
	return mNavigationLoadState && mNavigationLoadState->alive &&
		   mNavigationLoadState->generation == generation && mNavigationGeneration == generation;
}

UIWebView* UIWebView::resolveNavigationLoad( const std::weak_ptr<NavigationLoadState>& state,
											 Uint64 generation ) {
	auto locked = state.lock();
	if ( !locked || !locked->alive || locked->generation != generation )
		return nullptr;
	return locked->owner;
}

void UIWebView::loadDocumentAsync( const URI& url, const std::string& method,
								   const std::string& body,
								   const Http::Request::FieldTable& headers ) {
	Uint64 generation = mNavigationGeneration;
	std::weak_ptr<NavigationLoadState> loadState( mNavigationLoadState );
	auto ui = getDocumentSceneNode();
	if ( !ui ) {
		mIsLoading = false;
		return;
	}

	auto reqHeaders = headers;
	if ( !mUserAgent.empty() )
		reqHeaders["User-Agent"] = mUserAgent;

	WebResourceRequest request;
	request.uri = url;
	request.kind = WebResourceKind::Document;
	request.method = method == "POST" ? Http::Request::Method::Post : Http::Request::Method::Get;
	request.headers = std::move( reqHeaders );
	request.body = body;
	request.timeout = mDefaultTimeout;
	auto resourceState = ui->getAsyncResourceLoadState();
	const Uint64 resourceGeneration = resourceState->generation.load( std::memory_order_acquire );
	ui->requestWebResource(
		std::move( request ), [loadState, generation, url, resourceState,
							   resourceGeneration]( const WebResourceResult& result ) {
			// It completes on a worker: the view and the listeners of its events belong to the main
			// thread.
			UISceneNode::runAsyncResourceOnMainThread(
				resourceState, resourceGeneration,
				[loadState, generation, url,
				 data = result.success ? result.data : std::shared_ptr<const std::string>{},
				 error = result.error]( UISceneNode* ) {
					UIWebView* self = resolveNavigationLoad( loadState, generation );
					if ( !self )
						return;
					if ( data ) {
						self->loadDocumentData( url, *data, generation );
					} else if ( self->isNavigationLoadCurrent( generation ) ) {
						self->mIsLoading = false;
						NavigationEvent ev( self, Event::OnNavigationError, url, false, error );
						self->sendEvent( &ev );
					}
				} );
		} );
}

void UIWebView::loadDocumentData( URI url, std::string data ) {
	loadDocumentData( std::move( url ), std::move( data ), mNavigationGeneration );
}

void UIWebView::loadDocumentData( URI url, std::string data, Uint64 generation ) {
	loadDocumentData( std::move( url ), std::move( data ), generation, false );
}

void UIWebView::loadDocumentData( URI url, std::string data, Uint64 generation,
								  bool documentIsXML ) {
	if ( !isNavigationLoadCurrent( generation ) )
		return;

	if ( data.empty() ) {
		if ( isNavigationLoadCurrent( generation ) )
			mIsLoading = false;
		NavigationEvent ev( this, Event::OnNavigationError, url, false, "Empty response body" );
		sendEvent( &ev );
		return;
	}

	std::weak_ptr<NavigationLoadState> loadState( mNavigationLoadState );
	ensureMainThread( [loadState, generation, url = std::move( url ), data = std::move( data ),
					   documentIsXML]() mutable {
		UIWebView* self = resolveNavigationLoad( loadState, generation );
		if ( !self )
			return;

		auto ui = self->getDocumentSceneNode();
		if ( !ui || !self->isNavigationLoadCurrent( generation ) )
			return;

		self->getVerticalScrollBar()->setValue( 0 );
		self->getHorizontalScrollBar()->setValue( 0 );
		self->mTextSelectionController.onDocumentWillChange();
		static_cast<UIWebViewDocumentContainer*>( self->mDocContainer )->clearDocumentChildren();
		ui->invalidateAsyncResourceLoads();
		// The previous document remains active while its replacement is downloading. Advance the
		// cache generation only now, after that document has been detached, so late updates from
		// the visible document cannot lease resources as if they belonged to its replacement.
		ui->beginDocumentNavigation( url );
		ui->clearFontFaces();
		ui->getStyleSheet().removeAllWithoutMarker( self->mStyleSheetDefaultMarker );
		if ( self->mDocumentStyleSheet )
			ui->combineStyleSheet( *self->mDocumentStyleSheet, false );
		ui->setURIFromURL( url );

		std::string documentXML =
			documentIsXML ? std::move( data ) : Tools::HTMLFormatter::HTMLtoXML( data );
		pugi::xml_document metadataDocument;
		if ( metadataDocument.load_string( documentXML.c_str() ) ) {
			self->mTitle = String::trim( std::string_view(
				metadataDocument.child( "html" ).child( "head" ).child( "title" ).child_value() ) );
		} else {
			self->mTitle.clear();
		}
		auto hash = String::hash( url.toString() );
		ui->loadLayoutFromString( documentXML, self->mDocContainer, hash );
		self->mTextSelectionController.onDocumentChanged();

		if ( !self->isNavigationLoadCurrent( generation ) )
			return;
		self->mIsLoading = false;
		if ( self->mLocalMarkdownEnabled && WebViewMarkdown::isDocument( url ) &&
			 !url.getFragment().empty() ) {
			self->markDocumentExtentDirty( LayoutInvalidation::Document );
			self->updateDocumentMetricsIfNeeded();
			if ( auto* anchor = ui->find( url.getFragment() );
				 anchor && self->mScrollView && self->mScrollView->isParentOf( anchor ) ) {
				// A fragment should put the heading at the top, not just reveal it at the bottom.
				const auto start = self->mScrollView->convertToNodeSpace(
					anchor->convertToWorldSpace( Vector2f::Zero ) );
				auto position = self->getScrollControllerPosition();
				position.y = eeclamp( start.y, 0.f, self->getScrollControllerMaxPosition().y );
				self->setScrollControllerPosition( position );
			}
		}
		NavigationEvent ev( self, (Uint32)Event::OnNavigationCompleted, url, true );
		self->sendEvent( &ev );
		TitleEvent titleEvent( self, self->mTitle );
		self->sendEvent( &titleEvent );
		self->markDocumentExtentDirty( LayoutInvalidation::Document );
		self->updateDocumentMetricsIfNeeded();

		FaviconEvent cleared( self );
		self->sendEvent( &cleared );
		if ( !self->isNavigationLoadCurrent( generation ) )
			return;
		for ( auto link : metadataDocument.child( "html" ).child( "head" ).children( "link" ) ) {
			std::string_view tokens( link.attribute( "rel" ).value() );
			bool isIcon = false;
			while ( !tokens.empty() ) {
				const size_t start = tokens.find_first_not_of( " \t\r\n\f" );
				if ( start == std::string_view::npos )
					break;
				tokens.remove_prefix( start );
				const size_t end = tokens.find_first_of( " \t\r\n\f" );
				if ( String::iequals( tokens.substr( 0, end ), "icon" ) ) {
					isIcon = true;
					break;
				}
				if ( end == std::string_view::npos )
					break;
				tokens.remove_prefix( end );
			}
			const char* href = link.attribute( "href" ).value();
			if ( !isIcon || !*href )
				continue;
			WebResourceRequest request;
			request.uri = ui->solveRelativePath( URI( href ) );
			request.kind = WebResourceKind::Image;
			request.timeout = self->mDefaultTimeout;
			ui->requestWebTexture( std::move( request ),
								   [loadState, generation]( const WebResourceResult& result ) {
									   auto* view = resolveNavigationLoad( loadState, generation );
									   if ( !view || !result.success || !result.texture )
										   return;
									   FaviconEvent iconEvent( view, result.texture );
									   view->sendEvent( &iconEvent );
								   } );
			break;
		}
	} );
}

void UIWebView::onDocumentViewportGeometryChanged() {
	markDocumentExtentDirty( toLayoutInvalidationFlags( LayoutInvalidationReason::Viewport ) );
}

void UIWebView::updateHTMLMinHeightForDocument() {
	auto ui = getDocumentSceneNode();
	if ( !ui )
		return;

	auto htmlNode = ui->findByType( UI_TYPE_HTML_HTML );
	auto bodyNode = ui->findByType( UI_TYPE_HTML_BODY );
	if ( htmlNode && bodyNode ) {
		auto html = htmlNode->asType<UIHTMLHtml>();
		auto body = bodyNode->asType<UIHTMLBody>();
		updateHTMLMinHeight( html, body );
	}
}

void UIWebView::pushHistory( const URI& url ) {
	if ( mHistoryIndex >= 0 && mHistoryIndex < static_cast<int>( mHistory.size() ) - 1 )
		mHistory.resize( mHistoryIndex + 1 );

	if ( mHistory.empty() || mHistory.back().toString() != url.toString() ) {
		mHistory.push_back( url );
		mHistoryIndex = static_cast<int>( mHistory.size() ) - 1;
	}
}

void UIWebView::goHistoryBack() {
	if ( canGoBack() )
		navigateToHistoryIndex( mHistoryIndex - 1 );
}

void UIWebView::goHistoryForward() {
	if ( canGoForward() )
		navigateToHistoryIndex( mHistoryIndex + 1 );
}

void UIWebView::refresh() {
	navigateToHistoryIndex( mHistoryIndex );
}

bool UIWebView::canGoBack() const {
	return mHistoryIndex > 0;
}

bool UIWebView::canGoForward() const {
	return mHistoryIndex < static_cast<int>( mHistory.size() ) - 1;
}

const std::vector<URI>& UIWebView::getHistory() const {
	return mHistory;
}

int UIWebView::getHistoryIndex() const {
	return mHistoryIndex;
}

const URI& UIWebView::getCurrentURI() const {
	static URI empty;
	return mHistoryIndex >= 0 && mHistoryIndex < static_cast<int>( mHistory.size() )
			   ? mHistory[mHistoryIndex]
			   : empty;
}

void UIWebView::reload() {
	if ( mHistoryIndex >= 0 && mHistoryIndex < static_cast<int>( mHistory.size() ) )
		loadURI( mHistory[mHistoryIndex] );
}

UIWidget* UIWebView::getDocumentContainer() const {
	return mDocContainer;
}

UISceneNode* UIWebView::getDocumentSceneNode() const {
	return mDocumentScene;
}

const WebResourceCachePtr& UIWebView::getWebResourceCache() const {
	return mDocumentScene->getWebResourceCache();
}

UIWebView* UIWebView::setWebResourceCache( WebResourceCachePtr cache, CachePartitionId partition ) {
	if ( mDocumentScene )
		mDocumentScene->setWebResourceCache( std::move( cache ), partition );
	return this;
}

UIWebView* UIWebView::setCookieManager( std::shared_ptr<CookieManager> manager ) {
	if ( mDocumentScene )
		mDocumentScene->setCookieManager( std::move( manager ) );
	return this;
}

bool UIWebView::updateDocumentViewportMetrics() {
	if ( !mDocumentScene || !mDocumentLayout || !mDocContainer || mUpdatingDocumentViewportMetrics )
		return false;

	mUpdatingDocumentViewportMetrics = true;

	Sizef viewport = getDocumentViewportPixelsSize();
	bool changed = viewport != Sizef::Zero && viewport != mDocumentScene->getViewportPixelsSize();

	if ( viewport != Sizef::Zero ) {
		mDocumentScene->setViewportPixelsSize( viewport );
		mDocumentScene->setLayoutViewportPixelsSize( viewport );
	}

	if ( mDocumentLayout->getPixelsSize() == Sizef::Zero && viewport != Sizef::Zero )
		mDocumentLayout->setPixelsSize( viewport );

	mUpdatingDocumentViewportMetrics = false;
	return changed;
}

void UIWebView::markDocumentExtentDirty( LayoutInvalidationFlags reasons ) {
	mDocumentExtentDirty = true;
	mDocumentExtentDirtyReasons |= reasons;
}

void UIWebView::updateDocumentMetricsIfNeeded() {
	if ( !mDocumentScene || !mDocumentLayout || !mDocContainer || mUpdatingDocumentContentExtent ||
		 !mDocumentExtentDirty )
		return;

	mUpdatingDocumentContentExtent = true;
	LayoutInvalidationFlags requestedReasons = mDocumentExtentDirtyReasons;
	mDocumentExtentDirty = false;
	mDocumentExtentDirtyReasons = 0;
	bool viewportChanged = !mUpdatingDocumentViewportMetrics && updateDocumentViewportMetrics();

	Sizef viewport = mDocumentScene->getViewportPixelsSize();
	if ( viewport == Sizef::Zero )
		viewport = mContainer ? mContainer->getPixelsSize() : getPixelsSize();

	const bool documentReset =
		requestedReasons & toLayoutInvalidationFlags( LayoutInvalidationReason::DocumentExtent );
	if ( !viewportChanged && !documentReset ) {
		mUpdatingDocumentContentExtent = false;
		return;
	}

	if ( viewportChanged || documentReset ) {
		updateHTMLMinHeightForDocument();
		if ( mDocContainer->isLayout() )
			mDocContainer->asType<UILayout>()->setLayoutDirty( LayoutInvalidation::Document );
		if ( auto htmlNode = mDocumentScene->findByType( UI_TYPE_HTML_HTML ) ) {
			if ( htmlNode->isWidget() )
				resetViewportDependentDocumentWidths( htmlNode->asType<UIWidget>() );
			if ( htmlNode->isLayout() )
				htmlNode->asType<UILayout>()->setLayoutDirty( LayoutInvalidation::Document );
		}
	}

	mDocumentScene->flushDirtyStyleAndLayout();

	auto applyDocumentExtent = [&]() {
		Sizef extent = computeDocumentContentExtent( mDocContainer, viewport );
		bool extentChanged = extent != Sizef::Zero && extent != mDocumentLayout->getPixelsSize();
		if ( extentChanged ) {
			mDocumentLayout->setPixelsSize( extent );
			mDocumentScene->setPixelsSize( extent );
			containerUpdate();
			updateScroll();
		}
		syncWidgetDocumentPixelsSize( mDocContainer, extent );
		return extentChanged;
	};

	if ( applyDocumentExtent() ) {
		mDocumentScene->flushDirtyStyleAndLayout();
		applyDocumentExtent();
	}

	mUpdatingDocumentContentExtent = false;
}

void UIWebView::setStyleSheetDefaultMarker( Uint32 marker ) {
	mStyleSheetDefaultMarker = marker;
}

void UIWebView::setDocumentStyleSheet( const CSS::StyleSheet& styles ) {
	auto sheet = std::make_unique<CSS::StyleSheet>();
	UnorderedMap<const CSS::MediaQueryList*, CSS::MediaQueryList::ptr> mediaQueries;
	for ( const auto& style : styles.getStyles() ) {
		CSS::MediaQueryList::ptr media;
		if ( const auto& query = style->getMediaQueryList() ) {
			auto& copy = mediaQueries[query.get()];
			if ( !copy ) {
				copy = std::make_shared<CSS::MediaQueryList>( *query );
				copy->setMarker( documentStyleMarker );
			}
			media = copy;
		}
		sheet->addStyle( std::make_shared<CSS::StyleSheetStyle>( style->getSelector().getName(),
																 style->getProperties(),
																 style->getVariables(), media ) );
	}
	for ( const auto& [name, keyframes] : styles.getKeyframes() )
		sheet->addKeyframes( keyframes );
	sheet->setMarker( documentStyleMarker );
	mDocumentScene->getStyleSheet().removeAllWithMarker( documentStyleMarker );
	mDocumentStyleSheet = std::move( sheet );
	mDocumentScene->combineStyleSheet( *mDocumentStyleSheet, true );
	refreshDocumentLayout();
}

void UIWebView::setUserAgent( const std::string& userAgent ) {
	mUserAgent = userAgent;
}

const std::string& UIWebView::getUserAgent() const {
	return mUserAgent;
}

void UIWebView::setDefaultTimeout( const Time& timeout ) {
	mDefaultTimeout = timeout;
}

void UIWebView::refreshDocumentLayout() {
	invalidateDocumentLayout( LayoutInvalidation::Document |
							  toLayoutInvalidationFlags( LayoutInvalidationReason::Style ) );
}

void UIWebView::invalidateDocumentLayout( LayoutInvalidationFlags reasons ) {
	bool docExtent =
		reasons & ( toLayoutInvalidationFlags( LayoutInvalidationReason::DocumentExtent ) |
					toLayoutInvalidationFlags( LayoutInvalidationReason::Viewport ) );
	if ( docExtent ) {
		markDocumentExtentDirty( reasons );
	}
	if ( mDocContainer && mDocContainer->isLayout() )
		mDocContainer->asType<UILayout>()->setLayoutDirty( reasons );
}

void UIWebView::navigateToHistoryIndex( int index ) {
	mHistoryIndex = index;
	loadURI( mHistory[mHistoryIndex], true );
}

Uint32 UIWebView::onNavigationStarted( std::function<void( const URI& )> cb ) {
	return on( Event::OnNavigationStarted,
			   [cb]( const Event* e ) { cb( static_cast<const NavigationEvent*>( e )->uri ); } );
}

Uint32 UIWebView::onNavigationCompleted( std::function<void( const URI& )> cb ) {
	return on( Event::OnNavigationCompleted,
			   [cb]( const Event* e ) { cb( static_cast<const NavigationEvent*>( e )->uri ); } );
}

Uint32 UIWebView::onNavigationError( std::function<void( const URI&, const std::string& )> cb ) {
	return on( Event::OnNavigationError, [cb]( const Event* e ) {
		auto ne = static_cast<const NavigationEvent*>( e );
		cb( ne->uri, ne->error );
	} );
}

Uint32 UIWebView::onTitleChanged( std::function<void( const std::string& )> cb ) {
	return on( Event::OnTitleChanged,
			   [cb]( const Event* e ) { cb( static_cast<const TitleEvent*>( e )->title ); } );
}

}} // namespace EE::UI
