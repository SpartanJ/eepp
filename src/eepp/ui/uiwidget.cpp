#include <algorithm>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/network/uri.hpp>
#include <eepp/scene/actions/actions.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/ui/accessibility/accessibilitymanager.hpp>
#include <eepp/ui/accessibility/accessibilitywidgetresolver.hpp>
#include <eepp/ui/css/shorthanddefinition.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/css/stylesheetproperty.hpp>
#include <eepp/ui/css/stylesheetpropertyanimation.hpp>
#include <eepp/ui/css/stylesheetselector.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/css/transitiondefinition.hpp>
#include <eepp/ui/uiborderdrawable.hpp>
#include <eepp/ui/uieventdispatcher.hpp>
#include <eepp/ui/uihtmlwidget.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uitooltip.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/ui/widgetcommandexecuter.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/window.hpp>
#include <optional>

#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

using namespace EE::Window;

namespace EE { namespace UI {

// Allocated only for widgets that set accessibility metadata. The one-byte fields are grouped
// after the strings: 136 bytes instead of 144 with the role first (x86_64 libstdc++).
struct AccessibilityProperties {
	String label;
	String description;
	std::string labelledBy;
	std::string describedBy;
	AccessibilityRole role{ AccessibilityRole::None };
	AccessibilityLive live{ AccessibilityLive::Off };
	bool roleSet{ false };
	bool hidden{ false };
};

KeyBindings* UIWidget::getOwnKeyBindings() {
	auto* executer = dynamic_cast<WidgetCommandExecuter*>( this );
	return executer ? &executer->getKeyBindings() : nullptr;
}

URI UIWidget::resolveURI( URI uri ) const {
	UISceneNode* scene = getUISceneNode();
	// A scene can be inside of another, as the document of a web view is: don't leave this one.
	for ( const Node* parent = getParent(); parent && parent != scene;
		  parent = parent->getParent() ) {
		if ( parent->isWidget() )
			return static_cast<const UIWidget*>( parent )->resolveURI( std::move( uri ) );
	}
	return scene && !scene->getURI().empty() ? scene->solveRelativePath( std::move( uri ) ) : uri;
}

URI UIWidget::getDocumentURI() const {
	UISceneNode* scene = getUISceneNode();
	for ( const Node* parent = getParent(); parent && parent != scene;
		  parent = parent->getParent() ) {
		if ( parent->isWidget() )
			return static_cast<const UIWidget*>( parent )->getDocumentURI();
	}
	return scene ? scene->getDocumentURI() : URI{};
}

// A document can be inside of another: what it loads needs the permission of both.
bool UIWidget::canRequestResource( const URI& uri ) const {
	const UISceneNode* scene = getUISceneNode();
	return scene && scene->canRequestResource( uri ) &&
		   scene->canRequestResource( uri, getDocumentURI() );
}

bool UIWidget::canLoadFiles() const {
	const UISceneNode* scene = getUISceneNode();
	return ( !scene || UISceneNode::canLoadFiles( scene->getDocumentURI() ) ) &&
		   UISceneNode::canLoadFiles( getDocumentURI() );
}

Uint32 UIWidget::getDefaultTextHints() const {
	const UISceneNode* sceneNode = getUISceneNode();
	return sceneNode ? sceneNode->getDefaultTextHints() : 0;
}

void UIWidget::onTextHintsChanged() {
	invalidateDraw();
}

static bool isDataAttributeName( std::string_view name ) {
	return String::istartsWith( String::trim( name ), "data-" );
}

static UIWidget* getCSSContainingBlockParent( const UIWidget* widget ) {
	Node* parent = widget->getParent();
	while ( parent && parent->isWidget() && parent->isType( UI_TYPE_HTML_WIDGET ) &&
			static_cast<UIHTMLWidget*>( parent )->isInline() )
		parent = parent->getParent();
	return parent && parent->isWidget() ? parent->asType<UIWidget>() : nullptr;
}

static bool hasDefiniteCSSHeight( UIWidget* widget ) {
	if ( !widget || widget->getLayoutHeightPolicy() != SizePolicy::Fixed )
		return false;

	auto* style = widget->getUIStyle();
	const auto* height = style ? style->getProperty( PropertyId::Height ) : nullptr;
	return !( height && StyleSheetLength::isPercentage( height->value() ) );
}

// The logical length of a width or height. Lengths are whole dp, except those already whole
// device pixels, px and the rounded dp units: flooring them in dp would lose the pixel they round
// to wherever the density is fractional, as 15dprd is 18px at 1.25 but 14dp only 17.5px.
// A length given in pixels, which a widget keeps in pixels at any density, as it does when given
// one in code.
static bool isPixelLength( const StyleSheetProperty& property ) {
	const std::string& value = property.getValue();
	// A number, signed or not: a keyword parses as px too.
	const size_t first = !value.empty() && ( value[0] == '-' || value[0] == '+' ) ? 1 : 0;
	return first < value.size() &&
		   ( std::isdigit( static_cast<unsigned char>( value[first] ) ) || value[first] == '.' ) &&
		   StyleSheetLength::fromString( value ).getUnit() == StyleSheetLength::Unit::Px;
}

static Float sizeLengthAsDp( const UIWidget* widget, const StyleSheetProperty& property ) {
	const Float length = widget->lengthFromValueAsDp( property );
	switch ( StyleSheetLength::fromString( property.getValue() ).getUnit() ) {
		case StyleSheetLength::Unit::Px:
		case StyleSheetLength::Unit::Dpr:
		case StyleSheetLength::Unit::Dprd:
		case StyleSheetLength::Unit::Dpru:
			return length;
		default:
			return eefloor( length );
	}
}

static bool isUnresolvableHTMLPercentageHeight( const UIWidget* widget,
												const StyleSheetProperty& property ) {
	if ( 0 == ( widget->getFlags() & UI_HTML_ELEMENT ) ||
		 !StyleSheetLength::isPercentage( property.value() ) )
		return false;

	UIWidget* parent = getCSSContainingBlockParent( widget );
	return parent && !hasDefiniteCSSHeight( parent );
}

UIWidget* UIWidget::New() {
	return eeNew( UIWidget, () );
}

UIWidget* UIWidget::NewWithTag( const std::string& tag ) {
	return eeNew( UIWidget, ( tag ) );
}

UIWidget::UIWidget( const std::string& tag ) :
	UINode(),
	mTag( tag ),
	mTheme( NULL ),
	mStyle( NULL ),
	mTooltip( NULL ),
	mLayoutWeight( 0 ),
	mLayoutGravity( 0 ),
	mWidthPolicy( SizePolicy::WrapContent ),
	mHeightPolicy( SizePolicy::WrapContent ),
	mLayoutPositionPolicy( PositionPolicy::None ),
	mTagHash( String::hash( tag ) ),
	mLayoutPositionPolicyWidget( NULL ),
	mAttributesTransactionCount( 0 ) {
	mNodeFlags |= NODE_FLAG_WIDGET;
	mFlags |= UI_TOOLTIP_ENABLED;

	createStyle();

	// UINode resolved its own direction state while attaching to the scene root, before this
	// class existed. Resolve the widget-level logical state now (only RTL scenes pay for it).
	if ( hasNonDefaultDirection() )
		updateLogicalDirectionState();

	if ( NULL != mUISceneNode && !isSceneNodeLoading() && !isLoadingState() ) {
		mUISceneNode->invalidateStyle( this );
		mUISceneNode->invalidateStyleState( this, true );
	}
}

UIWidget::UIWidget() : UIWidget( "widget" ) {}

UIWidget::~UIWidget() {
	// Invalidate the entire subtree before OnClose handlers can delete children themselves.
	// Dirty-style cleanup still runs after those callbacks, as it did before accessibility.
	// The scene outlives its widgets (its dispatcher is also used below), including at shutdown.
	// Closing scenes resolve no manager. Check retained state before the shutdown query so
	// unqueried widgets do not add shutdown or invalidation calls to the ordinary destructor path.
	// A destroying widget already invalidated its descendants before running OnClose. Skip
	// their shared manager lookup too; invalidateWidget() rejects this same case later on.
	if ( mUISceneNode && ( !mParentNode || !mParentNode->isDestroying() ) ) {
		if ( auto* manager = mUISceneNode->getExistingAccessibilityManager();
			 manager && manager->needsWidgetInvalidation( this ) &&
			 !SceneManager::isShuttingDown() )
			manager->invalidateWidget( this );
	}
	mDestroying = true;
	onClose();

	// Resolve after OnClose, whose callbacks may change the dispatcher state.
	if ( mUISceneNode ) {
		auto* dispatcher = mUISceneNode->getUIEventDispatcher();
		if ( dispatcher && dispatcher->getNodeDragging() == this )
			dispatcher->setNodeDragging( nullptr );
	}

	if ( !SceneManager::isShuttingDown() && NULL != mUISceneNode )
		mUISceneNode->onWidgetDelete( this );

	eeSAFE_DELETE( mStyle );
	eeSAFE_DELETE( mTooltip );
	eeSAFE_DELETE( mAccessibilityProperties );
}

AccessibilityRole UIWidget::getAccessibilityRole() const {
	return AccessibilityWidgetResolver::getRole( this );
}

Uint8 UIWidget::getAccessibilityHeadingLevel() const {
	return AccessibilityWidgetResolver::getHeadingLevel( this );
}

AccessibilityRole UIWidget::resolveAccessibilityRole( AccessibilityRole defaultRole ) const {
	if ( mAccessibilityProperties ) {
		if ( mAccessibilityProperties->hidden )
			return AccessibilityRole::None;
		if ( mAccessibilityProperties->roleSet )
			return mAccessibilityProperties->role;
	}
	return defaultRole;
}

String UIWidget::getAccessibilityName() const {
	return AccessibilityWidgetResolver::getName( this );
}

String UIWidget::getAccessibilityDescription() const {
	return AccessibilityWidgetResolver::getDescription( this );
}

String UIWidget::getAccessibilityValue() const {
	return AccessibilityWidgetResolver::getValue( this );
}

AccessibilityRangeInfo UIWidget::getAccessibilityRange() const {
	return AccessibilityWidgetResolver::getRange( this );
}

AccessibilityState UIWidget::getAccessibilityState() const {
	return AccessibilityWidgetResolver::getState( this );
}

AccessibilityActions UIWidget::getAccessibilityActions() const {
	return AccessibilityWidgetResolver::getActions( this );
}

bool UIWidget::performAccessibilityAction( const AccessibilityActionRequest& request ) {
	return AccessibilityWidgetResolver::performAction( this, request );
}

String UIWidget::resolveAccessibilityName( const String& defaultName ) const {
	return mAccessibilityProperties && !mAccessibilityProperties->label.empty()
			   ? mAccessibilityProperties->label
			   : defaultName;
}

String UIWidget::resolveAccessibilityDescription() const {
	return mAccessibilityProperties ? mAccessibilityProperties->description : String();
}

bool UIWidget::isAccessibilityElement() const {
	return getAccessibilityRole() != AccessibilityRole::None;
}

bool UIWidget::isAccessibilityHidden() const {
	return mAccessibilityProperties && mAccessibilityProperties->hidden;
}

// Setters return early on unchanged values: CSS re-applies these properties on restyle, and a
// no-op must neither allocate the properties block nor notify clients.
UIWidget* UIWidget::setAccessibilityRole( AccessibilityRole role ) {
	if ( mAccessibilityProperties && mAccessibilityProperties->roleSet &&
		 mAccessibilityProperties->role == role )
		return this;
	const bool active =
		Accessibility::isActive() && mUISceneNode && mUISceneNode->hasActiveAccessibilityClients();
	const bool wasElement = active && isAccessibilityElement();
	auto& properties = ensureAccessibilityProperties();
	properties.role = role;
	properties.roleSet = true;
	if ( active && wasElement != isAccessibilityElement() ) {
		// Exposing a transparent widget replaces its flattened children in its semantic parent.
		// Refresh that parent, not the newly exposed widget that clients have not discovered yet.
		auto* parent = getParent();
		while ( parent && !parent->isWidget() )
			parent = parent->getParent();
		if ( parent ) {
			parent->asType<UIWidget>()->notifyAccessibilityEvent(
				AccessibilityEvent::ChildrenChanged );
		}
	} else {
		notifyAccessibilityEvent( AccessibilityEvent::ChildrenChanged );
	}
	return this;
}

UIWidget* UIWidget::setAccessibilityLabel( const String& label ) {
	if ( mAccessibilityProperties ? mAccessibilityProperties->label == label : label.empty() )
		return this;
	ensureAccessibilityProperties().label = label;
	notifyAccessibilityEvent( AccessibilityEvent::NameChanged );
	return this;
}

UIWidget* UIWidget::setAccessibilityDescription( const String& description ) {
	if ( mAccessibilityProperties ? mAccessibilityProperties->description == description
								  : description.empty() )
		return this;
	ensureAccessibilityProperties().description = description;
	notifyAccessibilityEvent( AccessibilityEvent::DescriptionChanged );
	return this;
}

UIWidget* UIWidget::setAccessibilityHidden( bool hidden ) {
	if ( isAccessibilityHidden() == hidden )
		return this;
	ensureAccessibilityProperties().hidden = hidden;
	// Both hiding and exposing a subtree change its parent's children. The subtree itself may
	// no longer be reachable, and changes inside an already hidden parent stay silent.
	if ( Accessibility::isActive() && mUISceneNode &&
		 mUISceneNode->hasActiveAccessibilityClients() ) {
		auto* parent = getParent();
		if ( parent && parent->isWidget() ) {
			parent->asType<UIWidget>()->notifyAccessibilityEvent(
				AccessibilityEvent::ChildrenChanged );
		} else {
			notifyAccessibilityEvent( AccessibilityEvent::ChildrenChanged );
		}
	}
	return this;
}

UIWidget* UIWidget::setAccessibilityLabelledBy( const std::string& id ) {
	if ( getAccessibilityLabelledBy() == id )
		return this;
	ensureAccessibilityProperties().labelledBy = id;
	notifyAccessibilityEvent( AccessibilityEvent::NameChanged );
	return this;
}

const std::string& UIWidget::getAccessibilityLabelledBy() const {
	static const std::string empty;
	return mAccessibilityProperties ? mAccessibilityProperties->labelledBy : empty;
}

UIWidget* UIWidget::setAccessibilityDescribedBy( const std::string& id ) {
	if ( getAccessibilityDescribedBy() == id )
		return this;
	ensureAccessibilityProperties().describedBy = id;
	notifyAccessibilityEvent( AccessibilityEvent::DescriptionChanged );
	return this;
}

const std::string& UIWidget::getAccessibilityDescribedBy() const {
	static const std::string empty;
	return mAccessibilityProperties ? mAccessibilityProperties->describedBy : empty;
}

UIWidget* UIWidget::setAccessibilityLive( AccessibilityLive live ) {
	if ( getAccessibilityLive() == live )
		return this;
	ensureAccessibilityProperties().live = live;
	return this;
}

AccessibilityLive UIWidget::getAccessibilityLive() const {
	return mAccessibilityProperties ? mAccessibilityProperties->live : AccessibilityLive::Off;
}

AccessibilityProperties& UIWidget::ensureAccessibilityProperties() {
	if ( !mAccessibilityProperties )
		mAccessibilityProperties = eeNew( AccessibilityProperties, () );
	return *mAccessibilityProperties;
}

void UIWidget::deliverAccessibilityEvent( AccessibilityEvent event ) {
	// Async document loads can emit intermediate selection/value events from a worker. The
	// main-thread load completion publishes the resulting document state; the manager's identity
	// caches and event queue must never be mutated by those worker notifications.
	if ( !Engine::isMainThread() )
		return;
	if ( !mUISceneNode || !mUISceneNode->hasActiveAccessibilityClients() )
		return;
	if ( isDestroying() )
		return;
	auto manager = mUISceneNode->getAccessibilityManager();
	UIWidget* target = AccessibilityWidgetResolver::getEventTarget( this, event );
	// Hidden labels still update relations below. Other unexposed implementation widgets and
	// detached widgets keep their usual silent path.
	if ( !target && ( event != AccessibilityEvent::NameChanged ||
					  !AccessibilityWidgetResolver::isHiddenFromAccessibility( this ) ) )
		return;
	if ( target ) {
		while ( target && !target->isAccessibilityElement() &&
				event != AccessibilityEvent::RoleChanged ) {
			// Plain nodes are transparent, as in the manager's semantic parent lookup: keep
			// walking to the nearest exposed widget instead of falling back to the scene root.
			Node* parent = target->getParent();
			while ( parent && !parent->isWidget() )
				parent = parent->getParent();
			target = parent ? parent->asType<UIWidget>() : nullptr;
		}
		if ( !target )
			target = mUISceneNode->getRoot();
		// A property change of a widget no client was handed needs no identity. Widgets are
		// often labelled before they are parented; registering them then would also make their
		// reparenting announce a removal from a parent the client never saw them in.
		const bool propertyChange = event == AccessibilityEvent::NameChanged ||
									event == AccessibilityEvent::DescriptionChanged ||
									event == AccessibilityEvent::ValueChanged ||
									event == AccessibilityEvent::StateChanged ||
									event == AccessibilityEvent::RoleChanged ||
									event == AccessibilityEvent::EnabledChanged ||
									event == AccessibilityEvent::BoundsChanged;
		const auto ref =
			propertyChange ? manager->findNodeRef( target ) : manager->getNodeRef( target );
		if ( ref.isValid() )
			manager->notify( ref, event );
	}
	if ( target && ( event == AccessibilityEvent::NameChanged ||
					 event == AccessibilityEvent::ValueChanged ) ) {
		// The nearest live region speaks, unless the change is hidden from accessibility by the
		// widget itself or any ancestor, including ancestors of the live region.
		auto live = AccessibilityLive::Off;
		for ( const Node* node = this; node; node = node->getParent() ) {
			if ( !node->isWidget() )
				continue;
			const auto* widget = static_cast<const UIWidget*>( node );
			if ( widget->isAccessibilityHidden() ) {
				live = AccessibilityLive::Off;
				break;
			}
			if ( live == AccessibilityLive::Off )
				live = widget->getAccessibilityLive();
		}
		if ( live != AccessibilityLive::Off )
			manager->onLiveRegionChanged( target, live );
	}
	// Widgets labelled or described by this one (or by the control it belongs to) change too,
	// even when this one is hidden: a hidden label still names its controls.
	if ( event == AccessibilityEvent::NameChanged ) {
		for ( const Node* node = this; node; node = node->getParent() ) {
			manager->onRelationTargetChanged( node->getId() );
			if ( node == target )
				break;
		}
	}
}

void UIWidget::deliverAccessibilityTextChanged( const Doc::DocumentContentChange* change ) {
	// Documents also load and reset on worker threads; the manager is UI-thread only.
	if ( !mUISceneNode || !mUISceneNode->hasActiveAccessibilityClients() || isDestroying() ||
		 !Engine::isMainThread() )
		return;
	if ( auto* manager = mUISceneNode->getAccessibilityManager() )
		manager->onTextChanged( this, change );
}

void UIWidget::deliverAccessibilityWholeTextChanged() {
	if ( !mUISceneNode || !mUISceneNode->hasActiveAccessibilityClients() )
		return;
	ensureMainThread( [this] {
		notifyAccessibilityTextChanged( nullptr );
		notifyAccessibilityEvent( AccessibilityEvent::ValueChanged );
	} );
}

void UIWidget::detachAccessibilitySource() {
	if ( mUISceneNode )
		mUISceneNode->onWidgetAccessibilitySourceDelete( this );
}

void UIWidget::recaptureAnchorsDistances() {
	// A scene's density change moves and sizes widgets with geometry not final yet: the logical
	// distances kept are the source its repair resolves anchors from.
	if ( mUISceneNode && mUISceneNode->mSettlingDensityGeometry )
		return;
	updateAnchorsDistances();
}

void UIWidget::updateAnchorsDistances() {
	if ( NULL != mParentNode ) {
		mAnchorDistancesDp = PixelDensity::pxToDp( Rectf(
			mPosition.x, mPosition.y, mParentNode->getPixelsSize().x - ( mPosition.x + mSize.x ),
			mParentNode->getPixelsSize().y - ( mPosition.y + mSize.y ) ) );
	}
}

const Rectf& UIWidget::getLayoutMargin() const {
	return mLayoutMargin;
}

const Rectf& UIWidget::getLayoutPixelsMargin() const {
	return mLayoutMarginPx;
}

UIWidget* UIWidget::setLayoutMargin( const Rectf& margin ) {
	mPhysicalEdges &= ~0xf0;
	if ( mLayoutMargin != margin ) {
		mLayoutMargin = margin;
		mLayoutMarginPx = PixelDensity::dpToPx( mLayoutMargin ).ceil();
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

UIWidget* UIWidget::setLayoutMarginLeft( const Float& marginLeft ) {
	mPhysicalEdges &= ~0x10;
	if ( mLayoutMargin.Left != marginLeft ) {
		mLayoutMargin.Left = marginLeft;
		mLayoutMarginPx.Left = eeceil( PixelDensity::dpToPx( mLayoutMargin.Left ) );
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

UIWidget* UIWidget::setLayoutMarginRight( const Float& marginRight ) {
	mPhysicalEdges &= ~0x20;
	if ( mLayoutMargin.Right != marginRight ) {
		mLayoutMargin.Right = marginRight;
		mLayoutMarginPx.Right = eeceil( PixelDensity::dpToPx( mLayoutMargin.Right ) );
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

UIWidget* UIWidget::setLayoutMarginTop( const Float& marginTop ) {
	mPhysicalEdges &= ~0x40;
	if ( mLayoutMargin.Top != marginTop ) {
		mLayoutMargin.Top = marginTop;
		mLayoutMarginPx.Top = eeceil( PixelDensity::dpToPx( mLayoutMargin.Top ) );
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

UIWidget* UIWidget::setLayoutMarginBottom( const Float& marginBottom ) {
	mPhysicalEdges &= ~0x80;
	if ( mLayoutMargin.Bottom != marginBottom ) {
		mLayoutMargin.Bottom = marginBottom;
		mLayoutMarginPx.Bottom = eeceil( PixelDensity::dpToPx( mLayoutMargin.Bottom ) );
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

UIWidget* UIWidget::setLayoutMarginAuto( Uint32 dir, bool isAuto ) {
	if ( isAuto != ( ( mMarginAuto & dir ) != 0 ) ) {
		if ( isAuto ) {
			mMarginAuto |= dir;
			calculateAutoMargin();
		} else {
			mMarginAuto &= ~dir;
			notifyLayoutAttrChange( LayoutInvalidation::Self );
			notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
		}
	}
	return this;
}

UIWidget* UIWidget::setLayoutMarginLeftAuto( bool isAuto ) {
	return setLayoutMarginAuto( MarginAuto::Left, isAuto );
}

UIWidget* UIWidget::setLayoutMarginRightAuto( bool isAuto ) {
	return setLayoutMarginAuto( MarginAuto::Right, isAuto );
}

UIWidget* UIWidget::setLayoutMarginTopAuto( bool isAuto ) {
	return setLayoutMarginAuto( MarginAuto::Top, isAuto );
}

UIWidget* UIWidget::setLayoutMarginBottomAuto( bool isAuto ) {
	return setLayoutMarginAuto( MarginAuto::Bottom, isAuto );
}

UIWidget* UIWidget::setLayoutMarginAuto( bool left, bool right, bool top, bool bottom ) {
	setLayoutMarginLeftAuto( left );
	setLayoutMarginRightAuto( right );
	setLayoutMarginTopAuto( top );
	setLayoutMarginBottomAuto( bottom );
	return this;
}

bool UIWidget::hasLayoutMarginLeftAuto() const {
	return mMarginAuto & MarginAuto::Left;
}

bool UIWidget::hasLayoutMarginRightAuto() const {
	return mMarginAuto & MarginAuto::Right;
}

bool UIWidget::hasLayoutMarginTopAuto() const {
	return mMarginAuto & MarginAuto::Top;
}

bool UIWidget::hasLayoutMarginBottomAuto() const {
	return mMarginAuto & MarginAuto::Bottom;
}

bool UIWidget::hasLayoutMarginAuto() const {
	return mMarginAuto != 0;
}

UIWidget* UIWidget::updateLayoutMarginAuto() {
	calculateAutoMargin();
	return this;
}

UIWidget* UIWidget::setLayoutPixelsMargin( const Rectf& margin ) {
	mPhysicalEdges |= 0xf0;
	if ( mLayoutMarginPx != margin ) {
		mLayoutMarginPx = margin;
		mLayoutMargin = PixelDensity::pxToDp( mLayoutMarginPx ).ceil();
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

UIWidget* UIWidget::setLayoutPixelsMarginLeft( const Float& marginLeft ) {
	mPhysicalEdges |= 0x10;
	if ( mLayoutMarginPx.Left != marginLeft ) {
		mLayoutMarginPx.Left = marginLeft;
		mLayoutMargin.Left = eeceil( PixelDensity::pxToDp( mLayoutMarginPx.Left ) );
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

UIWidget* UIWidget::setLayoutPixelsMarginRight( const Float& marginRight ) {
	mPhysicalEdges |= 0x20;
	if ( mLayoutMarginPx.Right != marginRight ) {
		mLayoutMarginPx.Right = marginRight;
		mLayoutMargin.Right = eeceil( PixelDensity::pxToDp( mLayoutMarginPx.Right ) );
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

UIWidget* UIWidget::setLayoutPixelsMarginTop( const Float& marginTop ) {
	mPhysicalEdges |= 0x40;
	if ( mLayoutMarginPx.Top != marginTop ) {
		mLayoutMarginPx.Top = marginTop;
		mLayoutMargin.Top = eeceil( PixelDensity::pxToDp( mLayoutMarginPx.Top ) );
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

UIWidget* UIWidget::setLayoutPixelsMarginBottom( const Float& marginBottom ) {
	mPhysicalEdges |= 0x80;
	if ( mLayoutMarginPx.Bottom != marginBottom ) {
		mLayoutMarginPx.Bottom = marginBottom;
		mLayoutMargin.Bottom = eeceil( PixelDensity::pxToDp( mLayoutMarginPx.Bottom ) );
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}

	return this;
}

Float UIWidget::getLayoutWeight() const {
	return mLayoutWeight;
}

UIWidget* UIWidget::setLayoutWeight( const Float& weight ) {
	if ( mLayoutWeight != weight ) {
		mLayoutWeight = weight;
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

Uint32 UIWidget::getLayoutGravity() const {
	return mLayoutGravity;
}

UIWidget* UIWidget::setLayoutGravity( const Uint32& layoutGravity ) {
	// This legacy setter is physical, including its zero-valued left component. Callers that
	// want to retain logical start/end must use setLayoutHorizontalAlignment().
	setLogicalAlignSlot( LogicalAlignSlot::LayoutGravity, UIHorizontalAlignment::Left );

	if ( mLayoutGravity != layoutGravity ) {
		mLayoutGravity = layoutGravity;
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setLayoutHorizontalAlignment( UIHorizontalAlignment alignment ) {
	setLogicalAlignSlot( LogicalAlignSlot::LayoutGravity, alignment );
	const Uint32 gravity = ( mLayoutGravity & ~UI_HALIGN_MASK ) |
						   resolveHorizontalAlignment( alignment, getDirection() );
	if ( mLayoutGravity != gravity ) {
		mLayoutGravity = gravity;
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}
	return this;
}

UIHorizontalAlignment UIWidget::getLayoutHorizontalAlignment() const {
	UIHorizontalAlignment logical = getLogicalAlignSlot( LogicalAlignSlot::LayoutGravity );
	return isLogicalAlignment( logical ) ? logical : horizontalAlignmentFromFlags( mLayoutGravity );
}

bool UIWidget::applyTextAlignProperty( const StyleSheetProperty& property ) {
	UIHorizontalAlignment alignment;
	if ( !UIHorizontalAlignmentHelper::fromString( String::trim( property.value() ), alignment ) )
		return false;
	setTextAlignment( alignment );
	return true;
}

UIWidget* UIWidget::setTextAlignment( UIHorizontalAlignment alignment ) {
	setHorizontalAlignment( alignment );
	return this;
}

UIHorizontalAlignment UIWidget::getTextAlignment() const {
	return getHorizontalAlignment();
}

void UIWidget::updateLogicalDirectionState() {
	UINode::updateLogicalDirectionState();

	Uint32 halign = mLayoutGravity & UI_HALIGN_MASK;
	if ( resolveLogicalAlignSlot( LogicalAlignSlot::LayoutGravity, halign ) &&
		 halign != ( mLayoutGravity & UI_HALIGN_MASK ) ) {
		mLayoutGravity = ( mLayoutGravity & ~UI_HALIGN_MASK ) | halign;
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	if ( mLogicalBox )
		resolveLogicalBoxEdges();
}

namespace {

// Logical declaration slots: margin-inline-start, margin-inline-end, padding-inline-start,
// padding-inline-end. Physical edge slots: margin-left, margin-right, padding-left,
// padding-right. Group 0 is margin and group 1 is padding in both cases.
constexpr PropertyId sPhysicalEdgeIds[4] = { PropertyId::MarginLeft, PropertyId::MarginRight,
											 PropertyId::PaddingLeft, PropertyId::PaddingRight };
constexpr PropertyId sLogicalEdgeIds[4] = {
	PropertyId::MarginInlineStart, PropertyId::MarginInlineEnd, PropertyId::PaddingInlineStart,
	PropertyId::PaddingInlineEnd };

int logicalBoxSlot( PropertyId id ) {
	switch ( id ) {
		case PropertyId::MarginInlineStart:
			return 0;
		case PropertyId::MarginInlineEnd:
			return 1;
		case PropertyId::PaddingInlineStart:
			return 2;
		case PropertyId::PaddingInlineEnd:
			return 3;
		default:
			return -1;
	}
}

int physicalEdgeSlot( PropertyId id ) {
	switch ( id ) {
		case PropertyId::MarginLeft:
			return 0;
		case PropertyId::MarginRight:
			return 1;
		case PropertyId::PaddingLeft:
			return 2;
		case PropertyId::PaddingRight:
			return 3;
		default:
			return -1;
	}
}

// Logical slot that maps to a physical edge slot: start maps to left in LTR and right in RTL.
int logicalSlotForEdge( int edge, bool rtl ) {
	const int group = edge & ~1;
	const bool isLeft = ( edge & 1 ) == 0;
	return group + ( isLeft != rtl ? 0 : 1 );
}

// CSS cascade between declarations of different properties that resolve to the same computed
// value: higher specificity wins and, on a tie, the declaration that appears later wins.
bool declarationWins( UIStyle* style, const StyleSheetProperty& candidate,
					  const StyleSheetProperty& other ) {
	if ( style )
		return style->declarationWins( candidate, other );
	if ( candidate.getSpecificity() != other.getSpecificity() )
		return candidate.getSpecificity() > other.getSpecificity();
	return candidate.getDeclarationOrder() > other.getDeclarationOrder();
}

} // namespace

struct UIWidget::LogicalBoxEdges {
	// Styles already own their declarations. Only direct applications and intermediate animation
	// values need widget-owned copies; never retain pointers into replaceable style definitions.
	std::unique_ptr<StyleSheetProperty> ownedDeclarations[4];
	// Value of each physical edge before a logical declaration claimed it, as its getter gives it
	// (auto, px or dp), restored when the claim moves to the opposite edge and no physical
	// declaration remains.
	std::string fallbacks[4];
	Uint8 claimed{ 0 };
	Uint8 styled{ 0 };

	const StyleSheetProperty* getDeclaration( UIStyle* style, int slot ) const {
		if ( ownedDeclarations[slot] )
			return ownedDeclarations[slot].get();
		return style && ( styled & ( 1 << slot ) )
				   ? style->getCascadedProperty( sLogicalEdgeIds[slot] )
				   : nullptr;
	}
};

struct UIWidget::Shadow {
	Color color{ Color::Transparent };
	Vector2f offset;
	StyleSheetLength size{ "16dp" };
};

UIWidget::Shadow& UIWidget::getShadow() {
	if ( !mShadow )
		mShadow = std::make_unique<Shadow>();
	return *mShadow;
}

void UIWidget::drawShadow() {
	if ( !mShadow || mShadow->color.a == 0 )
		return;
	Color color( mShadow->color );
	color.blendAlpha( getAlpha() );
	Float size = convertLength( mShadow->size, mSize.getWidth() );
	Rectf box( mScreenPos, mSize );
	// The solid part of the shadow has square corners: it starts inside the rounded ones of the
	// widget, not to show through them, and fades over that much more.
	const Float radius =
		eemin( (Float)getBorderRadius(), eemin( mSize.getWidth(), mSize.getHeight() ) * 0.5f );
	if ( radius > 0.f ) {
		box = Rectf( box.Left + radius, box.Top + radius, box.Right - radius, box.Bottom - radius );
		size += radius;
	}
	Primitives p;
	p.setColor( color );
	p.drawSoftShadow( box, mShadow->offset, size, size / 2 );
}

void UIWidget::applyLogicalBoxProperty( const StyleSheetProperty& property ) {
	const int slot = logicalBoxSlot( property.getPropertyId() );
	if ( slot < 0 )
		return;
	const auto* cascaded =
		mStyle ? mStyle->getCascadedProperty( property.getPropertyId() ) : nullptr;
	if ( mStyle && mStyle->isChangingState() && !cascaded ) {
		// Rollback restores absence, not a declaration containing the old physical value.
		if ( mLogicalBox ) {
			mLogicalBox->ownedDeclarations[slot].reset();
			mLogicalBox->styled &= ~( 1 << slot );
			resolveLogicalBoxEdges();
		}
		return;
	}
	if ( !mLogicalBox )
		mLogicalBox = std::make_unique<LogicalBoxEdges>();
	auto& owned = mLogicalBox->ownedDeclarations[slot];
	if ( cascaded && cascaded->getSpecificity() == property.getSpecificity() &&
		 cascaded->getDeclarationOrder() == property.getDeclarationOrder() &&
		 ( cascaded->value() == property.value() ||
		   ( mStyle->isChangingState() && cascaded->needsValueSubstitution() ) ) ) {
		// State application can supply a substituted value. Keep its original style declaration
		// so direction changes can resolve variables again without duplicating the property.
		owned.reset();
	} else if ( owned ) {
		*owned = property;
	} else {
		owned = std::make_unique<StyleSheetProperty>( property );
	}
	if ( cascaded )
		mLogicalBox->styled |= 1 << slot;
	resolveLogicalBoxEdges();
}

bool UIWidget::isPhysicalEdgeOverriddenByLogical( const StyleSheetProperty& property ) {
	if ( !mLogicalBox || mApplyingLogicalEdge )
		return false;
	const int edge = physicalEdgeSlot( property.getPropertyId() );
	if ( edge < 0 )
		return false;
	const auto* logical =
		mLogicalBox->getDeclaration( mStyle, logicalSlotForEdge( edge, isRTL() ) );
	if ( logical && declarationWins( mStyle, *logical, property ) ) {
		// No rule declares the physical edge any longer: the value is the widget's own, as its
		// base value restored, and the edge gets it once the logical declaration leaves.
		if ( ( mLogicalBox->claimed & ( 1 << edge ) ) &&
			 ( !mStyle || !mStyle->getCascadedProperty( property.getPropertyId() ) ) )
			mLogicalBox->fallbacks[edge] = property.getValue();
		return true;
	}
	// The physical declaration wins: it owns the edge from now on.
	mLogicalBox->claimed &= ~( 1 << edge );
	return false;
}

void UIWidget::resolveLogicalBoxEdges() {
	if ( !mLogicalBox )
		return;
	const bool rtl = isRTL();
	auto applyEdge = [this]( int edge, const std::string& value, Int64 specificity ) {
		StyleSheetProperty edgeProperty(
			StyleSheetSpecification::instance()->getProperty( sPhysicalEdgeIds[edge] ), value );
		edgeProperty.setSpecificity( specificity );
		const bool applying = mApplyingLogicalEdge;
		mApplyingLogicalEdge = true;
		applyProperty( edgeProperty );
		mApplyingLogicalEdge = applying;
	};

	for ( int edge = 0; edge < 4; edge++ ) {
		const auto* logical =
			mLogicalBox->getDeclaration( mStyle, logicalSlotForEdge( edge, rtl ) );
		const StyleSheetProperty* physical =
			mStyle ? mStyle->getCascadedProperty( sPhysicalEdgeIds[edge] ) : nullptr;
		const Uint8 bit = 1 << edge;

		if ( logical && ( !physical || declarationWins( mStyle, *logical, *physical ) ) ) {
			if ( !( mLogicalBox->claimed & bit ) ) {
				mLogicalBox->claimed |= bit;
				mLogicalBox->fallbacks[edge] = getPropertyString(
					StyleSheetSpecification::instance()->getProperty( sPhysicalEdgeIds[edge] ) );
			}
			if ( logical->needsValueSubstitution() && mStyle ) {
				StyleSheetProperty resolved( *logical );
				mStyle->applyVarValues( &resolved );
				applyEdge( edge, resolved.value(), logical->getSpecificity() );
			} else {
				applyEdge( edge, logical->value(), logical->getSpecificity() );
			}
		} else if ( mLogicalBox->claimed & bit ) {
			// The logical declaration moved to the opposite edge (direction change): restore the
			// physical declaration of this edge or the value it had before being claimed.
			mLogicalBox->claimed &= ~bit;
			if ( physical && physical->needsValueSubstitution() && mStyle ) {
				StyleSheetProperty resolved( *physical );
				mStyle->applyVarValues( &resolved );
				applyEdge( edge, resolved.value(), physical->getSpecificity() );
			} else if ( physical ) {
				applyEdge( edge, physical->value(), physical->getSpecificity() );
			} else {
				applyEdge( edge, mLogicalBox->fallbacks[edge], 0 );
			}
		}
	}
	// A removed state-only declaration must not leave even the small edge block allocated.
	if ( !mLogicalBox->styled && !mLogicalBox->claimed &&
		 std::none_of( std::begin( mLogicalBox->ownedDeclarations ),
					   std::end( mLogicalBox->ownedDeclarations ),
					   []( const auto& property ) { return property != nullptr; } ) ) {
		mLogicalBox.reset();
	}
}

std::string UIWidget::getOwnEdgeValue( const PropertyDefinition* physicalEdge ) const {
	if ( mLogicalBox ) {
		const int edge = physicalEdgeSlot( physicalEdge->getPropertyId() );
		if ( edge >= 0 && ( mLogicalBox->claimed & ( 1 << edge ) ) )
			return mLogicalBox->fallbacks[edge];
	}
	return getPropertyString( physicalEdge );
}

void UIWidget::refreshLogicalBoxProperties() {
	if ( !mLogicalBox || !mStyle )
		return;
	for ( int slot = 0; slot < 4; ++slot ) {
		const auto* property = mStyle->getCascadedProperty( sLogicalEdgeIds[slot] );
		if ( property ) {
			mLogicalBox->ownedDeclarations[slot].reset();
			mLogicalBox->styled |= 1 << slot;
		} else if ( mLogicalBox->styled & ( 1 << slot ) ) {
			mLogicalBox->ownedDeclarations[slot].reset();
			mLogicalBox->styled &= ~( 1 << slot );
		}
	}
	resolveLogicalBoxEdges();
}

const StyleSheetProperty* UIWidget::getBoxEdgeProperty( PropertyId physicalProperty ) const {
	if ( mLogicalBox ) {
		const int edge = physicalEdgeSlot( physicalProperty );
		if ( edge >= 0 && ( mLogicalBox->claimed & ( 1 << edge ) ) ) {
			const auto* logical =
				mLogicalBox->getDeclaration( mStyle, logicalSlotForEdge( edge, isRTL() ) );
			if ( logical )
				return logical;
		}
	}
	return mStyle ? mStyle->getProperty( physicalProperty ) : nullptr;
}

void UIWidget::onDirectionChanged() {
	UINode::onDirectionChanged();
	// Direction can change the horizontal placement of this widget's children (horizontal flow,
	// logical gravity of children) and of this widget inside its parent (logical relations).
	notifyLayoutAttrChange( LayoutInvalidation::ContainerLayout );
	notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
}

const SizePolicy& UIWidget::getLayoutWidthPolicy() const {
	return mWidthPolicy;
}

UIWidget* UIWidget::setLayoutWidthPolicy( const SizePolicy& widthPolicy ) {
	if ( mWidthPolicy != widthPolicy ) {
		mWidthPolicy = widthPolicy;
		if ( mWidthPolicy == SizePolicy::WrapContent )
			onAutoSize();
		onSizePolicyChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

const SizePolicy& UIWidget::getLayoutHeightPolicy() const {
	return mHeightPolicy;
}

UIWidget* UIWidget::setLayoutHeightPolicy( const SizePolicy& heightPolicy ) {
	if ( mHeightPolicy != heightPolicy ) {
		mHeightPolicy = heightPolicy;
		if ( mHeightPolicy == SizePolicy::WrapContent )
			onAutoSize();
		onSizePolicyChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setLayoutSizePolicy( const SizePolicy& widthPolicy,
										 const SizePolicy& heightPolicy ) {
	if ( mWidthPolicy != widthPolicy || mHeightPolicy != heightPolicy ) {
		mWidthPolicy = widthPolicy;
		mHeightPolicy = heightPolicy;
		if ( mWidthPolicy == SizePolicy::WrapContent || mHeightPolicy == SizePolicy::WrapContent ) {
			onAutoSize();
		}
		onSizePolicyChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setLayoutPositionPolicy( const PositionPolicy& layoutPositionPolicy,
											 UIWidget* of ) {
	if ( mLayoutPositionPolicy != layoutPositionPolicy || mLayoutPositionPolicyWidget != of ) {
		mLayoutPositionPolicy = layoutPositionPolicy;
		mLayoutPositionPolicyWidget = of;
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::getLayoutPositionPolicyWidget() const {
	return mLayoutPositionPolicyWidget;
}

PositionPolicy UIWidget::getLayoutPositionPolicy() const {
	return mLayoutPositionPolicy;
}

PositionPolicy UIWidget::getResolvedLayoutPositionPolicy() const {
	switch ( mLayoutPositionPolicy ) {
		case PositionPolicy::StartOf:
			return isRTL() ? PositionPolicy::RightOf : PositionPolicy::LeftOf;
		case PositionPolicy::EndOf:
			return isRTL() ? PositionPolicy::LeftOf : PositionPolicy::RightOf;
		default:
			return mLayoutPositionPolicy;
	}
}

UITooltip* UIWidget::createTooltip() {
	if ( NULL != mTooltip )
		return mTooltip;

	mTooltip = UITooltip::New();
	mTooltip->setVisible( false )->setEnabled( false );
	mTooltip->setTooltipOf( this );
	if ( !mTooltipText.empty() )
		mTooltip->setText( mTooltipText );
	sendCommonEvent( Event::OnTooltipCreated );
	return mTooltip;
}

void UIWidget::onChildCountChange( Node* child, const bool& removed ) {
	UINode::onChildCountChange( child, removed );

	if ( removed && child->isWidget() ) {
		UIWidget* widget = child->asType<UIWidget>();
		if ( widget->getUIStyle() && widget->getUIStyle()->isStructurallyVolatile() ) {
			mStyle->removeStructurallyVolatileChild( widget->asType<UIWidget>() );
		}
	}

	if ( !isSceneNodeLoading() && mUISceneNode != NULL && mStyle != NULL ) {
		// Children that are structurally volatile can change states when a new
		// element is added to the parent. We pre-store them and invalidate its
		// state if that's the case.
		auto& svc = mStyle->getStructurallyVolatileChildren();
		for ( auto& child : svc ) {
			mUISceneNode->invalidateStyleState( child );
		}
	}
}

UITextSelectionController* UIWidget::getTextSelectionController() {
	return nullptr;
}

const UITextSelectionController* UIWidget::getTextSelectionController() const {
	return nullptr;
}

UITextSelectionController* UIWidget::getTextSelectionControllerInTree() const {
	for ( Node* node = const_cast<UIWidget*>( this ); node; node = node->getParent() ) {
		if ( node->isWidget() ) {
			if ( auto* controller = node->asType<UIWidget>()->getTextSelectionController() )
				return controller;
		}
	}
	return nullptr;
}

Uint32 UIWidget::onKeyDown( const KeyEvent& event ) {
	if ( event.getKeyCode() == KEY_TAB && isTabStop() ) {
		Node::onKeyDown( event );
		return 1;
	}
	return Node::onKeyDown( event );
}

Vector2f UIWidget::getTooltipPosition() {
	if ( NULL == getEventDispatcher() )
		return Vector2f::Zero;
	return mTooltip->getTooltipPosition( getEventDispatcher()->getMousePosf() );
}

void UIWidget::showTooltip() {
	if ( NULL == getEventDispatcher() )
		return;
	createTooltip();
	// The pointer came back from it.
	if ( mTooltip->isInteractive() && mTooltip->isVisible() ) {
		mTooltip->show();
		return;
	}
	if ( mTooltipContent && !mTooltip->getContent() ) {
		if ( auto* content = mTooltipContent->create() )
			mTooltip->setContent( content, !mTooltipContent->keep );
	}
	mTooltip->showAt( getEventDispatcher()->getMousePosf() );
}

bool UIWidget::hasTooltipToShow() const {
	return !mTooltipText.empty() || mTooltipContent || ( mTooltip && mTooltip->getContent() );
}

void UIWidget::createStyle() {
	if ( NULL == mStyle && NULL != mUISceneNode ) {
		mStyle = UIStyle::New( this );
		mStyle->setState( mState );
	}
}

Uint32 UIWidget::onMouseMove( const Vector2i& position, const Uint32& flags ) {
	EventDispatcher* eventDispatcher = getEventDispatcher();

	if ( NULL != eventDispatcher && eventDispatcher->getMouseOverNode() == this ) {
		if ( mVisible && NULL != mTooltip && mTooltip->isVisible() && !mTooltip->isInteractive() ) {
			UIThemeManager* themeManager = getUISceneNode()->getUIThemeManager();

			if ( themeManager->getTooltipFollowMouse() ) {
				mTooltip->showAt( eventDispatcher->getMousePosf() );
			} else if ( !mTooltip->dontAutoHideOnMouseMove() ) {
				mTooltip->hide();
			}
		}
	}

	return UINode::onMouseMove( position, flags );
}

Uint32 UIWidget::onMouseOver( const Vector2i& position, const Uint32& flags ) {
	EventDispatcher* eventDispatcher = getEventDispatcher();

	if ( NULL != eventDispatcher && eventDispatcher->getMouseOverNode() == this ) {
		if ( NULL != mSceneNode && mSceneNode->getDrawDebugData() ) {
			updateDebugData();
		}

		if ( mVisible && isTooltipEnabled() && hasTooltipToShow() ) {
			UIThemeManager* themeManager = getUISceneNode()->getUIThemeManager();

			if ( NULL == themeManager )
				return UINode::onMouseOver( position, flags );

			if ( Time::Zero == themeManager->getTooltipTimeToShow() ) {
				showTooltip();
			} else {
				runAction( Actions::Runnable::New(
					[this] {
						if ( isTooltipEnabled() &&
							 getEventDispatcher()->getMouseOverNode() == this &&
							 ( mTooltip == NULL || !mTooltip->isVisible() ) &&
							 ( hasTooltipToShow() ||
							   ( mTooltip && !mTooltip->getText().empty() ) ) )
							showTooltip();
					},
					themeManager->getTooltipTimeToShow() ) );
			}
		}
	}

	return UINode::onMouseOver( position, flags );
}

Uint32 UIWidget::onMouseLeave( const Vector2i& Pos, const Uint32& Flags ) {
	EventDispatcher* eventDispatcher = getEventDispatcher();

	if ( NULL != eventDispatcher && eventDispatcher->getMouseOverNode() != this && mVisible &&
		 NULL != mTooltip && !mTooltip->dontAutoHideOnMouseMove() ) {
		mTooltip->hideOnMouseLeave();
	}
	return UINode::onMouseLeave( Pos, Flags );
}

UIWidget* UIWidget::setTooltipText( const String& text ) {
	const bool textChanged = mTooltipText != text;
	if ( textChanged )
		mTooltipText = text;
	// Syntax highlighting can replace the cache's source (e.g. remove Markdown fences).
	// Repeated hover responses must restore that source before it is highlighted again.
	if ( mTooltip && ( textChanged || mTooltip->getTextCache()->getString() != text ) )
		mTooltip->setText( text );
	if ( textChanged ) {
		// The tooltip is the fallback accessible name, or the description of a named widget.
		notifyAccessibilityEvent( AccessibilityEvent::NameChanged );
		notifyAccessibilityEvent( AccessibilityEvent::DescriptionChanged );
	}
	return this;
}

UIWidget* UIWidget::setTooltipTextIfNotEmpty( const String& text ) {
	if ( !text.empty() )
		setTooltipText( text );
	return this;
}

UIWidget* UIWidget::setTooltipContent( std::function<UIWidget*()> createContent, bool keep ) {
	// What the previous function created.
	if ( mTooltipContent && mTooltip )
		mTooltip->setContent( nullptr );
	mTooltipContent =
		createContent
			? std::make_unique<TooltipContent>( TooltipContent{ std::move( createContent ), keep } )
			: nullptr;
	return this;
}

String UIWidget::getTooltipText() const {
	return mTooltipText;
}

void UIWidget::tooltipRemove() {
	mTooltip = NULL;
}

UINode* UIWidget::setFlags( const Uint64& flags ) {
	if ( flags & ( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT | UI_ANCHOR_BOTTOM ) ) {
		updateAnchorsDistances();
	}

	if ( !( mFlags & UI_AUTO_SIZE ) && ( flags & UI_AUTO_SIZE ) ) {
		onAutoSize();
	}

	return UINode::setFlags( flags );
}

UINode* UIWidget::unsetFlags( const Uint64& flags ) {
	if ( flags & ( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT | UI_ANCHOR_BOTTOM ) ) {
		updateAnchorsDistances();
	}

	return UINode::unsetFlags( flags );
}

UIWidget* UIWidget::setAnchors( const Uint32& flags ) {
	mFlags &= ~( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT | UI_ANCHOR_BOTTOM );
	mFlags |= flags;
	updateAnchorsDistances();
	return this;
}

void UIWidget::setTheme( UITheme* Theme ) {
	mTheme = Theme;
	invalidateDraw();
}

UINode* UIWidget::setThemeSkin( const std::string& skinName ) {
	return setThemeSkin( NULL != mTheme ? mTheme
										: getUISceneNode()->getUIThemeManager()->getDefaultTheme(),
						 skinName );
}

UINode* UIWidget::setThemeSkin( UITheme* Theme, const std::string& skinName ) {
	return UINode::setThemeSkin( Theme, skinName );
}

Node* UIWidget::setId( const std::string& id ) {
	// Relations resolve by id: a renamed widget stops labelling one set of controls and starts
	// labelling another. The activity test comes first; the comparison only serves that
	// notification.
	if ( Accessibility::isActive() && mUISceneNode &&
		 mUISceneNode->hasActiveAccessibilityClients() && id != getId() ) {
		auto* manager = mUISceneNode->getAccessibilityManager();
		auto* owner = manager->getSceneNode();
		// Dependents are notified after the change, so they resolve the new relation. Keep the
		// old id for that only when a client may have read a relation through it.
		std::string previousId;
		if ( manager->isRelationTarget( getIdHash() ) )
			previousId = getId();
		Node::setId( id );
		// OnIdChange runs user callbacks synchronously: the manager may have been destroyed or
		// the widget may have moved to another scene. Never retain it across that callback.
		manager = mUISceneNode ? mUISceneNode->getExistingAccessibilityManager() : nullptr;
		if ( !previousId.empty() ) {
			if ( manager && manager->getSceneNode() == owner ) {
				manager->onRelationTargetChanged( previousId );
			} else {
				// The old scene may also have been deleted. Find it among live scenes before
				// dereferencing it; a reparent must update dependents left in the old window.
				SceneManager::instance()->forEachSceneNode( [&]( SceneNode* scene ) {
					if ( scene == owner ) {
						if ( auto* existing = owner->getExistingAccessibilityManager() )
							existing->onRelationTargetChanged( previousId );
					}
				} );
			}
		}
		// The new id may complete a relation in the widget's current scene.
		if ( mUISceneNode ) {
			if ( auto* existing = mUISceneNode->getExistingAccessibilityManager() )
				existing->onRelationTargetChanged( getId() );
		}
	} else {
		Node::setId( id );
	}

	if ( !isSceneNodeLoading() && !isLoadingState() ) {
		getUISceneNode()->invalidateStyle( this );
		getUISceneNode()->invalidateStyleState( this );
	}

	return this;
}

bool UIWidget::acceptsDropOfWidget( const UIWidget* ) {
	return false;
}

UIWidget* UIWidget::acceptsDropOfWidgetInTree( const UIWidget* widget ) {
	if ( acceptsDropOfWidget( widget ) ) {
		return this;
	} else {
		Node* parent = getParent();
		while ( parent ) {
			if ( parent->isType( UI_TYPE_WIDGET ) &&
				 parent->asType<UIWidget>()->acceptsDropOfWidget( widget ) ) {
				return parent->asType<UIWidget>();
			}
			parent = parent->getParent();
		}
	}
	return nullptr;
}

UITooltip* UIWidget::getTooltip() {
	return mTooltip;
}

void UIWidget::calculateAutoMargin() {
	if ( !mMarginAuto || !getParent() || !getParent()->isWidget() )
		return;
	// HTML auto margins are computed used values owned by the active formatting context. Mutating
	// the stored resolved margin here leaks block-layout results into inline, flex, positioned, or
	// asynchronously restyled passes. This native solver remains for eepp layout widgets only.
	if ( mFlags & UI_HTML_ELEMENT )
		return;

	UIWidget* parent = getParent()->asType<UIWidget>();
	Sizef parentSize = parent->getPixelsSize();
	Rectf parentContentOffset = parent->getPixelsContentOffset();

	bool changed = false;
	if ( ( mMarginAuto & MarginAuto::Left ) && ( mMarginAuto & MarginAuto::Right ) ) {
		Float availableWidth = parentSize.getWidth() - parentContentOffset.Left -
							   parentContentOffset.Right - getPixelsSize().getWidth();
		Float newMarginLeft = availableWidth > 0 ? availableWidth / 2.f : 0.f;
		Float newMarginRight = availableWidth > 0 ? availableWidth / 2.f : 0.f;
		if ( mLayoutMarginPx.Left != newMarginLeft || mLayoutMarginPx.Right != newMarginRight ) {
			mLayoutMarginPx.Left = newMarginLeft;
			mLayoutMarginPx.Right = newMarginRight;
			changed = true;
		}
	} else if ( mMarginAuto & MarginAuto::Left ) {
		Float availableWidth = parentSize.getWidth() - parentContentOffset.Left -
							   parentContentOffset.Right - getPixelsSize().getWidth() -
							   mLayoutMarginPx.Right;
		Float newMarginLeft = std::max( 0.f, availableWidth );
		if ( mLayoutMarginPx.Left != newMarginLeft ) {
			mLayoutMarginPx.Left = newMarginLeft;
			changed = true;
		}
	} else if ( mMarginAuto & MarginAuto::Right ) {
		Float availableWidth = parentSize.getWidth() - parentContentOffset.Left -
							   parentContentOffset.Right - getPixelsSize().getWidth() -
							   mLayoutMarginPx.Left;
		Float newMarginRight = std::max( 0.f, availableWidth );
		if ( mLayoutMarginPx.Right != newMarginRight ) {
			mLayoutMarginPx.Right = newMarginRight;
			changed = true;
		}
	}

	if ( ( mMarginAuto & MarginAuto::Top ) && ( mMarginAuto & MarginAuto::Bottom ) ) {
		Float availableHeight = parentSize.getHeight() - parentContentOffset.Top -
								parentContentOffset.Bottom - getPixelsSize().getHeight();
		Float newMarginTop = availableHeight > 0 ? availableHeight / 2.f : 0.f;
		Float newMarginBottom = availableHeight > 0 ? availableHeight / 2.f : 0.f;
		if ( mLayoutMarginPx.Top != newMarginTop || mLayoutMarginPx.Bottom != newMarginBottom ) {
			mLayoutMarginPx.Top = newMarginTop;
			mLayoutMarginPx.Bottom = newMarginBottom;
			changed = true;
		}
	} else if ( mMarginAuto & MarginAuto::Top ) {
		Float availableHeight = parentSize.getHeight() - parentContentOffset.Top -
								parentContentOffset.Bottom - getPixelsSize().getHeight() -
								mLayoutMarginPx.Bottom;
		Float newMarginTop = std::max( 0.f, availableHeight );
		if ( mLayoutMarginPx.Top != newMarginTop ) {
			mLayoutMarginPx.Top = newMarginTop;
			changed = true;
		}
	} else if ( mMarginAuto & MarginAuto::Bottom ) {
		Float availableHeight = parentSize.getHeight() - parentContentOffset.Top -
								parentContentOffset.Bottom - getPixelsSize().getHeight() -
								mLayoutMarginPx.Top;
		Float newMarginBottom = std::max( 0.f, availableHeight );
		if ( mLayoutMarginPx.Bottom != newMarginBottom ) {
			mLayoutMarginPx.Bottom = newMarginBottom;
			changed = true;
		}
	}

	if ( changed ) {
		mLayoutMargin = PixelDensity::pxToDp( mLayoutMarginPx );
		onMarginChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}
}

void UIWidget::onParentSizeChange( const Vector2f& sizeChange ) {
	// A density change resolves anchors in its repair after the layout pass, from the kept
	// distances: a parent resized before that is not applied to them as a change.
	if ( !mUISceneNode || !mUISceneNode->mSettlingDensityGeometry )
		updateAnchors( sizeChange );
	if ( mMarginAuto != 0 )
		calculateAutoMargin();
	UINode::onParentSizeChange( sizeChange );
}

void UIWidget::onPositionChange() {
	recaptureAnchorsDistances();
	UINode::onPositionChange();
}

void UIWidget::onVisibilityChange() {
	recaptureAnchorsDistances();
	notifyLayoutAttrChange( toLayoutInvalidationFlags( LayoutInvalidationReason::SelfGeometry ) );
	notifyLayoutAttrChangeParent(
		toLayoutInvalidationFlags( LayoutInvalidationReason::NormalFlowChild ) );
	UINode::onVisibilityChange();
	notifyAccessibilityEvent( AccessibilityEvent::VisibilityChanged );
}

void UIWidget::onEnabledChange() {
	UINode::onEnabledChange();
	notifyAccessibilityEvent( AccessibilityEvent::EnabledChanged );
}

void UIWidget::onSizeChange() {
	onSizeChange( true );
}

Uint8 UIWidget::getAnchoredGeometry( Vector2f& pos, Sizef& size ) const {
	pos = mDpPos;
	size = mDpSize;
	if ( !mParentNode || ( mUISceneNode && mUISceneNode->getRoot() == this ) ||
		 !( mFlags & ( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT | UI_ANCHOR_BOTTOM ) ) )
		return 0;
	Uint8 axes = 0;
	const Sizef parentSize = PixelDensity::pxToDp( mParentNode->getPixelsSize() );
	// A parent that positions its children may have moved it: the leading gaps are the kept ones.
	const bool parentOwnsPosition =
		mParentNode->isUINode() && mParentNode->asType<UINode>()->ownsChildPosition();
	const Float left = parentOwnsPosition ? mAnchorDistancesDp.Left : mDpPos.x;
	const Float top = parentOwnsPosition ? mAnchorDistancesDp.Top : mDpPos.y;
	if ( !( mFlags & UI_ANCHOR_LEFT ) ) {
		pos.x = parentSize.x - mAnchorDistancesDp.Right - PixelDensity::pxToDp( mSize.x );
		axes |= PhysicalPositionX;
	} else if ( mFlags & UI_ANCHOR_RIGHT ) {
		size.x = eemax( sizeLimits().minSize.x, parentSize.x - left - mAnchorDistancesDp.Right );
		axes |= PhysicalWidth;
	}
	if ( !( mFlags & UI_ANCHOR_TOP ) ) {
		pos.y = parentSize.y - mAnchorDistancesDp.Bottom - PixelDensity::pxToDp( mSize.y );
		axes |= PhysicalPositionY;
	} else if ( mFlags & UI_ANCHOR_BOTTOM ) {
		size.y = eemax( sizeLimits().minSize.y, parentSize.y - top - mAnchorDistancesDp.Bottom );
		axes |= PhysicalHeight;
	}
	return axes;
}

void UIWidget::onAfterPixelDensityLayout() {
	UINode::onAfterPixelDensityLayout();
	// Anchors resolve once, against the parent's final size, through the setters. An axis a
	// collapsed parent has no size on yet is left until it has one; a layout that positions its
	// children keeps the positions it packed.
	Vector2f pos;
	Sizef size;
	Uint8 axes = getAnchoredGeometry( pos, size );
	if ( !axes )
		return;
	if ( mParentNode->getPixelsSize().x <= 0.f )
		axes &= ~( PhysicalPositionX | PhysicalWidth );
	if ( mParentNode->getPixelsSize().y <= 0.f )
		axes &= ~( PhysicalPositionY | PhysicalHeight );
	if ( mParentNode->isUINode() && mParentNode->asType<UINode>()->ownsChildPosition() )
		axes &= ~PhysicalPosition;
	// The whole node is sized, as anchors measure it (a window with its decoration), in the units
	// its axes have, as the anchors size it at runtime; an axis left out is not refitted.
	if ( const Uint8 sizedAxes = axes & PhysicalSize )
		setRepairedPixelsSize( PixelDensity::dpToPx( size ), sizedAxes );
	if ( !( axes & PhysicalPosition ) )
		return;
	if ( axes & PhysicalPositionX )
		mPhysicalGeometry &= ~PhysicalPositionX;
	else
		pos.x = mDpPos.x;
	if ( axes & PhysicalPositionY )
		mPhysicalGeometry &= ~PhysicalPositionY;
	else
		pos.y = mDpPos.y;
	if ( pos == mDpPos )
		return;
	mDpPos = pos;
	Transformable::setPosition(
		{ mPhysicalGeometry & PhysicalPositionX ? mPosition.x : PixelDensity::dpToPx( mDpPos.x ),
		  mPhysicalGeometry & PhysicalPositionY ? mPosition.y
												: PixelDensity::dpToPx( mDpPos.y ) } );
	invalidateParentSubtreeFit();
	setDirty();
	onPositionChange();
}

void UIWidget::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UINode::onPixelDensityChange( oldDensity, newDensity );
	const auto repairEdges = []( Rectf& logical, Rectf& physical, Uint8 physicalEdges ) {
		Float Rectf::* const edges[] = { &Rectf::Left, &Rectf::Right, &Rectf::Top, &Rectf::Bottom };
		for ( Uint8 i = 0; i < 4; ++i ) {
			if ( physicalEdges & ( 1 << i ) )
				logical.*edges[i] = PixelDensity::pxToDp( physical.*edges[i] );
			else
				physical.*edges[i] = eeceil( PixelDensity::dpToPx( logical.*edges[i] ) );
		}
	};
	if ( mShadow )
		mShadow->offset *= newDensity / oldDensity;
	repairEdges( mPadding, mPaddingPx, mPhysicalEdges & 0x0f );
	repairEdges( mLayoutMargin, mLayoutMarginPx, mPhysicalEdges >> 4 );
	// Anchors retain logical edge distances, including across a root viewport whose physical
	// size stays fixed. Recomputing distances from the new geometry here would lose that source.
	// A scene's density change resolves them after its layout pass, against final parent sizes
	// (onAfterPixelDensityLayout); a rebind into another scene has no such pass, so here, against
	// the parent repaired before.
	if ( !mUISceneNode || !mUISceneNode->mDensityTransition ) {
		Vector2f pos;
		Sizef size;
		if ( const Uint8 axes = getAnchoredGeometry( pos, size ) ) {
			mDpPos = pos;
			mDpSize = size;
			mPhysicalGeometry &= ~axes;
			rebuildPixelDensityGeometry();
		}
	}
	if ( mBorder )
		mBorder->invalidate();
	if ( mBackground )
		mBackground->invalidate();
	if ( mForeground )
		mForeground->invalidate();
	notifyLayoutAttrChange();
}

void UIWidget::onSizeChange( bool notifyLayout ) {
	if ( mMarginAuto != 0 )
		calculateAutoMargin();
	UINode::onSizeChange();

	if ( mBorder != NULL )
		mBorder->invalidate();

	if ( mBackground != NULL )
		mBackground->invalidate();

	if ( mForeground != NULL )
		mForeground->invalidate();

	if ( notifyLayout )
		notifyLayoutAttrChange( LayoutInvalidation::Self );
}

void UIWidget::onSizePolicyChange() {}

void UIWidget::onAutoSize() {}

void UIWidget::onWidgetCreated() {}

void UIWidget::notifyLayoutAttrChange() {
	notifyLayoutAttrChange( toLayoutInvalidationFlags( LayoutInvalidationReason::SelfGeometry ) |
							toLayoutInvalidationFlags( LayoutInvalidationReason::IntrinsicSize ) );
}

void UIWidget::notifyLayoutAttrChange( LayoutInvalidationFlags reasons ) {
	if ( reasons & toLayoutInvalidationFlags( LayoutInvalidationReason::IntrinsicSize ) )
		invalidateIntrinsicSize();

	if ( 0 == mAttributesTransactionCount ) {
		NodeMessage msg( this, NodeMessage::LayoutAttributeChange, reasons );
		messagePost( &msg );
	} else {
		mPendingLayoutReasons |= reasons;
		mFlags |= UI_ATTRIBUTE_CHANGED;
	}
}

void UIWidget::notifyLayoutAttrChangeParent() {
	notifyLayoutAttrChangeParent(
		toLayoutInvalidationFlags( LayoutInvalidationReason::NormalFlowChild ) |
		toLayoutInvalidationFlags( LayoutInvalidationReason::IntrinsicSize ) );
}

void UIWidget::notifyLayoutAttrChangeParent( LayoutInvalidationFlags reasons ) {
	if ( NULL == mParentNode )
		return;

	if ( reasons & toLayoutInvalidationFlags( LayoutInvalidationReason::IntrinsicSize ) )
		invalidateIntrinsicSize();

	if ( 0 == mAttributesTransactionCount ) {
		NodeMessage msg( this, NodeMessage::LayoutAttributeChange, reasons );
		mParentNode->messagePost( &msg );
	} else {
		mPendingParentLayoutReasons |= reasons;
		mFlags |= UI_PARENT_ATTRIBUTE_CHANGED;
	}
}

Float UIWidget::getMinIntrinsicWidth() const {
	if ( mWidthPolicy == SizePolicy::Fixed )
		return mSize.x;
	return 0.f;
}

Float UIWidget::getMaxIntrinsicWidth() const {
	if ( mWidthPolicy == SizePolicy::Fixed )
		return mSize.x;
	return 0.f;
}

void UIWidget::invalidateIntrinsicSize() {
	mIntrinsicWidthsDirty = true;
}

void UIWidget::updateAnchors( const Vector2f& sizeChange ) {
	if ( !( mFlags & ( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT | UI_ANCHOR_BOTTOM ) ) )
		return;

	Sizef newSize( getSize() );

	if ( !( mFlags & UI_ANCHOR_LEFT ) ) {
		setInternalPosition( Vector2f( mDpPos.x += sizeChange.x, mDpPos.y ) );
	}

	if ( mFlags & UI_ANCHOR_RIGHT ) {
		if ( NULL != mParentNode ) {
			newSize.x = mParentNode->getSize().getWidth() - mDpPos.x - mAnchorDistancesDp.Right;

			if ( newSize.x < sizeLimits().minSize.getWidth() )
				newSize.x = sizeLimits().minSize.getWidth();
		}
	}

	if ( !( mFlags & UI_ANCHOR_TOP ) ) {
		setInternalPosition( Vector2f( mDpPos.x, mDpPos.y += sizeChange.y ) );
	}

	if ( mFlags & UI_ANCHOR_BOTTOM ) {
		if ( NULL != mParentNode ) {
			newSize.y = mParentNode->getSize().y - mDpPos.y - mAnchorDistancesDp.Bottom;

			if ( newSize.y < sizeLimits().minSize.getHeight() )
				newSize.y = sizeLimits().minSize.getHeight();
		}
	}

	if ( newSize != getSize() )
		setSize( newSize );
}

void UIWidget::alignAgainstLayout() {
	Vector2f pos = mPosition;
	const Sizef parentSize( getParent()->getPixelsSize() );
	const Sizef size( getPixelsSize() );
	Rectf parentContentOffset = Rectf::Zero;

	if ( getParent()->isWidget() )
		parentContentOffset = getParent()->asType<UIWidget>()->getPixelsContentOffset();

	const Float parentContentWidth =
		parentSize.getWidth() - parentContentOffset.Left - parentContentOffset.Right;
	const Float parentContentHeight =
		parentSize.getHeight() - parentContentOffset.Top - parentContentOffset.Bottom;

	switch ( Font::getHorizontalAlign( mLayoutGravity ) ) {
		case UI_HALIGN_CENTER:
			pos.x = parentContentOffset.Left + ( parentContentWidth - size.getWidth() ) / 2;
			break;
		case UI_HALIGN_RIGHT:
			pos.x = parentSize.getWidth() - parentContentOffset.Right - size.getWidth() -
					mLayoutMarginPx.Right;
			break;
		case UI_HALIGN_LEFT:
			pos.x = parentContentOffset.Left + mLayoutMarginPx.Left;
			break;
	}

	switch ( Font::getVerticalAlign( mLayoutGravity ) ) {
		case UI_VALIGN_CENTER:
			pos.y = parentContentOffset.Top + ( parentContentHeight - size.getHeight() ) / 2;
			break;
		case UI_VALIGN_BOTTOM:
			pos.y = parentSize.getHeight() - parentContentOffset.Bottom - size.getHeight() -
					mLayoutMarginPx.Bottom;
			break;
		case UI_VALIGN_TOP:
			pos.y = parentContentOffset.Top + mLayoutMarginPx.Top;
			break;
	}

	setPixelsPosition( pos );
}

void UIWidget::reportStyleStateChange( bool disableAnimations, bool forceReApplyStyles ) {
	if ( NULL != mStyle && !mStyle->isChangingState() ) {
		bool hasAnimDisabled = mStyle->getDisableAnimations();
		if ( disableAnimations )
			mStyle->setDisableAnimations( disableAnimations );
		if ( forceReApplyStyles )
			mStyle->setForceReapplyProperties( true );
		mStyle->onStateChange();
		if ( disableAnimations )
			mStyle->setDisableAnimations( hasAnimDisabled );
	}
}

bool UIWidget::isSceneNodeLoading() const {
	return NULL != mUISceneNode ? mUISceneNode->isLoading() : false;
}

const Rectf& UIWidget::getPadding() const {
	return mPadding;
}

const Rectf& UIWidget::getPixelsPadding() const {
	return mPaddingPx;
}

Rectf UIWidget::getPixelsContentOffset() const {
	Rectf offset = getPixelsPadding();
	if ( hasBorder() ) {
		const auto& b = getBorder()->getBorders();
		offset.Left += b.left.width;
		offset.Right += b.right.width;
		offset.Top += b.top.width;
		offset.Bottom += b.bottom.width;
	}
	return offset;
}

UIWidget* UIWidget::setPadding( const Rectf& padding ) {
	mPhysicalEdges &= ~0x0f;
	if ( padding != mPadding ) {
		mPadding = padding;
		mPaddingPx = PixelDensity::dpToPx( mPadding ).ceil();
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setPaddingLeft( const Float& paddingLeft ) {
	mPhysicalEdges &= ~0x01;
	if ( paddingLeft != mPadding.Left ) {
		mPadding.Left = paddingLeft;
		mPaddingPx.Left = eeceil( PixelDensity::dpToPx( mPadding.Left ) );
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setPaddingRight( const Float& paddingRight ) {
	mPhysicalEdges &= ~0x02;
	if ( paddingRight != mPadding.Right ) {
		mPadding.Right = paddingRight;
		mPaddingPx.Right = eeceil( PixelDensity::dpToPx( mPadding.Right ) );
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setPaddingTop( const Float& paddingTop ) {
	mPhysicalEdges &= ~0x04;
	if ( paddingTop != mPadding.Top ) {
		mPadding.Top = paddingTop;
		mPaddingPx.Top = eeceil( PixelDensity::dpToPx( mPadding.Top ) );
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setPaddingBottom( const Float& paddingBottom ) {
	mPhysicalEdges &= ~0x08;
	if ( paddingBottom != mPadding.Bottom ) {
		mPadding.Bottom = paddingBottom;
		mPaddingPx.Bottom = eeceil( PixelDensity::dpToPx( mPadding.Bottom ) );
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setPaddingPixels( const Rectf& padding ) {
	mPhysicalEdges |= 0x0f;
	if ( padding != mPaddingPx ) {
		mPaddingPx = padding;
		mPadding = PixelDensity::pxToDp( mPaddingPx ).ceil();
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setPaddingPixelsLeft( const Float& paddingLeft ) {
	mPhysicalEdges |= 0x01;
	if ( paddingLeft != mPaddingPx.Left ) {
		mPaddingPx.Left = paddingLeft;
		mPadding.Left = eeceil( PixelDensity::pxToDp( mPaddingPx.Left ) );
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setPaddingPixelsRight( const Float& paddingRight ) {
	mPhysicalEdges |= 0x02;
	if ( paddingRight != mPaddingPx.Right ) {
		mPaddingPx.Right = paddingRight;
		mPadding.Right = eeceil( PixelDensity::pxToDp( mPaddingPx.Right ) );
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setPaddingPixelsTop( const Float& paddingTop ) {
	mPhysicalEdges |= 0x04;
	if ( paddingTop != mPaddingPx.Top ) {
		mPaddingPx.Top = paddingTop;
		mPadding.Top = eeceil( PixelDensity::pxToDp( mPaddingPx.Top ) );
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

UIWidget* UIWidget::setPaddingPixelsBottom( const Float& paddingBottom ) {
	mPhysicalEdges |= 0x08;
	if ( paddingBottom != mPaddingPx.Bottom ) {
		mPaddingPx.Bottom = paddingBottom;
		mPadding.Bottom = eeceil( PixelDensity::pxToDp( mPaddingPx.Bottom ) );
		onAutoSize();
		onPaddingChange();
		notifyLayoutAttrChange( LayoutInvalidation::Self );
	}

	return this;
}

const std::string& UIWidget::getStyleSheetId() const {
	return mId;
}

const std::string& UIWidget::getStyleSheetTag() const {
	return mTag;
}

std::vector<const char*> UIWidget::getStyleSheetPseudoClassesStrings() const {
	return StyleSheetSelectorRule::fromPseudoClass( mPseudoClasses );
}

bool UIWidget::isWidgetElement() const {
	return !isTextNode();
}

bool UIWidget::isInlineDisplay() const {
	if ( isTextNode() )
		return true;
	if ( isType( UI_TYPE_HTML_WIDGET ) ) {
		auto* htmlWidget = static_cast<const UIHTMLWidget*>( this );
		if ( htmlWidget->getCSSFloat() != CSSFloat::None || htmlWidget->isOutOfFlow() )
			return false;
		CSSDisplay d = htmlWidget->getDisplay();
		return d == CSSDisplay::Inline || d == CSSDisplay::InlineBlock;
	}
	return false;
}

Uint32 UIWidget::getElementIndex() const {
	Uint32 index = 0;
	if ( NULL != mParentNode ) {
		Node* parentChild = mParentNode->getFirstChild();
		while ( parentChild != NULL ) {
			if ( parentChild == this )
				return index;
			if ( parentChild->isWidget() && !parentChild->isTextNode() )
				index++;
			parentChild = parentChild->getNextNode();
		}
	}
	return 0;
}

Uint32 UIWidget::getElementOfTypeIndex() const {
	Uint32 index = 0;
	if ( NULL != mParentNode ) {
		Node* parentChild = mParentNode->getFirstChild();
		Uint32 type = getType();
		while ( parentChild != NULL ) {
			if ( parentChild == this )
				return index;
			if ( parentChild->getType() == type && parentChild->isWidget() &&
				 !parentChild->isTextNode() )
				index++;
			parentChild = parentChild->getNextNode();
		}
	}
	return 0;
}

Uint32 UIWidget::getChildElementCount() const {
	Uint32 count = 0;
	Node* child = mChild;
	while ( NULL != child ) {
		if ( child->isWidget() && !child->isTextNode() )
			count++;
		child = child->getNextNode();
	}
	return count;
}

Uint32 UIWidget::getChildElementOfTypeCount( const Uint32& type ) const {
	Uint32 count = 0;
	Node* child = mChild;
	while ( NULL != child ) {
		if ( child->getType() == type && child->isWidget() && !child->isTextNode() )
			count++;
		child = child->getNextNode();
	}
	return count;
}

void UIWidget::updatePseudoClasses() {
	mPseudoClasses = 0;

	if ( mState & UIState::StateFlagHover )
		mPseudoClasses |= StyleSheetSelectorRule::PseudoClasses::Hover;

	if ( mState & UIState::StateFlagFocus ) {
		mPseudoClasses |= StyleSheetSelectorRule::PseudoClasses::Focus;
		if ( mFocusVisible )
			mPseudoClasses |= StyleSheetSelectorRule::PseudoClasses::FocusVisible;
	}

	if ( mState & UIState::StateFlagFocusWithin )
		mPseudoClasses |= StyleSheetSelectorRule::PseudoClasses::FocusWithin;

	if ( mState & UIState::StateFlagSelected )
		mPseudoClasses |= StyleSheetSelectorRule::PseudoClasses::Selected;

	if ( mState & UIState::StateFlagPressed )
		mPseudoClasses |= StyleSheetSelectorRule::PseudoClasses::Pressed;

	if ( mState & UIState::StateFlagDisabled )
		mPseudoClasses |= StyleSheetSelectorRule::PseudoClasses::Disabled;

	if ( mState & UIState::StateFlagLink )
		mPseudoClasses |= StyleSheetSelectorRule::PseudoClasses::Link;

	if ( mState & UIState::StateFlagVisited )
		mPseudoClasses |= StyleSheetSelectorRule::PseudoClasses::Visited;

	invalidateDraw();
}

UIWidget* UIWidget::resetClass() {
	if ( !mClasses.empty() ) {
		mClasses.clear();
		mClassHashes.clear();
		mClassHashes.shrink_to_fit();
		if ( !isSceneNodeLoading() && !isLoadingState() ) {
			getUISceneNode()->invalidateStyle( this );
			getUISceneNode()->invalidateStyleState( this );
		}

		onClassChange();
	}
	return this;
}

UIWidget* UIWidget::setClass( const std::string& cls ) {
	size_t oldClassesCount = mClasses.size();
	if ( mClasses.size() != 1 || mClasses[0] != cls ) {
		bool isSet = false;
		mClasses.clear();
		if ( !cls.empty() ) {
			mClasses.push_back( cls );
			isSet = true;

			if ( !isSceneNodeLoading() && !isLoadingState() ) {
				getUISceneNode()->invalidateStyle( this );
				getUISceneNode()->invalidateStyleState( this );
			}
		}
		rebuildClassHashes();
		if ( oldClassesCount != mClasses.size() || isSet )
			onClassChange();
	}
	return this;
}

UIWidget* UIWidget::setClass( std::string&& cls ) {
	size_t oldClassesCount = mClasses.size();
	if ( mClasses.size() != 1 || mClasses[0] != cls ) {
		bool isSet = false;
		mClasses.clear();
		if ( !cls.empty() ) {
			mClasses.emplace_back( std::move( cls ) );
			isSet = true;

			if ( !isSceneNodeLoading() && !isLoadingState() ) {
				getUISceneNode()->invalidateStyle( this );
				getUISceneNode()->invalidateStyleState( this );
			}
		}
		rebuildClassHashes();
		if ( oldClassesCount != mClasses.size() || isSet )
			onClassChange();
	}
	return this;
}

UIWidget* UIWidget::setClasses( const std::vector<std::string>& classes ) {
	return setClasses( SmallVector<std::string, 1>( classes.begin(), classes.end() ) );
}

UIWidget* UIWidget::setClasses( std::initializer_list<std::string> classes ) {
	return setClasses( SmallVector<std::string, 1>( classes.begin(), classes.end() ) );
}

UIWidget* UIWidget::setClasses( const SmallVector<std::string, 1>& classes ) {
	if ( mClasses != classes ) {
		mClasses = classes;
		rebuildClassHashes();

		if ( !isSceneNodeLoading() && !isLoadingState() ) {
			getUISceneNode()->invalidateStyle( this );
			getUISceneNode()->invalidateStyleState( this );
		}

		onClassChange();
	}
	return this;
}

UIWidget* UIWidget::addClass( const std::string& cls ) {
	if ( !cls.empty() && !hasClass( cls ) ) {
		mClasses.push_back( cls );
		rebuildClassHashes();

		if ( !isSceneNodeLoading() && !isLoadingState() ) {
			getUISceneNode()->invalidateStyle( this );
			getUISceneNode()->invalidateStyleState( this );
		}

		onClassChange();
	}
	return this;
}

UIWidget* UIWidget::addClasses( const std::vector<std::string>& classes ) {
	if ( !classes.empty() ) {
		bool classesChanged = false;
		for ( auto cit = classes.begin(); cit != classes.end(); ++cit ) {
			const std::string& cls = *cit;

			if ( !cls.empty() && !hasClass( cls ) ) {
				mClasses.push_back( cls );
				classesChanged = true;
			}
		}
		if ( classesChanged )
			rebuildClassHashes();

		if ( !isSceneNodeLoading() && !isLoadingState() ) {
			getUISceneNode()->invalidateStyle( this );
			getUISceneNode()->invalidateStyleState( this );
		}

		onClassChange();
	}
	return this;
}

UIWidget* UIWidget::removeClass( const std::string& cls ) {
	if ( hasClass( cls ) ) {
		mClasses.erase( std::find( mClasses.begin(), mClasses.end(), cls ) );
		rebuildClassHashes();

		if ( !isSceneNodeLoading() && !isLoadingState() ) {
			getUISceneNode()->invalidateStyle( this );
			getUISceneNode()->invalidateStyleState( this );
		}

		onClassChange();
	}
	return this;
}

UIWidget* UIWidget::removeClasses( const std::vector<std::string>& classes ) {
	if ( !classes.empty() ) {
		bool classesChanged = false;
		for ( auto cit = classes.begin(); cit != classes.end(); ++cit ) {
			const std::string& cls = *cit;

			if ( !cls.empty() ) {
				auto found = std::find( mClasses.begin(), mClasses.end(), cls );

				if ( found != mClasses.end() ) {
					mClasses.erase( found );
					classesChanged = true;
				}
			}
		}
		if ( classesChanged )
			rebuildClassHashes();

		if ( !isSceneNodeLoading() && !isLoadingState() ) {
			getUISceneNode()->invalidateStyle( this );
			getUISceneNode()->invalidateStyleState( this );
		}

		onClassChange();
	}
	return this;
}

bool UIWidget::hasClass( const std::string_view& cls ) const {
	return std::find( mClasses.begin(), mClasses.end(), cls ) != mClasses.end();
}

void UIWidget::toggleClass( const std::string& cls ) {
	if ( hasClass( cls ) ) {
		removeClass( cls );
	} else {
		addClass( cls );
	}
}

bool UIWidget::hasPseudoClass( const std::string& pseudoCls ) const {
	const Uint32 mask = StyleSheetSelectorRule::pseudoClassMask( pseudoCls );
	return ( StyleSheetSelectorRule::effectivePseudoClasses( *this, mask ) & mask ) != 0;
}

bool UIWidget::hasPseudoClass( StyleSheetSelectorRule::PseudoClasses pseudoCls ) const {
	return ( mPseudoClasses & static_cast<Uint32>( pseudoCls ) ) != 0;
}

bool UIWidget::isTooltipEnabled() const {
	return ( mFlags & UI_TOOLTIP_ENABLED ) != 0;
}

void UIWidget::setTooltipEnabled( bool enabled ) {
	writeFlag( UI_TOOLTIP_ENABLED, enabled ? 1 : 0 );
	if ( mTooltip && mTooltip->isVisible() )
		mTooltip->setVisible( false );
}

void UIWidget::setElementTag( const std::string& tag ) {
	if ( mTag != tag ) {
		mTag = tag;
		mTagHash = String::hash( tag );
		// Some rules are going to be invalidated if the tag is changed
		if ( mSizeLimits ) {
			mSizeLimits->minWidthEq.clear();
			mSizeLimits->minHeightEq.clear();
			mSizeLimits->minSize = Sizef::Zero;
		}

		if ( !isSceneNodeLoading() && !isLoadingState() ) {
			getUISceneNode()->invalidateStyle( this );
			getUISceneNode()->invalidateStyleState( this );
		}

		onTagChange();
	}
}

const SmallVector<std::string, 1>& UIWidget::getClasses() const {
	return mClasses;
}

void UIWidget::rebuildClassHashes() {
	mClassHashes.clear();
	mClassHashes.reserve( mClasses.size() );
	for ( const auto& cls : mClasses )
		mClassHashes.push_back( String::hash( cls ) );
	std::sort( mClassHashes.begin(), mClassHashes.end() );
	mClassHashes.erase( std::unique( mClassHashes.begin(), mClassHashes.end() ),
						mClassHashes.end() );
	mClassHashes.shrink_to_fit();
}

void UIWidget::pushState( const Uint32& State, bool emitEvent ) {
	if ( !( mState & ( 1 << State ) ) ) {
		mState |= 1 << State;

		if ( NULL != mSkinState )
			mSkinState->pushState( State );

		if ( NULL != mStyle ) {
			if ( !( State == UIState::StateHover && !isMouseOverMeOrChildren() ) ) {
				updatePseudoClasses();
				mStyle->pushState( State );
			}
		}

		if ( emitEvent ) {
			onStateChange();
		} else {
			invalidateDraw();
		}
	}
}

void UIWidget::popState( const Uint32& State, bool emitEvent ) {
	if ( mState & ( 1 << State ) ) {
		mState &= ~( 1 << State );

		if ( NULL != mSkinState )
			mSkinState->popState( State );

		if ( NULL != mStyle ) {
			if ( !( State == UIState::StateHover && isMouseOverMeOrChildren() ) ) {
				updatePseudoClasses();
				mStyle->popState( State );
			}
		}

		if ( emitEvent ) {
			onStateChange();
		} else {
			invalidateDraw();
		}
	}
}

bool UIWidget::isFocusAlwaysVisible() const {
	return false;
}

Uint32 UIWidget::onFocus( NodeFocusReason reason ) {
	// Focus given from code shows when it answers the keyboard, such as a shortcut or a menu opened
	// with a key.
	mFocusVisible = reason == NodeFocusReason::Tab || isFocusAlwaysVisible() ||
					( reason == NodeFocusReason::Unknown && NULL != getEventDispatcher() &&
					  getEventDispatcher()->wasKeyboardUsedLast() );

	pushState( UIState::StateFocusWithin );
	sendCommonEvent( Event::OnFocusWithin );

	Node* parent = mParentNode;
	while ( parent ) {
		if ( parent->isUINode() ) {
			parent->asType<UINode>()->pushState( UIState::StateFocusWithin );
			parent->asType<UINode>()->sendCommonEvent( Event::OnFocusWithin );
		}
		parent = parent->getParent();
	}

	auto result = UINode::onFocus( reason );
	notifyAccessibilityEvent( AccessibilityEvent::FocusChanged );
	return result;
}

Uint32 UIWidget::onFocusLoss() {
	popState( UIState::StateFocusWithin );
	sendCommonEvent( Event::OnFocusWithinLoss );

	Node* parent = mParentNode;
	while ( parent ) {
		if ( parent->isUINode() ) {
			parent->asType<UINode>()->popState( UIState::StateFocusWithin );
			parent->asType<UINode>()->sendCommonEvent( Event::OnFocusWithinLoss );
		}
		parent = parent->getParent();
	}

	auto result = UINode::onFocusLoss();
	notifyAccessibilityEvent( AccessibilityEvent::FocusChanged );
	return result;
}

UIStyle* UIWidget::getUIStyle() const {
	return mStyle;
}

Color UIWidget::themeColor( const std::string& variable, Color fallback ) const {
	return mStyle ? mStyle->getColorVariable( variable, fallback ) : fallback;
}

void UIWidget::reloadStyle( bool reloadChildren, bool disableAnimations, bool reportStateChange,
							bool forceReApplyProperties, bool resetPropertyCache ) {
	createStyle();

	if ( NULL == mStyle )
		return;

	mStyle->load();

	if ( resetPropertyCache )
		mStyle->resetCachedProperties();

	if ( reportStateChange )
		reportStyleStateChange( disableAnimations, forceReApplyProperties );

	if ( NULL != getFirstChild() && reloadChildren ) {
		Node* child = getFirstChild();

		while ( NULL != child ) {
			if ( child->isWidget() )
				child->asType<UIWidget>()->reloadStyle( reloadChildren, disableAnimations,
														reportStateChange, forceReApplyProperties,
														resetPropertyCache );

			child = child->getNextNode();
		}
	}
}

void UIWidget::onPaddingChange() {
	sendCommonEvent( Event::OnPaddingChange );
	invalidateDraw();
}

void UIWidget::onMarginChange() {
	sendCommonEvent( Event::OnMarginChange );
	invalidateDraw();
}

void UIWidget::onThemeLoaded() {}

void UIWidget::onUISceneNodeChange( UISceneNode* scene ) {
	// Dirty queues belong to the local scene, even when embedded scenes share an accessibility
	// manager. Otherwise deletion in the new scene leaves stale pointers queued in the old one.
	if ( mUISceneNode )
		mUISceneNode->removeWidgetFromDirtyQueues( this );

	// Lifecycle bookkeeping never creates a manager, even with accessibility disabled.
	auto* previousManager =
		mUISceneNode ? mUISceneNode->getExistingAccessibilityManager() : nullptr;
	if ( !previousManager )
		return;
	auto* nextManager = scene ? scene->getExistingAccessibilityManager() : nullptr;
	if ( previousManager != nextManager ) {
		// Descendants have rebound and can have registered this parent during their removal.
		// Erase its old identity afterwards, while its local scene pointer still names that owner.
		previousManager->onWidgetDelete( this );
	}
}

void UIWidget::onParentChange() {
	if ( !isSceneNodeLoading() && !isLoadingState() ) {
		getUISceneNode()->invalidateStyle( this, true );
		getUISceneNode()->invalidateStyleState( this, true, true );
	}
}

void UIWidget::onClassChange() {
	sendCommonEvent( Event::OnClassChange );
}

void UIWidget::onTagChange() {
	sendCommonEvent( Event::OnTagChange );
}

void UIWidget::beginAttributesTransaction() {
	mAttributesTransactionCount++;
}

void UIWidget::onAttributesTransactionEnd() {}

std::optional<StyleSheetProperty> UIWidget::getDeclaredLayoutSize( bool horizontal ) const {
	const StyleSheetProperty* cascaded =
		mStyle ? mStyle->getCascadedProperty( horizontal ? PropertyId::LayoutWidth
														 : PropertyId::LayoutHeight )
			   : nullptr;
	if ( !cascaded )
		return {};
	std::optional<StyleSheetProperty> declared( *cascaded );
	mStyle->applyVarValues( &*declared );
	return declared;
}

void UIWidget::applyMaxSize( const std::string& maximum, bool horizontal ) {
	const std::string& limit = horizontal ? sizeLimits().maxWidthEq : sizeLimits().maxHeightEq;
	const auto along = [horizontal]( const Sizef& size ) {
		return horizontal ? size.getWidth() : size.getHeight();
	};
	const bool wasLimited = !limit.empty();
	const Float previous = along( getMaxSize() );
	if ( horizontal )
		setMaxWidthEq( maximum );
	else
		setMaxHeightEq( maximum );

	// Any other size is found again by the widget or its layout, within the new maximum.
	if ( ( horizontal ? mWidthPolicy : mHeightPolicy ) != SizePolicy::Fixed )
		return;

	if ( wasLimited && std::abs( along( getSize() ) - previous ) <= 0.01f &&
		 ( limit.empty() || along( getMaxSize() ) > previous ) ) {
		const auto declared = getDeclaredLayoutSize( horizontal );
		if ( declared && sizeLengthAsDp( this, *declared ) > previous )
			applyProperty( *declared );
		return;
	}

	// A share of a parent with no size yet is no limit: the size would not come back once it has.
	if ( limit.empty() || ( limit.find( '%' ) != std::string::npos &&
							( !getParent() || along( getParent()->getSize() ) <= 0 ) ) )
		return;
	fitSizeToLimits();
}

void UIWidget::shrinkToMinSize( Float previous, Float minimum, bool horizontal, bool resize ) {
	// A minimum size only ever grows a widget, so one at the old minimum would keep that size when
	// the minimum shrinks, as when a theme replaces another. Its layout sizes it again from its
	// content. Only a widget that sizes itself is brought down to the new minimum here, to grow
	// back from: any other may have been given exactly the old minimum, which is not its to undo.
	if ( minimum >= previous )
		return;
	const SizePolicy policy = horizontal ? mWidthPolicy : mHeightPolicy;
	const Float size = horizontal ? getSize().getWidth() : getSize().getHeight();
	if ( std::abs( size - previous ) > 0.01f )
		return;
	if ( policy == SizePolicy::Fixed ) {
		// A size its style declares, which the old minimum was covering, shows again.
		const auto declared = getDeclaredLayoutSize( horizontal );
		if ( declared && sizeLengthAsDp( this, *declared ) < previous )
			applyProperty( *declared );
		return;
	}
	if ( policy != SizePolicy::WrapContent )
		return;
	if ( resize ) {
		if ( horizontal )
			setWidth( minimum );
		else
			setHeight( minimum );
	}
	notifyLayoutAttrChange();
}

void UIWidget::endAttributesTransaction() {
	eeASSERT( mAttributesTransactionCount > 0 );
	mAttributesTransactionCount--;

	if ( 0 == mAttributesTransactionCount ) {
		// Reconcile interdependent properties against the complete, final style
		// before emitting the accumulated layout notifications so that any change
		// triggered by the reconciliation is folded into the same pending flags.
		onAttributesTransactionEnd();

		if ( mFlags & UI_ATTRIBUTE_CHANGED ) {
			LayoutInvalidationFlags reasons = mPendingLayoutReasons;
			mPendingLayoutReasons = 0;
			notifyLayoutAttrChange( reasons ? reasons : LayoutInvalidation::Self );
			mFlags &= ~UI_ATTRIBUTE_CHANGED;
		}

		if ( mFlags & UI_PARENT_ATTRIBUTE_CHANGED ) {
			LayoutInvalidationFlags reasons = mPendingParentLayoutReasons;
			mPendingParentLayoutReasons = 0;
			notifyLayoutAttrChangeParent( reasons ? reasons
												  : LayoutInvalidation::ParentChildChange );
			mFlags &= ~UI_PARENT_ATTRIBUTE_CHANGED;
		}
	}
}

const Uint32& UIWidget::getStyleState() const {
	return NULL != mStyle ? mStyle->getCurrentState() : mState;
}

const Uint32& UIWidget::getStylePreviousState() const {
	return NULL != mStyle ? mStyle->getPreviousState() : mState;
}

WidgetQueryResult UIWidget::findAllByClass( const std::string& className ) {
	WidgetQueryResult widgets;

	if ( !isClosing() && hasClass( className ) && !inClosingTree() ) {
		widgets.push_back( this );
	}

	Node* child = mChild;

	while ( NULL != child ) {
		if ( child->isWidget() ) {
			WidgetQueryResult foundWidgets = child->asType<UIWidget>()->findAllByClass( className );

			if ( !foundWidgets.empty() )
				widgets.insert( widgets.end(), foundWidgets.begin(), foundWidgets.end() );
		}

		child = child->getNextNode();
	}

	return widgets;
}

WidgetQueryResult UIWidget::findAllByTag( const std::string& tag ) {
	WidgetQueryResult widgets;

	if ( !isClosing() && getElementTag() == tag && !inClosingTree() ) {
		widgets.push_back( this );
	}

	Node* child = mChild;

	while ( NULL != child ) {
		if ( child->isWidget() ) {
			WidgetQueryResult foundWidgets = child->asType<UIWidget>()->findAllByTag( tag );

			if ( !foundWidgets.empty() )
				widgets.insert( widgets.end(), foundWidgets.begin(), foundWidgets.end() );
		}

		child = child->getNextNode();
	}

	return widgets;
}

UIWidget* UIWidget::findByClass( const std::string& className ) {
	if ( !isClosing() && hasClass( className ) && !inClosingTree() ) {
		return this;
	} else {
		Node* child = mChild;

		while ( NULL != child ) {
			if ( child->isWidget() ) {
				UIWidget* foundWidget = child->asType<UIWidget>()->findByClass( className );

				if ( NULL != foundWidget )
					return foundWidget;
			}

			child = child->getNextNode();
		}
	}

	return NULL;
}

UIWidget* UIWidget::findByTag( const std::string& tag ) {
	if ( !isClosing() && getElementTag() == tag && !inClosingTree() ) {
		return this;
	} else {
		Node* child = mChild;

		while ( NULL != child ) {
			if ( child->isWidget() ) {
				UIWidget* foundWidget = child->asType<UIWidget>()->findByTag( tag );

				if ( NULL != foundWidget )
					return foundWidget;
			}

			child = child->getNextNode();
		}
	}

	return NULL;
}

UIWidget* UIWidget::querySelector( const CSS::StyleSheetSelector& selector ) {
	if ( !isClosing() && !inClosingTree() && selector.select( this ) ) {
		return this;
	} else {
		Node* child = mChild;

		while ( NULL != child ) {
			if ( child->isWidget() ) {
				UIWidget* foundWidget = child->asType<UIWidget>()->querySelector( selector );

				if ( NULL != foundWidget )
					return foundWidget;
			}

			child = child->getNextNode();
		}
	}

	return NULL;
}

WidgetQueryResult UIWidget::querySelectorAll( const CSS::StyleSheetSelector& selector ) {
	WidgetQueryResult widgets;

	if ( !isClosing() && !inClosingTree() && selector.select( this ) ) {
		widgets.push_back( this );
	}

	Node* child = mChild;

	while ( NULL != child ) {
		if ( child->isWidget() ) {
			WidgetQueryResult foundWidgets =
				child->asType<UIWidget>()->querySelectorAll( selector );

			if ( !foundWidgets.empty() )
				widgets.insert( widgets.end(), foundWidgets.begin(), foundWidgets.end() );
		}

		child = child->getNextNode();
	}

	return widgets;
}

bool UIWidget::checkPropertyDefinition( const StyleSheetProperty& property ) {
	if ( property.getPropertyDefinition() == NULL ) {
		Log::warning( "applyProperty: Property \"%s\" not defined!", property.getName().c_str() );
		return false;
	}
	return true;
}

void UIWidget::reportStyleStateChangeRecursive( bool disableAnimations, bool forceReApplyStyles ) {
	UIStyle::VariableWalkScope variableWalks;
	Node* childLoop = getFirstChild();
	while ( childLoop != NULL ) {
		if ( childLoop->isWidget() )
			childLoop->asType<UIWidget>()->reportStyleStateChangeRecursive( disableAnimations,
																			forceReApplyStyles );
		childLoop = childLoop->getNextNode();
	}
	reportStyleStateChange( disableAnimations, forceReApplyStyles );
}

UIWidget* UIWidget::querySelector( const std::string& selector ) {
	return querySelector( CSS::StyleSheetSelector( selector ) );
}

WidgetQueryResult UIWidget::querySelectorAll( const std::string& selector ) {
	return querySelectorAll( CSS::StyleSheetSelector( selector ) );
}

Cursor::Type UIWidget::getCursor() const {
	return static_cast<Cursor::Type>( mCursor );
}

std::vector<PropertyId> UIWidget::getPropertiesImplemented() const {
	return { PropertyId::X,
			 PropertyId::Y,
			 PropertyId::Width,
			 PropertyId::Height,
			 PropertyId::MarginLeft,
			 PropertyId::MarginTop,
			 PropertyId::MarginRight,
			 PropertyId::MarginBottom,
			 PropertyId::PaddingLeft,
			 PropertyId::PaddingTop,
			 PropertyId::PaddingRight,
			 PropertyId::PaddingBottom,
			 PropertyId::MarginInlineStart,
			 PropertyId::MarginInlineEnd,
			 PropertyId::PaddingInlineStart,
			 PropertyId::PaddingInlineEnd,
			 PropertyId::Direction,
			 PropertyId::MirrorOnRTL,
			 PropertyId::BackgroundColor,
			 PropertyId::BackgroundTint,
			 PropertyId::ForegroundColor,
			 PropertyId::ForegroundTint,
			 PropertyId::ForegroundTopLeftRadius,
			 PropertyId::ForegroundTopRightRadius,
			 PropertyId::ForegroundBottomLeftRadius,
			 PropertyId::ForegroundBottomRightRadius,
			 PropertyId::BorderType,
			 PropertyId::SkinColor,
			 PropertyId::Rotation,
			 PropertyId::Scale,
			 PropertyId::Opacity,
			 PropertyId::Cursor,
			 PropertyId::Visible,
			 PropertyId::Visibility,
			 PropertyId::Enabled,
			 PropertyId::AccessibilityLabel,
			 PropertyId::AccessibilityDescription,
			 PropertyId::AccessibilityHidden,
			 PropertyId::AccessibilityLabelledBy,
			 PropertyId::AccessibilityDescribedBy,
			 PropertyId::AccessibilityLive,
			 PropertyId::Theme,
			 PropertyId::Skin,
			 PropertyId::Flags,
			 PropertyId::BackgroundImage,
			 PropertyId::ForegroundImage,
			 PropertyId::BackgroundSize,
			 PropertyId::ForegroundSize,
			 PropertyId::BackgroundRepeat,
			 PropertyId::ForegroundRepeat,
			 PropertyId::LayoutWeight,
			 PropertyId::LayoutGravity,
			 PropertyId::LayoutWidth,
			 PropertyId::LayoutHeight,
			 PropertyId::Clip,
			 PropertyId::BackgroundPositionX,
			 PropertyId::BackgroundPositionY,
			 PropertyId::ForegroundPositionX,
			 PropertyId::ForegroundPositionY,
			 PropertyId::RotationOriginPointX,
			 PropertyId::RotationOriginPointY,
			 PropertyId::ScaleOriginPointX,
			 PropertyId::ScaleOriginPointY,
			 PropertyId::BlendMode,
			 PropertyId::MinWidth,
			 PropertyId::MaxWidth,
			 PropertyId::MinHeight,
			 PropertyId::MaxHeight,
			 PropertyId::BorderLeftColor,
			 PropertyId::BorderTopColor,
			 PropertyId::BorderRightColor,
			 PropertyId::BorderBottomColor,
			 PropertyId::BorderLeftWidth,
			 PropertyId::BorderTopWidth,
			 PropertyId::BorderRightWidth,
			 PropertyId::BorderBottomWidth,
			 PropertyId::BorderLeftStyle,
			 PropertyId::BorderTopStyle,
			 PropertyId::BorderRightStyle,
			 PropertyId::BorderBottomStyle,
			 PropertyId::BorderTopLeftRadius,
			 PropertyId::BorderTopRightRadius,
			 PropertyId::BorderBottomLeftRadius,
			 PropertyId::BorderBottomRightRadius,
			 PropertyId::BorderSmooth,
			 PropertyId::BackgroundSmooth,
			 PropertyId::Focusable,
			 PropertyId::ForegroundSmooth,
			 PropertyId::WindowShadowColor,
			 PropertyId::WindowShadowOffset,
			 PropertyId::WindowShadowSize };
}

std::string UIWidget::getPropertyString( const std::string& property ) const {
	if ( isType( UI_TYPE_HTML_WIDGET ) && isDataAttributeName( property ) )
		return asConstType<UIHTMLWidget>()->getDataPropertyString( property );
	return getPropertyString( StyleSheetSpecification::instance()->getProperty( property ) );
}

static std::string getLayerRepeat( UINodeDrawable::LayerDrawable* layer ) {
	using RepeatX = UINodeDrawable::RepeatX;
	using RepeatY = UINodeDrawable::RepeatY;
	const auto keyword = []( int repeat ) -> std::string {
		switch ( repeat ) {
			case 1:
				return "repeat";
			case 2:
				return "space";
			case 3:
				return "round";
			default:
				return "no-repeat";
		}
	};
	const RepeatX x = layer->getRepeatX();
	const RepeatY y = layer->getRepeatY();
	if ( x == RepeatX::Repeat && y == RepeatY::NoRepeat )
		return "repeat-x";
	if ( x == RepeatX::NoRepeat && y == RepeatY::Repeat )
		return "repeat-y";
	if ( static_cast<int>( x ) == static_cast<int>( y ) )
		return keyword( static_cast<int>( x ) );
	return keyword( static_cast<int>( x ) ) + " " + keyword( static_cast<int>( y ) );
}

static std::string getLayerImage( UINodeDrawable* drawable, Uint32 index ) {
	if ( !drawable->layerExists( index ) )
		return "none";
	const auto& ref = drawable->getLayer( index )->getDrawableRef();
	return ref.empty() ? std::string( "none" ) : ref;
}

std::string UIWidget::getPropertyString( const PropertyDefinition* propertyDef,
										 const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";
	const auto edgeString = [this]( Float dp, Float px, Uint8 physicalBit ) {
		return ( mPhysicalEdges & physicalBit ) ? String::fromFloat( px, "px" )
												: String::fromFloat( dp, "dp" );
	};

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Tooltip:
			return getTooltipText().toUtf8();
		case PropertyId::X:
			return String::fromFloat( getPosition().x, "dp" );
		case PropertyId::Y:
			return String::fromFloat( getPosition().y, "dp" );
		case PropertyId::Width:
			return String::fromFloat( getSize().getWidth(), "dp" );
		case PropertyId::Height:
			return String::fromFloat( getSize().getHeight(), "dp" );
		// An edge reads as it was given: auto, in pixels where it was given in pixels, or in dp,
		// so that it can be given back as it was at any density.
		case PropertyId::MarginLeft:
			return ( mMarginAuto & MarginAuto::Left )
					   ? std::string( "auto" )
					   : edgeString( mLayoutMargin.Left, mLayoutMarginPx.Left, 0x10 );
		case PropertyId::MarginTop:
			return ( mMarginAuto & MarginAuto::Top )
					   ? std::string( "auto" )
					   : edgeString( mLayoutMargin.Top, mLayoutMarginPx.Top, 0x40 );
		case PropertyId::MarginRight:
			return ( mMarginAuto & MarginAuto::Right )
					   ? std::string( "auto" )
					   : edgeString( mLayoutMargin.Right, mLayoutMarginPx.Right, 0x20 );
		case PropertyId::MarginBottom:
			return ( mMarginAuto & MarginAuto::Bottom )
					   ? std::string( "auto" )
					   : edgeString( mLayoutMargin.Bottom, mLayoutMarginPx.Bottom, 0x80 );
		case PropertyId::PaddingLeft:
			return edgeString( mPadding.Left, mPaddingPx.Left, 0x01 );
		case PropertyId::PaddingTop:
			return edgeString( mPadding.Top, mPaddingPx.Top, 0x04 );
		case PropertyId::PaddingRight:
			return edgeString( mPadding.Right, mPaddingPx.Right, 0x02 );
		case PropertyId::PaddingBottom:
			return edgeString( mPadding.Bottom, mPaddingPx.Bottom, 0x08 );
		case PropertyId::MarginInlineStart:
			return String::fromFloat( isRTL() ? getLayoutMargin().Right : getLayoutMargin().Left,
									  "dp" );
		case PropertyId::MarginInlineEnd:
			return String::fromFloat( isRTL() ? getLayoutMargin().Left : getLayoutMargin().Right,
									  "dp" );
		case PropertyId::PaddingInlineStart:
			return String::fromFloat( isRTL() ? getPadding().Right : getPadding().Left, "dp" );
		case PropertyId::PaddingInlineEnd:
			return String::fromFloat( isRTL() ? getPadding().Left : getPadding().Right, "dp" );
		case PropertyId::Direction:
			return UIDirectionHelper::toString( getDirectionOverride() );
		case PropertyId::MirrorOnRTL:
			return isMirroredOnRTL() ? "true" : "false";
		case PropertyId::BackgroundColor:
			return getBackgroundColor().toHexString();
		case PropertyId::BackgroundTint:
			return getBackgroundTint( propertyIndex ).toHexString();
		case PropertyId::ForegroundColor:
			return getForegroundColor().toHexString();
		case PropertyId::ForegroundTint:
			return getForegroundTint( propertyIndex ).toHexString();
		case PropertyId::ForegroundTopLeftRadius:
			return String::format( "%s %s",
								   String::fromFloat( getForegroundTopLeftRadius().x, "px" ),
								   String::fromFloat( getForegroundTopLeftRadius().y, "px" ) );
		case PropertyId::ForegroundTopRightRadius:
			return String::format( "%s %s",
								   String::fromFloat( getForegroundTopRightRadius().x, "px" ),
								   String::fromFloat( getForegroundTopRightRadius().y, "px" ) );
		case PropertyId::ForegroundBottomLeftRadius:
			return String::format( "%s %s",
								   String::fromFloat( getForegroundBottomLeftRadius().x, "px" ),
								   String::fromFloat( getForegroundBottomLeftRadius().y, "px" ) );
		case PropertyId::ForegroundBottomRightRadius:
			return String::format( "%s %s",
								   String::fromFloat( getForegroundBottomRightRadius().x, "px" ),
								   String::fromFloat( getForegroundBottomRightRadius().y, "px" ) );
		case PropertyId::BorderType:
			return Borders::fromBorderType( mBorder ? mBorder->getBorderType()
													: BorderType::Inside );
		case PropertyId::SkinColor:
			return getSkinColor().toHexString();
		case PropertyId::Rotation:
			return String::fromFloat( getRotation() );
		case PropertyId::Scale:
			return String::fromFloat( getScale().x ) + " " + String::fromFloat( getScale().y );
		case PropertyId::Opacity:
			return String::fromFloat( getAlpha() / 255.f );
		case PropertyId::Cursor:
			return Cursor::toName( getCursor() );
		case PropertyId::Visible:
			return isVisible() ? "true" : "false";
		case PropertyId::Visibility:
			return isVisible() ? "visible" : "hidden";
		case PropertyId::Enabled:
			return isEnabled() ? "true" : "false";
		case PropertyId::Theme:
			return NULL != mTheme ? mTheme->getName() : "";
		case PropertyId::Skin:
			return mSkinName;
		case PropertyId::Flags:
			return getFlagsString();
		case PropertyId::BackgroundSize:
			return getBackground()->getLayer( propertyIndex )->getSizeEq();
		case PropertyId::ForegroundSize:
			return getForeground()->getLayer( propertyIndex )->getSizeEq();
		case PropertyId::BackgroundRepeat:
			return getLayerRepeat( getBackground()->getLayer( propertyIndex ) );
		case PropertyId::ForegroundRepeat:
			return getLayerRepeat( getForeground()->getLayer( propertyIndex ) );
		case PropertyId::LayoutWeight:
			return String::fromFloat( getLayoutWeight() );
		case PropertyId::LayoutGravity:
			return getLayoutGravityString();
		case PropertyId::LayoutWidth:
			return getLayoutWidthPolicyString();
		case PropertyId::LayoutHeight:
			return getLayoutHeightPolicyString();
		case PropertyId::WindowShadowColor:
			return ( mShadow ? mShadow->color : Color::Transparent ).toHexString();
		case PropertyId::WindowShadowOffset:
			return mShadow
					   ? String::fromFloat( PixelDensity::pxToDp( mShadow->offset.x ), "dp" ) +
							 " " +
							 String::fromFloat( PixelDensity::pxToDp( mShadow->offset.y ), "dp" )
					   : "0dp 0dp";
		case PropertyId::WindowShadowSize:
			return ( mShadow ? mShadow->size : Shadow().size ).toString();
		case PropertyId::Clip:
			return UIClip::toString( mClip.getClipType() );
		// Reading must not create the drawable or its layer: a widget without them has no image.
		case PropertyId::BackgroundImage:
			return hasBackground() ? getLayerImage( getBackground(), propertyIndex ) : "none";
		case PropertyId::ForegroundImage:
			return hasForeground() ? getLayerImage( getForeground(), propertyIndex ) : "none";
		case PropertyId::BackgroundPositionX:
			return getBackground()->getLayer( propertyIndex )->getPositionX();
		case PropertyId::BackgroundPositionY:
			return getBackground()->getLayer( propertyIndex )->getPositionY();
		case PropertyId::BackgroundOrigin:
			return getBackground()->getLayer( propertyIndex )->getOriginEq();
		case PropertyId::BackgroundClip:
			return getBackground()->getLayer( propertyIndex )->getClipEq();
		case PropertyId::BackgroundAttachment:
			return getBackground()->getLayer( propertyIndex )->getAttachmentEq();
		case PropertyId::ForegroundPositionX:
			return getForeground()->getLayer( propertyIndex )->getPositionX();
		case PropertyId::ForegroundPositionY:
			return getForeground()->getLayer( propertyIndex )->getPositionY();
		case PropertyId::RotationOriginPointX:
			return String::fromFloat( getRotationOriginPoint().x, "px" );
		case PropertyId::RotationOriginPointY:
			return String::fromFloat( getRotationOriginPoint().y, "px" );
		case PropertyId::ScaleOriginPointX:
			return String::fromFloat( getScaleOriginPoint().x, "px" );
		case PropertyId::ScaleOriginPointY:
			return String::fromFloat( getScaleOriginPoint().y, "px" );
		case PropertyId::BlendMode:
			return "";
		case PropertyId::MinWidth:
			return !sizeLimits().minWidthEq.empty()
					   ? sizeLimits().minWidthEq
					   : String::fromFloat( sizeLimits().minSize.getWidth(), "dp" );
		case PropertyId::MaxWidth:
			return sizeLimits().maxWidthEq;
		case PropertyId::MinHeight:
			return !sizeLimits().minHeightEq.empty()
					   ? sizeLimits().minHeightEq
					   : String::fromFloat( sizeLimits().minSize.getHeight(), "dp" );
		case PropertyId::MaxHeight:
			return sizeLimits().maxHeightEq;
		case PropertyId::BorderLeftColor:
			return ( mBorder ? mBorder->getColorLeft() : Color::Transparent ).toHexString();
		case PropertyId::BorderRightColor:
			return ( mBorder ? mBorder->getColorRight() : Color::Transparent ).toHexString();
		case PropertyId::BorderTopColor:
			return ( mBorder ? mBorder->getColorTop() : Color::Transparent ).toHexString();
		case PropertyId::BorderBottomColor:
			return ( mBorder ? mBorder->getColorBottom() : Color::Transparent ).toHexString();
		case PropertyId::BorderLeftWidth:
			return String::fromFloat(
				mBorder ? mBorder->getBorders( UIBorderDrawable::LeftWidth ).left.width : 0, "px" );
		case PropertyId::BorderRightWidth:
			return String::fromFloat(
				mBorder ? mBorder->getBorders( UIBorderDrawable::RightWidth ).right.width : 0,
				"px" );
		case PropertyId::BorderTopWidth:
			return String::fromFloat(
				mBorder ? mBorder->getBorders( UIBorderDrawable::TopWidth ).top.width : 0, "px" );
		case PropertyId::BorderBottomWidth:
			return String::fromFloat(
				mBorder ? mBorder->getBorders( UIBorderDrawable::BottomWidth ).bottom.width : 0,
				"px" );
		case PropertyId::BorderLeftStyle:
		case PropertyId::BorderRightStyle:
		case PropertyId::BorderTopStyle:
		case PropertyId::BorderBottomStyle: {
			BorderStyle style = mFlags & UI_HTML_ELEMENT ? BorderStyle::None : BorderStyle::Solid;
			if ( mBorder ) {
				const auto& borders = mBorder->getBorders( 0 );
				switch ( propertyDef->getPropertyId() ) {
					case PropertyId::BorderLeftStyle:
						style = borders.left.style;
						break;
					case PropertyId::BorderRightStyle:
						style = borders.right.style;
						break;
					case PropertyId::BorderTopStyle:
						style = borders.top.style;
						break;
					default:
						style = borders.bottom.style;
						break;
				}
			}
			return Borders::fromBorderStyle( style );
		}
		case PropertyId::BorderTopLeftRadius:
		case PropertyId::BorderTopRightRadius:
		case PropertyId::BorderBottomLeftRadius:
		case PropertyId::BorderBottomRightRadius: {
			Sizef radius;
			if ( mBorder ) {
				switch ( propertyDef->getPropertyId() ) {
					case PropertyId::BorderTopLeftRadius:
						radius =
							mBorder->getBorders( UIBorderDrawable::TopLeftRadius ).radius.topLeft;
						break;
					case PropertyId::BorderTopRightRadius:
						radius =
							mBorder->getBorders( UIBorderDrawable::TopRightRadius ).radius.topRight;
						break;
					case PropertyId::BorderBottomLeftRadius:
						radius = mBorder->getBorders( UIBorderDrawable::BottomLeftRadius )
									 .radius.bottomLeft;
						break;
					default:
						radius = mBorder->getBorders( UIBorderDrawable::BottomRightRadius )
									 .radius.bottomRight;
						break;
				}
			}
			return String::fromFloat( radius.x, "px" ) + " " + String::fromFloat( radius.y, "px" );
		}
		case PropertyId::BorderSmooth:
			return mBorder ? ( mBorder->isSmooth() ? "true" : "false" ) : "false";
		case PropertyId::BackgroundSmooth:
			return mBackground
					   ? ( mBackground->getBackgroundDrawable().isSmooth() ? "true" : "false" )
					   : "false";
		case PropertyId::ForegroundSmooth:
			return mForeground
					   ? ( mForeground->getBackgroundDrawable().isSmooth() ? "true" : "false" )
					   : "false";
		case PropertyId::Focusable:
			return isTabFocusable() ? "true" : "false";
		case PropertyId::Id:
			return getId();
		case PropertyId::Class: {
			std::string cls;
			const auto& classes = getStyleSheetClasses();
			for ( size_t i = 0; i < classes.size(); i++ ) {
				if ( i > 0 )
					cls += ' ';
				cls += classes[i];
			}
			return cls;
		}
		default:
			break;
	}

	return "";
}

void UIWidget::setStyleSheetInlineProperty( const std::string& name, const std::string& value,
											const Uint32& specificity ) {
	if ( mStyle == NULL )
		return;
	CSS::StyleSheetProperty property( name, value, specificity, false, 0 );
	// Later than every declaration before it: one that competes with it at the same specificity,
	// as a logical edge does with a physical one, gives way.
	property.assignNextDeclarationOrder();
	mStyle->setStyleSheetProperty( property );
	// Applied now, as the style attribute is, when it is the declaration that wins: no restyle
	// would apply it otherwise, an unchanged cascade being skipped. A shorthand applies each of
	// its longhands that wins.
	if ( const auto* shorthand = property.getShorthandDefinition() ) {
		for ( const auto& longhand : shorthand->parse( property.getValue() ) )
			applyInlinePropertyIfItWins( longhand.getPropertyDefinition() );
	} else {
		applyInlinePropertyIfItWins( property.getPropertyDefinition() );
	}
}

void UIWidget::applyInlinePropertyIfItWins( const PropertyDefinition* definition ) {
	if ( NULL == definition )
		return;
	// The declaration as stored, its specificity raised by !important, against the one that wins
	// in the widget's current state.
	const CSS::StyleSheetProperty* stored =
		mStyle->getElementStyle()
			? mStyle->getElementStyle()->getPropertyById( definition->getPropertyId() )
			: NULL;
	if ( NULL == stored || mStyle->getCascadedProperty( definition->getPropertyId() ) != stored )
		return;
	// A transition still running toward the value it replaces would overwrite it as it finishes.
	SmallVector<Action*, 4> transitions;
	getActionsByTag( definition->getId(), transitions );
	for ( Action* action : transitions ) {
		if ( action->getId() != StyleSheetPropertyAnimation::ID )
			continue;
		auto* transition = static_cast<StyleSheetPropertyAnimation*>( action );
		if ( transition->getAnimationOrigin() == AnimationOrigin::Transition )
			removeAction( transition );
	}
	CSS::StyleSheetProperty resolved( *stored );
	if ( stored->needsValueSubstitution() )
		mStyle->applyVarValues( &resolved );
	// inherit is the ancestor's declared value, as the cascade takes it, or else the parent's
	// computed one. A font size is the parent's computed one always: a relative one declared would
	// be resolved again against the parent.
	// direction takes inherit itself, following the parent's from then on.
	if ( !definition->isIndexed() && definition->getPropertyId() != PropertyId::Direction &&
		 resolved.getValue() == "inherit" ) {
		UIStyle* owner = nullptr;
		if ( definition->getPropertyId() == PropertyId::FontSize ) {
			if ( NULL == getParent() || !getParent()->isWidget() )
				return;
			resolved = CSS::StyleSheetProperty(
				definition, String::fromFloat( PixelDensity::pxToDp( getAbsoluteFontSize(
												   getParent()->asType<UIWidget>() ) ),
											   "dp" ) );
		} else if ( const auto* inherited =
						mStyle->getInheritedProperty( definition->getPropertyId(), &owner ) ) {
			CSS::StyleSheetProperty value( definition, inherited->getValue() );
			if ( value.needsValueSubstitution() && owner )
				owner->applyVarValues( &value );
			resolved = value;
		} else if ( NULL != getParent() && getParent()->isWidget() ) {
			resolved = CSS::StyleSheetProperty(
				definition, getParent()->asType<UIWidget>()->getPropertyString( definition ) );
		} else {
			return;
		}
	}
	// Every layer of a list, and no image layer past it.
	if ( definition->isIndexed() && resolved.getPropertyIndexCount() > 1 ) {
		for ( size_t i = 0; i < resolved.getPropertyIndexCount(); ++i )
			applyProperty( resolved.getPropertyIndex( i ) );
	} else {
		applyProperty( resolved );
	}
	const int layers = static_cast<int>( eemax<size_t>( 1, resolved.getPropertyIndexCount() ) );
	const PropertyId id = definition->getPropertyId();
	// A transition still running on a removed layer would create it again on its next step.
	const auto stopLayerTransitions = [this, layers]( bool background ) {
		static const PropertyId backgroundLayer[] = {
			PropertyId::BackgroundTint,		 PropertyId::BackgroundPositionX,
			PropertyId::BackgroundPositionY, PropertyId::BackgroundRepeat,
			PropertyId::BackgroundSize,		 PropertyId::BackgroundOrigin,
			PropertyId::BackgroundClip,		 PropertyId::BackgroundAttachment };
		static const PropertyId foregroundLayer[] = {
			PropertyId::ForegroundTint, PropertyId::ForegroundPositionX,
			PropertyId::ForegroundPositionY, PropertyId::ForegroundRepeat,
			PropertyId::ForegroundSize };
		const auto stop = [&]( const auto& ids ) {
			for ( PropertyId layerId : ids ) {
				const auto* layerProperty =
					StyleSheetSpecification::instance()->getProperty( layerId );
				if ( NULL == layerProperty )
					continue;
				SmallVector<Action*, 4> running;
				getActionsByTag( layerProperty->getId(), running );
				for ( Action* action : running ) {
					if ( action->getId() != StyleSheetPropertyAnimation::ID )
						continue;
					auto* transition = static_cast<StyleSheetPropertyAnimation*>( action );
					if ( transition->getAnimationOrigin() == AnimationOrigin::Transition &&
						 transition->getPropertyIndex() >= static_cast<Uint32>( layers ) )
						removeAction( transition );
				}
			}
		};
		if ( background )
			stop( backgroundLayer );
		else
			stop( foregroundLayer );
	};
	if ( id == PropertyId::BackgroundImage && hasBackground() ) {
		if ( getBackground()->removeLayersFrom( layers ) )
			stopLayerTransitions( true );
	} else if ( id == PropertyId::ForegroundImage && hasForeground() ) {
		if ( getForeground()->removeLayersFrom( layers ) )
			stopLayerTransitions( false );
	} else if ( definition->isIndexed() ) {
		// The layers past a shorter list go back to their initial value.
		const bool background = String::startsWith( definition->getName(), "background-" );
		if ( background
				 ? hasBackground()
				 : String::startsWith( definition->getName(), "foreground-" ) && hasForeground() ) {
			UINodeDrawable* drawable = background ? getBackground() : getForeground();
			const std::string initial( drawable->getLayerInitialValue( definition ) );
			for ( int index = layers; drawable->layerExists( index ); ++index ) {
				if ( getPropertyString( definition, index ) != initial )
					applyProperty( StyleSheetProperty( definition, initial, index ) );
			}
		}
	}
	// The children inheriting it get it now too.
	if ( definition->isInherited() )
		propagateInheritedProperty( resolved );
}

void UIWidget::propagateInheritedProperty( const CSS::StyleSheetProperty& property ) {
	const CSS::StyleSheetProperty* propertyToPropagate = &property;
	std::optional<CSS::StyleSheetProperty> resolvedProperty;

	if ( property.needsValueSubstitution() && NULL != mStyle ) {
		resolvedProperty.emplace( property );
		mStyle->applyVarValues( &*resolvedProperty );
		propertyToPropagate = &*resolvedProperty;
	}

	if ( propertyToPropagate->getPropertyDefinition() &&
		 propertyToPropagate->getPropertyDefinition()->getPropertyId() == PropertyId::FontSize ) {
		StyleSheetLength length( propertyToPropagate->value() );
		Float pxSize = 0;

		if ( length.getUnit() == StyleSheetLength::Unit::Rem ) {
			Float rootFontSize = 12.f;
			if ( getUISceneNode() != NULL ) {
				UIWidget* docRoot = this;
				while ( docRoot->getParent() && docRoot->getParent()->isWidget() )
					docRoot = docRoot->getParent()->asType<UIWidget>();
				rootFontSize = getAbsoluteFontSize( docRoot );
			}
			pxSize = length.getValue() * rootFontSize;
		} else if ( length.getUnit() == StyleSheetLength::Unit::Em ||
					length.getUnit() == StyleSheetLength::Unit::Percentage ) {
			Float parentFontSize = 12.f;
			Node* parentNode = getParent();
			while ( parentNode ) {
				if ( parentNode->isWidget() ) {
					parentFontSize = getAbsoluteFontSize( parentNode->asType<UIWidget>() );
					break;
				}
				parentNode = parentNode->getParent();
			}
			if ( length.getUnit() == StyleSheetLength::Unit::Em )
				pxSize = length.getValue() * parentFontSize;
			else
				pxSize = ( length.getValue() / 100.f ) * parentFontSize;
		} else {
			pxSize = lengthFromValue( *propertyToPropagate );
		}

		const PropertyDefinition* propertyDefinition = propertyToPropagate->getPropertyDefinition();
		const Uint32 propertyIndex = propertyToPropagate->getIndex();
		const Int64 specificity = propertyToPropagate->getSpecificity();
		resolvedProperty.emplace( propertyDefinition,
								  String::fromFloat( PixelDensity::pxToDp( pxSize ), "dp" ),
								  propertyIndex );
		resolvedProperty->setSpecificity( specificity );
		propertyToPropagate = &*resolvedProperty;
	}

	propagateInheritedPropertyResolved( *propertyToPropagate );
}

void UIWidget::propagateInheritedPropertyResolved( const CSS::StyleSheetProperty& property ) {
	Node* child = getFirstChild();
	while ( child ) {
		if ( child->isWidget() ) {
			UIWidget* childWidget = child->asType<UIWidget>();
			UIStyle* childStyle = childWidget->getUIStyle();
			// Only propagate if the child doesn't explicitly override it: one that declares
			// inherit takes it too.
			const PropertyId id = property.getPropertyDefinition()->getPropertyId();
			const CSS::StyleSheetProperty* own = childStyle && childStyle->hasLocalProperty( id )
													 ? childStyle->getCascadedProperty( id )
													 : nullptr;
			if ( childStyle && ( !childStyle->hasLocalProperty( id ) ||
								 ( own && own->getValue() == "inherit" ) ) ) {
				// The child's own value, before an inherited one first replaces it: the one it
				// gets back once neither an ancestor nor a rule of its own declares the property.
				childStyle->captureBaseValue( id );
				childWidget->applyProperty( property );
				childWidget->propagateInheritedPropertyResolved( property );
			}
		}
		child = child->getNextNode();
	}
}

bool UIWidget::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;
	bool attributeSet = true;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Id:
			setId( attribute.value() );
			break;
		case PropertyId::Class:
			addClasses( String::split( attribute.getValue(), ' ' ) );
			break;
		case PropertyId::X:
			setLayoutWidthPolicy( SizePolicy::Fixed );
			setInternalPosition(
				Vector2f( eefloor( lengthFromValueAsDp( attribute ) ), mDpPos.y ) );
			notifyLayoutAttrChange( LayoutInvalidation::Self );
			break;
		case PropertyId::Y:
			setLayoutWidthPolicy( SizePolicy::Fixed );
			setInternalPosition(
				Vector2f( mDpPos.x, eefloor( lengthFromValueAsDp( attribute ) ) ) );
			notifyLayoutAttrChange( LayoutInvalidation::Self );
			break;
		case PropertyId::Width:
			if ( attribute.value() == "auto" ) {
				// Declared like any other size, so that it leaves with its rule and a density
				// change does not bring back a size it replaced.
				if ( mStyle ) {
					mStyle->setStyleSheetProperty(
						StyleSheetProperty( "layout-width", "wrap_content", true,
											StyleSheetSelectorRule::SpecificityImportant ) );
				}
				setLayoutWidthPolicy( SizePolicy::WrapContent );
			} else {
				if ( mStyle ) {
					mStyle->setStyleSheetProperty(
						StyleSheetProperty( "layout-width", attribute.value(), true,
											StyleSheetSelectorRule::SpecificityImportant ) );
				}
				setLayoutWidthPolicy( SizePolicy::Fixed );
				setSizeAxisFromLength( attribute, true );
				notifyLayoutAttrChange( LayoutInvalidation::Self );
			}
			break;
		case PropertyId::Height:
			if ( attribute.value() == "auto" ) {
				// Declared like any other size, so that it leaves with its rule and a density
				// change does not bring back a size it replaced.
				if ( mStyle ) {
					mStyle->setStyleSheetProperty(
						StyleSheetProperty( "layout-height", "wrap_content", true,
											StyleSheetSelectorRule::SpecificityImportant ) );
				}
				setLayoutHeightPolicy( SizePolicy::WrapContent );
			} else if ( isUnresolvableHTMLPercentageHeight( this, attribute ) ) {
				setLayoutHeightPolicy( SizePolicy::WrapContent );
			} else {
				if ( mStyle ) {
					mStyle->setStyleSheetProperty(
						StyleSheetProperty( "layout-height", attribute.value(), true,
											StyleSheetSelectorRule::SpecificityImportant ) );
				}
				setLayoutHeightPolicy( SizePolicy::Fixed );
				setSizeAxisFromLength( attribute, false );
				notifyLayoutAttrChange( LayoutInvalidation::Self );
			}
			break;
		case PropertyId::BackgroundColor:
			setBackgroundColor( attribute.asColor() );
			break;
		case PropertyId::BackgroundTint:
			setBackgroundTint( attribute.asColor(), attribute.getIndex() );
			break;
		case PropertyId::BackgroundImage:
			setBackgroundDrawable( attribute.getValue(), attribute.getIndex() );
			break;
		case PropertyId::BackgroundRepeat:
			setBackgroundRepeat( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::BackgroundSize:
			setBackgroundSize( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::BackgroundOrigin:
			setBackgroundOrigin( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::BackgroundClip:
			setBackgroundClip( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::BackgroundAttachment:
			setBackgroundAttachment( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::ForegroundColor:
			setForegroundColor( attribute.asColor() );
			break;
		case PropertyId::ForegroundTint:
			setForegroundTint( attribute.asColor(), attribute.getIndex() );
			break;
		case PropertyId::ForegroundImage:
			setForegroundDrawable( attribute.getValue(), attribute.getIndex() );
			break;
		case PropertyId::ForegroundTopLeftRadius:
			setForegroundTopLeftRadius( attribute.value() );
			break;
		case PropertyId::ForegroundTopRightRadius:
			setForegroundTopRightRadius( attribute.value() );
			break;
		case PropertyId::ForegroundBottomLeftRadius:
			setForegroundBottomLeftRadius( attribute.value() );
			break;
		case PropertyId::ForegroundBottomRightRadius:
			setForegroundBottomRightRadius( attribute.value() );
			break;
		case PropertyId::ForegroundSize:
			setForegroundSize( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::ForegroundRepeat:
			setForegroundRepeat( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::BorderType:
			setBorderEnabled( true )->setBorderType(
				Borders::toBorderType( attribute.getValue() ) );
			break;
		case PropertyId::Visible:
			setVisible( attribute.asBool() );
			break;
		case PropertyId::Visibility:
			setVisible( attribute.value() == "hidden" ? false : true );
			break;
		case PropertyId::Enabled:
			setEnabled( attribute.asBool() );
			break;
		case PropertyId::Theme:
			setThemeByName( attribute.value() );
			if ( !mSkinName.empty() )
				setThemeSkin( mSkinName );
			break;
		case PropertyId::Skin:
			mSkinName = attribute.asString();
			if ( "none" == mSkinName || mSkinName.empty() ) {
				removeSkin();
			} else {
				setThemeSkin( mSkinName );
			}
			break;
		case PropertyId::SkinColor:
			setSkinColor( attribute.asColor() );
			break;
		case PropertyId::Gravity: {
			UIHorizontalAlignment horizontal;
			bool hasHorizontal, hasVertical;
			Uint32 gravity =
				parseGravity( attribute.value(), horizontal, hasHorizontal, hasVertical );
			if ( hasHorizontal )
				setHorizontalAlignment( horizontal );
			if ( hasVertical )
				setVerticalAlign( Font::getVerticalAlign( gravity ) );
			if ( hasHorizontal || hasVertical )
				notifyLayoutAttrChange( LayoutInvalidation::Self );
			break;
		}
		case PropertyId::Flags: {
			std::string flags = attribute.asString();
			String::toLowerInPlace( flags );
			std::vector<std::string> strings = String::split( flags, '|' );

			if ( strings.size() ) {
				for ( std::size_t i = 0; i < strings.size(); i++ ) {
					std::string cur = strings[i];
					String::toLowerInPlace( cur );

					if ( "auto_size" == cur || "autosize" == cur ) {
						setFlags( UI_AUTO_SIZE );
						notifyLayoutAttrChange( LayoutInvalidation::Self );
					} else if ( "clip" == cur ) {
						setClipType( ClipType::ContentBox );
					} else if ( "multiselect" == cur ) {
						setFlags( UI_MULTI_SELECT );
					} else if ( "auto_padding" == cur || "autopadding" == cur ) {
						setFlags( UI_AUTO_PADDING );
						notifyLayoutAttrChange( LayoutInvalidation::Self );
					} else if ( "reportsizechangetochildren" == cur ||
								"report_size_change_to_children" == cur ) {
						enableReportSizeChangeToChildren();
					}
				}
			}
			break;
		}
		case PropertyId::MarginLeft: {
			if ( isPhysicalEdgeOverriddenByLogical( attribute ) )
				break;
			if ( attribute.asString() == "auto" ) {
				mMarginAuto |= MarginAuto::Left;
				calculateAutoMargin();
			} else {
				mMarginAuto &= ~MarginAuto::Left;
				if ( isPixelLength( attribute ) )
					setLayoutPixelsMarginLeft( lengthFromValue( attribute ) );
				else
					setLayoutMarginLeft( lengthFromValueAsDp( attribute ) );
			}
			break;
		}
		case PropertyId::MarginRight: {
			if ( isPhysicalEdgeOverriddenByLogical( attribute ) )
				break;
			if ( attribute.asString() == "auto" ) {
				mMarginAuto |= MarginAuto::Right;
				calculateAutoMargin();
			} else {
				mMarginAuto &= ~MarginAuto::Right;
				if ( isPixelLength( attribute ) )
					setLayoutPixelsMarginRight( lengthFromValue( attribute ) );
				else
					setLayoutMarginRight( lengthFromValueAsDp( attribute ) );
			}
			break;
		}
		case PropertyId::MarginTop: {
			if ( attribute.asString() == "auto" ) {
				mMarginAuto |= MarginAuto::Top;
				calculateAutoMargin();
			} else {
				mMarginAuto &= ~MarginAuto::Top;
				if ( isPixelLength( attribute ) )
					setLayoutPixelsMarginTop( lengthFromValue( attribute ) );
				else
					setLayoutMarginTop( lengthFromValueAsDp( attribute ) );
			}
			break;
		}
		case PropertyId::MarginBottom: {
			if ( attribute.asString() == "auto" ) {
				mMarginAuto |= MarginAuto::Bottom;
				calculateAutoMargin();
			} else {
				mMarginAuto &= ~MarginAuto::Bottom;
				if ( isPixelLength( attribute ) )
					setLayoutPixelsMarginBottom( lengthFromValue( attribute ) );
				else
					setLayoutMarginBottom( lengthFromValueAsDp( attribute ) );
			}
			break;
		}
		case PropertyId::Direction:
			applyDirectionOverride( UIDirectionHelper::fromString( attribute.value() ), false );
			break;
		case PropertyId::MirrorOnRTL:
			setMirrorOnRTL( attribute.asBool() );
			break;
		case PropertyId::MarginInlineStart:
		case PropertyId::MarginInlineEnd:
		case PropertyId::PaddingInlineStart:
		case PropertyId::PaddingInlineEnd:
			applyLogicalBoxProperty( attribute );
			break;
		case PropertyId::Tooltip: {
			String text = getTranslatorString( attribute.value() );
			setTooltipText( text );
			if ( NULL != mTooltip )
				mTooltip->setStringBuffer( text );
			break;
		}
		case PropertyId::AccessibilityLabel:
			setAccessibilityLabel( getTranslatorString( attribute.value() ) );
			break;
		case PropertyId::AccessibilityDescription:
			setAccessibilityDescription( getTranslatorString( attribute.value() ) );
			break;
		case PropertyId::AccessibilityHidden:
			setAccessibilityHidden( attribute.asBool() );
			break;
		// The setters compare before storing, so an unchanged id is never copied.
		case PropertyId::AccessibilityLabelledBy:
			setAccessibilityLabelledBy( attribute.value() );
			break;
		case PropertyId::AccessibilityDescribedBy:
			setAccessibilityDescribedBy( attribute.value() );
			break;
		case PropertyId::AccessibilityLive:
			setAccessibilityLive(
				String::iequals( attribute.value(), "assertive" ) ? AccessibilityLive::Assertive
				: String::iequals( attribute.value(), "polite" )  ? AccessibilityLive::Polite
																  : AccessibilityLive::Off );
			break;
		case PropertyId::LayoutWeight:
			setLayoutWeight( attribute.asFloat() );
			break;
		case PropertyId::LayoutGravity: {
			UIHorizontalAlignment horizontal;
			bool hasHorizontal, hasVertical;
			Uint32 gravity =
				parseGravity( attribute.value(), horizontal, hasHorizontal, hasVertical );
			if ( hasHorizontal || hasVertical ) {
				// An omitted horizontal component keeps the default logical start.
				if ( !hasHorizontal ) {
					horizontal = UIHorizontalAlignment::Start;
					gravity |= resolveHorizontalAlignment( horizontal, getDirection() );
				}
				setLogicalAlignSlot( LogicalAlignSlot::LayoutGravity, horizontal );
				if ( mLayoutGravity != gravity ) {
					mLayoutGravity = gravity;
					notifyLayoutAttrChange( LayoutInvalidation::Self );
				}
			}
			break;
		}
		case PropertyId::LayoutWidth: {
			const std::string& val = attribute.getValue();
			if ( String::iequals( val, "match_parent" ) || String::iequals( val, "match-parent" ) ||
				 String::iequals( val, "mp" ) ) {
				setLayoutWidthPolicy( SizePolicy::MatchParent );
			} else if ( String::iequals( val, "wrap_content" ) ||
						String::iequals( val, "wrap-content" ) || String::iequals( val, "wc" ) ) {
				setLayoutWidthPolicy( SizePolicy::WrapContent );
			} else if ( String::iequals( val, "fixed" ) ) {
				setLayoutWidthPolicy( SizePolicy::Fixed );
				unsetFlags( UI_AUTO_SIZE );
			} else {
				unsetFlags( UI_AUTO_SIZE );
				setLayoutWidthPolicy( SizePolicy::Fixed );
				Float newVal = sizeLengthAsDp( this, attribute );
				if ( !( newVal == 0 && getLayoutWeight() != 0 &&
						getParent()->isType( UI_TYPE_LINEAR_LAYOUT ) ) ) {
					setSizeAxisFromLength( attribute, true );
					onSizeChange();
				}
			}
			break;
		}
		case PropertyId::LayoutHeight: {
			const std::string& val = attribute.getValue();
			if ( String::iequals( val, "match_parent" ) || String::iequals( val, "match-parent" ) ||
				 String::iequals( val, "mp" ) ) {
				setLayoutHeightPolicy( SizePolicy::MatchParent );
			} else if ( String::iequals( val, "wrap_content" ) ||
						String::iequals( val, "wrap-content" ) || String::iequals( val, "wc" ) ) {
				setLayoutHeightPolicy( SizePolicy::WrapContent );
			} else if ( String::iequals( val, "fixed" ) ) {
				setLayoutHeightPolicy( SizePolicy::Fixed );
				unsetFlags( UI_AUTO_SIZE );
			} else {
				unsetFlags( UI_AUTO_SIZE );
				setLayoutHeightPolicy( SizePolicy::Fixed );
				Float newVal = sizeLengthAsDp( this, attribute );
				if ( !( newVal == 0 && getLayoutWeight() != 0 &&
						getParent()->isType( UI_TYPE_LINEAR_LAYOUT ) ) ) {
					setSizeAxisFromLength( attribute, false );
					onSizeChange();
				}
			}
			break;
		}
		case PropertyId::LayoutToBottomOf:
		case PropertyId::LayoutToLeftOf:
		case PropertyId::LayoutToRightOf:
		case PropertyId::LayoutToTopOf:
		case PropertyId::LayoutToStartOf:
		case PropertyId::LayoutToEndOf: {
			PositionPolicy rule = PositionPolicy::None;
			PropertyId layoutId = attribute.getPropertyDefinition()->getPropertyId();
			if ( layoutId == PropertyId::LayoutToStartOf )
				rule = PositionPolicy::StartOf;
			else if ( layoutId == PropertyId::LayoutToEndOf )
				rule = PositionPolicy::EndOf;
			else if ( layoutId == PropertyId::LayoutToLeftOf )
				rule = PositionPolicy::LeftOf;
			else if ( layoutId == PropertyId::LayoutToRightOf )
				rule = PositionPolicy::RightOf;
			else if ( layoutId == PropertyId::LayoutToTopOf )
				rule = PositionPolicy::TopOf;
			else if ( layoutId == PropertyId::LayoutToBottomOf )
				rule = PositionPolicy::BottomOf;
			const std::string& id = attribute.value();
			Node* node = getParent()->find( id );
			if ( NULL != node && node->isWidget() ) {
				UIWidget* widget = static_cast<UIWidget*>( node );
				setLayoutPositionPolicy( rule, widget );
			}
			break;
		}
		case PropertyId::WindowShadowColor:
			getShadow().color = attribute.asColor();
			invalidateDraw();
			break;
		case PropertyId::WindowShadowOffset: {
			Shadow& shadow = getShadow();
			shadow.offset = attribute.asVector2f( this, shadow.offset );
			invalidateDraw();
			break;
		}
		case PropertyId::WindowShadowSize:
			getShadow().size = attribute.asStyleSheetLength();
			invalidateDraw();
			break;
		case PropertyId::Clip:
			setClipType( UIClip::fromString( attribute.asString() ) );
			break;
		case PropertyId::Overflow: {
			const std::string& val = attribute.getValue();
			if ( String::iequals( val, "hidden" ) || String::iequals( val, "auto" ) ||
				 String::iequals( val, "scroll" ) )
				setClipType( ClipType::ContentBox );
			else
				setClipType( ClipType::None );
			break;
		}
		case PropertyId::Rotation:
			setRotation( attribute.asFloat() );
			break;
		case PropertyId::Scale:
			setScale( attribute.asVector2f() );
			break;
		case PropertyId::BlendMode:
			setBlendMode( attribute.asBlendMode() );
			break;
		case PropertyId::PaddingLeft:
			if ( isPhysicalEdgeOverriddenByLogical( attribute ) )
				break;
			if ( isPixelLength( attribute ) )
				setPaddingPixelsLeft( lengthFromValue( attribute ) );
			else
				setPaddingLeft( lengthFromValueAsDp( attribute ) );
			break;
		case PropertyId::PaddingRight:
			if ( isPhysicalEdgeOverriddenByLogical( attribute ) )
				break;
			if ( isPixelLength( attribute ) )
				setPaddingPixelsRight( lengthFromValue( attribute ) );
			else
				setPaddingRight( lengthFromValueAsDp( attribute ) );
			break;
		case PropertyId::PaddingTop:
			if ( isPixelLength( attribute ) )
				setPaddingPixelsTop( lengthFromValue( attribute ) );
			else
				setPaddingTop( lengthFromValueAsDp( attribute ) );
			break;
		case PropertyId::PaddingBottom:
			if ( isPixelLength( attribute ) )
				setPaddingPixelsBottom( lengthFromValue( attribute ) );
			else
				setPaddingBottom( lengthFromValueAsDp( attribute ) );
			break;
		case PropertyId::Opacity: {
			Float alpha = eemin( attribute.asFloat() * 255.f, 255.f );
			setAlpha( alpha );
			setChildrenAlpha( alpha );
			break;
		}
		case PropertyId::Cursor:
			mCursor = static_cast<Uint8>( Cursor::fromName( attribute.getValue() ) );
			if ( mSceneNode && getEventDispatcher() &&
				 getEventDispatcher()->getMouseOverNode() == this )
				mSceneNode->setCursor( getCursor() );
			break;
		case PropertyId::BackgroundPositionX:
			setBackgroundPositionX( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::BackgroundPositionY:
			setBackgroundPositionY( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::ForegroundPositionX:
			setForegroundPositionX( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::ForegroundPositionY:
			setForegroundPositionY( attribute.value(), attribute.getIndex() );
			break;
		case PropertyId::RotationOriginPointX:
			setRotationOriginPointX( attribute.value() );
			break;
		case PropertyId::RotationOriginPointY:
			setRotationOriginPointY( attribute.value() );
			break;
		case PropertyId::ScaleOriginPointX:
			setScaleOriginPointX( attribute.value() );
			break;
		case PropertyId::ScaleOriginPointY:
			setScaleOriginPointY( attribute.value() );
			break;
		case PropertyId::MinWidth: {
			const Float previous = getMinSize().getWidth();
			setMinWidthEq( attribute.getValue() );
			shrinkToMinSize( previous, getMinSize().getWidth(), true, mFlags & UI_AUTO_SIZE );
			break;
		}
		case PropertyId::MaxWidth:
			applyMaxSize( attribute.getValue(), true );
			break;
		case PropertyId::MinHeight: {
			const Float previous = getMinSize().getHeight();
			setMinHeightEq( attribute.getValue() );
			shrinkToMinSize( previous, getMinSize().getHeight(), false, mFlags & UI_AUTO_SIZE );
			break;
		}
		case PropertyId::MaxHeight:
			applyMaxSize( attribute.getValue(), false );
			break;
		case PropertyId::BorderLeftColor:
			setBorderEnabled( true )->setColorLeft( attribute.asColor() );
			break;
		case PropertyId::BorderRightColor:
			setBorderEnabled( true )->setColorRight( attribute.asColor() );
			break;
		case PropertyId::BorderTopColor:
			setBorderEnabled( true )->setColorTop( attribute.asColor() );
			break;
		case PropertyId::BorderBottomColor:
			setBorderEnabled( true )->setColorBottom( attribute.asColor() );
			break;
		case PropertyId::BorderLeftWidth:
			setBorderEnabled( true )->setLeftWidth( attribute.value() );
			break;
		case PropertyId::BorderRightWidth:
			setBorderEnabled( true )->setRightWidth( attribute.value() );
			break;
		case PropertyId::BorderTopWidth:
			setBorderEnabled( true )->setTopWidth( attribute.value() );
			break;
		case PropertyId::BorderBottomWidth:
			setBorderEnabled( true )->setBottomWidth( attribute.value() );
			break;
		case PropertyId::BorderLeftStyle:
			setBorderEnabled( true )->setLeftStyle( attribute.value() );
			break;
		case PropertyId::BorderRightStyle:
			setBorderEnabled( true )->setRightStyle( attribute.value() );
			break;
		case PropertyId::BorderTopStyle:
			setBorderEnabled( true )->setTopStyle( attribute.value() );
			break;
		case PropertyId::BorderBottomStyle:
			setBorderEnabled( true )->setBottomStyle( attribute.value() );
			break;
		case PropertyId::BorderTopLeftRadius:
			setTopLeftRadius( attribute.value() );
			break;
		case PropertyId::BorderBottomLeftRadius:
			setBottomLeftRadius( attribute.value() );
			break;
		case PropertyId::BorderTopRightRadius:
			setTopRightRadius( attribute.value() );
			break;
		case PropertyId::BorderBottomRightRadius:
			setBottomRightRadius( attribute.value() );
			break;
		case PropertyId::BorderSmooth:
			setBorderEnabled( true )->setSmooth( attribute.asBool() );
			break;
		case PropertyId::BackgroundSmooth:
			setBackgroundFillEnabled( true )->setSmooth( attribute.asBool() );
			break;
		case PropertyId::ForegroundSmooth:
			setForegroundFillEnabled( true )->setSmooth( attribute.asBool() );
			break;
		case PropertyId::Focusable:
			if ( attribute.asBool() ) {
				setFlags( UI_TAB_FOCUSABLE );
			} else {
				unsetFlags( UI_TAB_FOCUSABLE );
			}
			break;
		case PropertyId::Hidden:
			setVisible( false );
			break;
		default:
			attributeSet = false;
			break;
	}

	return attributeSet;
}

void UIWidget::loadFromXmlNode( const pugi::xml_node& node ) {
	beginAttributesTransaction();
	bool hasDocumentDirection = false;

	for ( pugi::xml_attribute_iterator ait = node.attributes_begin(); ait != node.attributes_end();
		  ++ait ) {
		if ( isType( UI_TYPE_HTML_WIDGET ) && isDataAttributeName( ait->name() ) ) {
			asType<UIHTMLWidget>()->setDataProperty( ait->name(), ait->value() );
			continue;
		}

		if ( String::iequals( ait->name(), "style" ) ) {
			StyleSheetPropertiesParser propertiesParser;
			propertiesParser.parse( std::string_view{ ait->value() } );
			if ( NULL != mStyle ) {
				for ( const auto& [_, variable] : propertiesParser.getVariables() )
					mStyle->setStyleSheetVariable( variable );
			}
			if ( !propertiesParser.getProperties().empty() ) {
				for ( auto& [_, prop] : propertiesParser.getProperties() ) {
					auto property( prop );
					property.setSpecificity( StyleSheetSelectorRule::SpecificityInline );
					if ( property.needsValueSubstitution() && NULL != mStyle ) {
						auto propertyToApply( property );
						mStyle->applyVarValues( &propertyToApply );
						applyProperty( propertyToApply );
					} else {
						applyProperty( property );
					}
					if ( NULL != mStyle )
						mStyle->setStyleSheetProperty( property );
				}
			}
			continue;
		}

		// Create a property without trimming its value
		Int64 specificity =
			( mFlags & UI_HTML_ELEMENT ) ? 0 : StyleSheetSelectorRule::SpecificityInline;
		StyleSheetProperty prop( ait->name(), ait->value(), false, specificity );
		if ( prop.getPropertyId() == PropertyId::Direction ) {
			storeDocumentDirectionOverride( UIDirectionHelper::fromString( prop.value() ) );
			hasDocumentDirection = true;
		}
		// Attributes cascade in document order when they map to the same computed value
		// (for example margin-left and margin-inline-start).
		prop.assignNextDeclarationOrder();

		if ( prop.getShorthandDefinition() != NULL ) {
			auto properties = prop.getShorthandDefinition()->parse( ait->value() );

			for ( auto& property : properties ) {
				property.setDeclarationOrder( prop.getDeclarationOrder() );
				if ( NULL != mStyle )
					mStyle->setStyleSheetProperty( property );
				applyProperty( property );
			}
		} else {
			if ( NULL != mStyle )
				mStyle->setStyleSheetProperty( prop );
			applyProperty( prop );
		}
	}

	if ( hasDocumentDirection )
		refreshEffectiveDirection();
	endAttributesTransaction();
}

bool UIWidget::loadsItsChildren() const {
	return ( mFlags & UI_LOADS_ITS_CHILDREN ) != 0;
}

void UIWidget::setSizeAxisFromLength( const StyleSheetProperty& length, bool horizontal ) {
	// Only the given axis: the other keeps its size as it was given, in pixels or not. A length
	// in pixels stays in pixels, at any density. Compared in pixels: a size in pixels reads in dp
	// rounded, the same for neighboring pixel sizes.
	const Sizef before( getPixelsSize() );
	if ( isPixelLength( length ) ) {
		if ( horizontal )
			setInternalPixelsWidth( lengthFromValue( length ) );
		else
			setInternalPixelsHeight( lengthFromValue( length ) );
	} else if ( horizontal ) {
		// In dp from now on, even where the dp it had is the same.
		mPhysicalGeometry &= ~PhysicalWidth;
		setInternalWidth( sizeLengthAsDp( this, length ) );
	} else {
		mPhysicalGeometry &= ~PhysicalHeight;
		setInternalHeight( sizeLengthAsDp( this, length ) );
	}
	if ( before != getPixelsSize() && reportSizeChangeToChildren() )
		sendParentSizeChange( PixelDensity::pxToDp( getPixelsSize() - before ) );
}

std::string UIWidget::getLayoutWidthPolicyString() const {
	SizePolicy rules = getLayoutWidthPolicy();

	if ( rules == SizePolicy::MatchParent )
		return "match_parent";
	else if ( rules == SizePolicy::WrapContent )
		return "wrap_content";
	// A size given in pixels reads in pixels, so that it is given back as it was at any density.
	if ( mPhysicalGeometry & PhysicalWidth )
		return String::fromFloat( getPixelsSize().getWidth(), "px" );
	return String::fromFloat( getSize().getWidth(), "dp" );
}

std::string UIWidget::getLayoutHeightPolicyString() const {
	SizePolicy rules = getLayoutHeightPolicy();

	if ( rules == SizePolicy::MatchParent )
		return "match_parent";
	else if ( rules == SizePolicy::WrapContent )
		return "wrap_content";
	if ( mPhysicalGeometry & PhysicalHeight )
		return String::fromFloat( getPixelsSize().getHeight(), "px" );
	return String::fromFloat( getSize().getHeight(), "dp" );
}

static std::string getGravityStringFromUint( const Uint32& gravity,
											 UIHorizontalAlignment logical ) {
	std::vector<std::string> gravec;

	if ( isLogicalAlignment( logical ) ) {
		gravec.push_back( UIHorizontalAlignmentHelper::toString( logical ) );
	} else if ( Font::getHorizontalAlign( gravity ) == UI_HALIGN_RIGHT ) {
		gravec.push_back( "right" );
	} else if ( Font::getHorizontalAlign( gravity ) == UI_HALIGN_CENTER ) {
		gravec.push_back( "center_horizontal" );
	} else {
		gravec.push_back( "left" );
	}

	if ( Font::getVerticalAlign( gravity ) == UI_VALIGN_BOTTOM ) {
		gravec.push_back( "bottom" );
	} else if ( Font::getVerticalAlign( gravity ) == UI_VALIGN_CENTER ) {
		gravec.push_back( "center_vertical" );
	} else {
		gravec.push_back( "top" );
	}

	return String::join( gravec, '|' );
}

std::string UIWidget::getLayoutGravityString() const {
	return getGravityStringFromUint( getLayoutGravity(), getLayoutHorizontalAlignment() );
}

std::string UIWidget::getGravityString() const {
	return getGravityStringFromUint( getHorizontalAlign() | getVerticalAlign(),
									 getHorizontalAlignment() );
}

Uint32 UIWidget::parseGravity( std::string_view gravityStr, UIHorizontalAlignment& horizontal,
							   bool& hasHorizontal, bool& hasVertical ) const {
	Uint32 gravity = 0;
	horizontal = UIHorizontalAlignment::Left;
	hasHorizontal = false;
	hasVertical = false;
	size_t start = 0;
	while ( start <= gravityStr.size() ) {
		size_t end = gravityStr.find( '|', start );
		if ( end == std::string_view::npos )
			end = gravityStr.size();
		std::string_view token = String::trim( gravityStr.substr( start, end - start ) );
		start = end + 1;
		UIHorizontalAlignment align;
		if ( String::iequals( token, "center" ) ) {
			horizontal = UIHorizontalAlignment::Center;
			gravity = ( gravity & ~( UI_HALIGN_MASK | UI_VALIGN_MASK ) ) | UI_HALIGN_CENTER |
					  UI_VALIGN_CENTER;
			hasHorizontal = hasVertical = true;
		} else if ( UIHorizontalAlignmentHelper::fromString( token, align ) ) {
			horizontal = align;
			gravity =
				( gravity & ~UI_HALIGN_MASK ) | resolveHorizontalAlignment( align, getDirection() );
			hasHorizontal = true;
		} else if ( String::iequals( token, "top" ) ) {
			gravity = ( gravity & ~UI_VALIGN_MASK ) | UI_VALIGN_TOP;
			hasVertical = true;
		} else if ( String::iequals( token, "bottom" ) ) {
			gravity = ( gravity & ~UI_VALIGN_MASK ) | UI_VALIGN_BOTTOM;
			hasVertical = true;
		} else if ( String::iequals( token, "center_vertical" ) ) {
			gravity = ( gravity & ~UI_VALIGN_MASK ) | UI_VALIGN_CENTER;
			hasVertical = true;
		}
	}
	return gravity;
}

std::string UIWidget::getFlagsString() const {
	std::vector<std::string> flagvec;

	if ( mFlags & UI_AUTO_SIZE )
		flagvec.push_back( "autosize" );
	if ( mFlags & UI_MULTI_SELECT )
		flagvec.push_back( "multiselect" );
	if ( mFlags & UI_AUTO_PADDING )
		flagvec.push_back( "autopadding" );
	if ( reportSizeChangeToChildren() )
		flagvec.push_back( "reportsizechangetochildren" );
	if ( isClipped() )
		flagvec.push_back( "clip" );

	return String::join( flagvec, '|' );
}

void UIWidget::enableCSSAnimations() {
	if ( NULL != mStyle )
		mStyle->setDisableAnimations( false );
}

void UIWidget::disableCSSAnimations() {
	if ( NULL != mStyle )
		mStyle->setDisableAnimations( true );
}

void UIWidget::reloadFontFamily() {
	if ( NULL != mStyle )
		mStyle->reloadFontFamily();
	Node* child = getFirstChild();
	while ( NULL != child ) {
		if ( child->isWidget() )
			child->asType<UIWidget>()->reloadFontFamily();
		child = child->getNextNode();
	}
}

bool UIWidget::isTabStop() const {
	return ( mFlags & UI_TAB_STOP ) != 0;
}

void UIWidget::setTabStop() {
	mFlags |= UI_TAB_STOP;
}

void UIWidget::unsetTabStop() {
	mFlags &= ~UI_TAB_STOP;
}

bool UIWidget::isTabFocusable() const {
	return ( mFlags & UI_TAB_FOCUSABLE ) != 0;
}

void UIWidget::setTabFocusable() {
	mFlags |= UI_TAB_FOCUSABLE;
}

void UIWidget::unsetTabFocusable() {
	mFlags &= ~UI_TAB_FOCUSABLE;
}

UIWidget* UIWidget::getPrevWidget() const {
	UIWidget* found = NULL;
	UIWidget* possible = NULL;
	Node* child = mChildLast;
	while ( NULL != child ) {
		if ( child->isVisible() && child->isEnabled() && child->isWidget() ) {
			possible = child->asType<UIWidget>();
			// Reverse the forward pre-order traversal: the last descendant precedes its parent.
			found = possible->getPrevWidget();
			if ( found )
				return found;
			if ( possible->isTabFocusable() ) {
				return possible;
			}
		}
		child = child->getPrevNode();
	}
	return NULL;
}

UIWidget* UIWidget::getNextWidget() const {
	UIWidget* found = NULL;
	UIWidget* possible = NULL;
	Node* child = mChild;
	while ( NULL != child ) {
		if ( child->isVisible() && child->isEnabled() && child->isWidget() ) {
			possible = child->asType<UIWidget>();
			if ( possible->isTabFocusable() ) {
				return possible;
			}
			found = possible->getNextWidget();
			if ( found ) {
				return found;
			}
		}
		child = child->getNextNode();
	}
	return NULL;
}

String UIWidget::getTranslatorString( const std::string& str ) {
	return getUISceneNode() != nullptr ? getUISceneNode()->getTranslatorString( str ) : String();
}

String UIWidget::getTranslatorString( const std::string& str, const String& defaultValue ) {
	return getUISceneNode() != nullptr ? getUISceneNode()->getTranslatorString( str, defaultValue )
									   : defaultValue;
}

String UIWidget::i18n( const std::string& str ) {
	return getTranslatorString( str );
}

String UIWidget::i18n( const std::string& str, const String& defaultValue ) {
	return getTranslatorString( str, defaultValue );
}

UIWidget* UIWidget::getPrevTabWidget() const {
	UIWidget* found = NULL;
	UIWidget* possible = NULL;
	const Node* start = this;
	Node* container = getWindowContainer();
	while ( start ) {
		if ( start->isVisible() && start->isEnabled() ) {
			Node* next = start->getPrevNode();
			while ( next ) {
				if ( next->isVisible() && next->isEnabled() && next->isWidget() ) {
					possible = next->asType<UIWidget>();
					found = possible->getPrevWidget();
					if ( found ) {
						return found;
					}
					if ( possible->isTabFocusable() )
						return possible;
				}
				next = next->getPrevNode();
			}
			if ( start->getParent() == container && container->getFirstWidget() ) {
				return container->asType<UIWidget>()->getPrevWidget();
			}
			auto* parent = start->getParent();
			if ( parent && parent != container && parent->isWidget() && parent->isVisible() &&
				 parent->isEnabled() && parent->asType<UIWidget>()->isTabFocusable() )
				return parent->asType<UIWidget>();
		}
		start = start->getParent();
	}
	return NULL;
}

UIWidget* UIWidget::getNextTabWidget() const {
	UIWidget* widget = getNextWidget();
	if ( widget ) {
		return widget;
	}
	UIWidget* found = NULL;
	UIWidget* possible = NULL;
	const Node* start = this;
	Node* container = getWindowContainer();
	while ( start ) {
		if ( start->isVisible() && start->isEnabled() ) {
			Node* next = start->getNextNode();
			while ( next ) {
				if ( next->isVisible() && next->isEnabled() && next->isWidget() ) {
					possible = next->asType<UIWidget>();
					if ( possible->isTabFocusable() ) {
						return possible;
					}
					found = possible->getNextWidget();
					if ( found ) {
						return found;
					}
				}
				next = next->getNextNode();
			}
			if ( start->getParent() == container && container->getFirstWidget() ) {
				return container->asType<UIWidget>()->getNextTabWidget();
			}
		}
		start = start->getParent();
	}
	return NULL;
}

void UIWidget::onFocusPrevWidget() {
	if ( !isTabStop() || ( mFlags & UI_USES_TAB_MOD ) ) {
		Node* node = getPrevTabWidget();
		if ( NULL != node ) {
			node->setFocus( NodeFocusReason::Tab );
			sendCommonEvent( Event::OnTabNavigate );
		}
	} else {
		sendCommonEvent( Event::OnTabNavigate );
	}
}

void UIWidget::onFocusNextWidget() {
	if ( !isTabStop() || ( mFlags & UI_USES_TAB_MOD ) ) {
		Node* node = getNextTabWidget();
		if ( NULL != node ) {
			node->setFocus( NodeFocusReason::Tab );
			sendCommonEvent( Event::OnTabNavigate );
		}
	} else {
		sendCommonEvent( Event::OnTabNavigate );
	}
}

Float UIWidget::getMatchParentWidth() const {
	Rectf padding = Rectf::Zero;

	if ( getParent()->isWidget() )
		padding = static_cast<UIWidget*>( getParent() )->getPixelsContentOffset();

	Float marginLeft = ( mMarginAuto & MarginAuto::Left ) ? 0.f : mLayoutMarginPx.Left;
	Float marginRight = ( mMarginAuto & MarginAuto::Right ) ? 0.f : mLayoutMarginPx.Right;

	Float width = getParent()->getPixelsSize().getWidth() - marginLeft - marginRight -
				  padding.Left - padding.Right;

	if ( !sizeLimits().maxWidthEq.empty() ) {
		Float maxWidth( getMaxSizePx().getWidth() );
		if ( maxWidth > 0 && maxWidth < width )
			width = maxWidth;
	}

	return eemax( 0.f, width );
}

Float UIWidget::getMatchParentHeight() const {
	Rectf padding = Rectf::Zero;

	if ( getParent()->isWidget() )
		padding = static_cast<UIWidget*>( getParent() )->getPixelsContentOffset();

	Float marginTop = ( mMarginAuto & MarginAuto::Top ) ? 0.f : mLayoutMarginPx.Top;
	Float marginBottom = ( mMarginAuto & MarginAuto::Bottom ) ? 0.f : mLayoutMarginPx.Bottom;

	Float height = getParent()->getPixelsSize().getHeight() - marginTop - marginBottom -
				   padding.Top - padding.Bottom;

	if ( !sizeLimits().maxHeightEq.empty() ) {
		Float maxHeight( getMaxSizePx().getHeight() );
		if ( maxHeight > 0 && maxHeight < height )
			height = maxHeight;
	}

	return eemax( 0.f, height );
}

void UIWidget::reportOwnSizeChange( const Sizef& previous ) {
	const Vector2f change(
		getLayoutWidthPolicy() == SizePolicy::WrapContent ? 0.f : mSize.x - previous.x,
		getLayoutHeightPolicy() == SizePolicy::WrapContent ? 0.f : mSize.y - previous.y );
	if ( change != Vector2f::Zero )
		sendParentSizeChange( PixelDensity::pxToDp( change ) );
}

Uint8 UIWidget::getMatchParentAxes() const {
	return ( getLayoutWidthPolicy() == SizePolicy::MatchParent ? PhysicalWidth : 0 ) |
		   ( getLayoutHeightPolicy() == SizePolicy::MatchParent ? PhysicalHeight : 0 );
}

Sizef UIWidget::getSizeFromLayoutPolicy() {
	Sizef size( getPixelsSize() );

	if ( getLayoutWidthPolicy() == SizePolicy::MatchParent ) {
		Float w = getMatchParentWidth();

		if ( (int)w != (int)getPixelsSize().getWidth() )
			size.setWidth( w );
	}

	if ( getLayoutHeightPolicy() == SizePolicy::MatchParent ) {
		Float h = getMatchParentHeight();

		if ( (int)h != (int)getPixelsSize().getHeight() )
			size.setHeight( h );
	}

	return size;
}

Float UIWidget::getPropertyLength( PropertyId propId ) const {
	const StyleSheetProperty* prop = nullptr;
	if ( mStyle && ( prop = mStyle->getProperty( propId ) ) ) {
		return lengthFromValue( *prop );
	}
	return 0.f;
}

Float UIWidget::getPropertyWidth() const {
	const StyleSheetProperty* prop = nullptr;
	if ( mStyle && ( prop = mStyle->getProperty( PropertyId::Width ) ) ) {
		return lengthFromValue( *prop );
	}
	return 0.f;
}

Float UIWidget::getPropertyHeight() const {
	const StyleSheetProperty* prop = nullptr;
	if ( mStyle && ( prop = mStyle->getProperty( PropertyId::Height ) ) ) {
		return lengthFromValue( *prop );
	}
	return 0.f;
}

Float UIWidget::cssResolvedLengthToBorderBoxWidth( const Float& resolvedLength ) const {
	return resolvedLength;
}

Float UIWidget::cssResolvedLengthToBorderBoxHeight( const Float& resolvedLength ) const {
	return resolvedLength;
}

Float UIWidget::cssWidthPropertyToBorderBoxWidth( const StyleSheetProperty& property ) const {
	return lengthFromValue( property );
}

Float UIWidget::cssHeightPropertyToBorderBoxHeight( const StyleSheetProperty& property ) const {
	return lengthFromValue( property );
}

void UIWidget::setStyleSheetProperties( const CSS::StyleSheetProperties& properties ) {
	mStyle->setStyleSheetProperties( properties );
	for ( const auto& [_, property] : properties )
		applyProperty( property );
}

void UIWidget::setStyleSheetProperty( const CSS::StyleSheetProperty& property ) {
	mStyle->setStyleSheetProperty( property );

	if ( StyleSheetSpecification::instance()->isShorthand( property.getName() ) ) {
		auto properties = StyleSheetSpecification::instance()
							  ->getShorthand( property.getName() )
							  ->parse( property.getValue() );
		for ( const auto& prop : properties ) {
			applyProperty( prop );
		}
	} else
		applyProperty( property );
}

}} // namespace EE::UI
