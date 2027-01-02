#include "css/cssfunctionbounds.hpp"
#include <algorithm>
#include <eepp/core/small_vector.hpp>
#include <eepp/scene/actionmanager.hpp>
#include <eepp/scene/actions/actions.hpp>
#include <eepp/system/functionstring.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/ui/css/stylesheetpropertyanimation.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/csslayouttypes.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <limits>
#include <utility>

using namespace EE::UI::CSS;
using namespace EE::Scene;

namespace EE { namespace UI {

namespace {

// A value read back from the widget, kept to be given back to it as a declaration would: free
// text is a string, which read as a declaration would lose a trailing "!important" or its quotes.
std::string asDeclaredValue( const PropertyDefinition* definition, std::string value ) {
	const PropertyId id = definition->getPropertyId();
	if ( id == PropertyId::Tooltip || id == PropertyId::Text )
		return CSS::CSSFunctionBounds::quoteString( value );
	return value;
}

enum class VisibilityProperty : Uint8 { Visible, Enabled, Display, Visibility, Untracked };

VisibilityProperty visibilityProperty( PropertyId id ) {
	switch ( id ) {
		case PropertyId::Visible:
			return VisibilityProperty::Visible;
		case PropertyId::Enabled:
			return VisibilityProperty::Enabled;
		case PropertyId::Display:
			return VisibilityProperty::Display;
		case PropertyId::Visibility:
			return VisibilityProperty::Visibility;
		default:
			return VisibilityProperty::Untracked;
	}
}

Uint8 visibilityValue( VisibilityProperty kind, const StyleSheetProperty* property ) {
	if ( !property || !property->getPropertyDefinition() || property->getValue() == "inherit" )
		return 0;
	if ( kind == VisibilityProperty::Display )
		return 1 + static_cast<Uint8>( CSSDisplayHelper::fromString( property->getValue() ) );
	if ( kind == VisibilityProperty::Visibility )
		return 1 + static_cast<Uint8>( CSSVisibilityHelper::fromString( property->getValue() ) );
	return property->asBool() ? 2 : 1;
}

} // namespace

UIStyle* UIStyle::New( UIWidget* widget ) {
	return eeNew( UIStyle, ( widget ) );
}

UIStyle::UIStyle( UIWidget* widget ) :
	UIState(),
	mChangingState( false ),
	mForceReapplyProperties( false ),
	mDisableAnimations( false ),
	mFirstState( true ),
	mWidget( widget ),
	mGlobalDefinition( nullptr ),
	mDefinition( nullptr ) {}

UIStyle::~UIStyle() {
	removeStructurallyVolatileWidgetFromParent();
	removeRelatedWidgets();
	unsubscribeNonCacheableStyles();
}

UIStyle::PropertyResolution::PropertyResolution( PropertyResolution&& other ) noexcept :
	mOwner( other.mOwner ),
	mProperty( other.mProperty ),
	mSlot( other.mSlot ),
	mShared( std::move( other.mShared ) ) {
	other.mOwner = nullptr;
	other.mProperty = nullptr;
	other.mSlot = NoSlot;
}

UIStyle::PropertyResolution::~PropertyResolution() {
	release();
}

void UIStyle::PropertyResolution::release() {
	if ( nullptr == mOwner || NoSlot == mSlot )
		return;
	eeASSERT( mOwner->mPropertyResolutionDepth == mSlot + 1 );
	--mOwner->mPropertyResolutionDepth;
	mOwner = nullptr;
	mProperty = nullptr;
	mSlot = NoSlot;
}

bool UIStyle::stateExists( const EE::Uint32& ) const {
	return true;
}

StyleSheetStyle& UIStyle::ensureElementStyle() {
	if ( !mElementStyle )
		mElementStyle = std::make_unique<StyleSheetStyle>();
	return *mElementStyle;
}

void UIStyle::setStyleSheetProperty( const StyleSheetProperty& property ) {
	mCountedStateless = nullptr;
	if ( StyleSheetSpecification::instance()->isShorthand( property.getName() ) ) {
		std::vector<StyleSheetProperty> properties;

		properties = StyleSheetSpecification::instance()
						 ->getShorthand( property.getName() )
						 ->parse( property.getValue() );

		// Each longhand is declared where, and when, the shorthand is.
		for ( auto& prop : properties ) {
			prop.setSpecificity( property.getSpecificity() );
			prop.setDeclarationOrder( property.getDeclarationOrder() );
			ensureElementStyle().setProperty( prop );
		}
	} else {
		const PropertyId id = property.getPropertyId();
		if ( ( id == PropertyId::LayoutWidth || id == PropertyId::LayoutHeight ) &&
			 property.getSpecificity() == StyleSheetSelectorRule::SpecificityImportant ) {
			const StyleSheetProperty* replaced =
				mElementStyle ? mElementStyle->getPropertyById( id ) : nullptr;
			if ( replaced &&
				 replaced->getSpecificity() != StyleSheetSelectorRule::SpecificityImportant &&
				 std::none_of( mReplacedLayoutSizes.begin(), mReplacedLayoutSizes.end(),
							   [id]( const auto& kept ) { return kept.getPropertyId() == id; } ) )
				mReplacedLayoutSizes.push_back( *replaced );
			else if ( !replaced )
				// The widget's own layout size, which it returns to when no rule sizes it.
				captureBaseValue( id );
		}
		ensureElementStyle().setProperty( property );
		const auto kind = visibilityProperty( property.getPropertyId() );
		if ( kind != VisibilityProperty::Untracked && !property.needsValueSubstitution() )
			mResolvedVisibilityState[static_cast<size_t>( kind )] =
				visibilityValue( kind, &property );
	}
}

void UIStyle::setStyleSheetVariable( const StyleSheetVariable& variable ) {
	mCountedStateless = nullptr;
	StyleSheetVariable inlineVariable( variable );
	inlineVariable.setSpecificity( StyleSheetSelectorRule::SpecificityInline );
	ensureElementStyle().setVariable( inlineVariable, false );
	sVariableChanges.fetch_add( 1, std::memory_order_relaxed );
}

std::atomic<Uint64> UIStyle::sVariableChanges{ 1 };

void UIStyle::onFlagsChange( Uint64 before, Uint64 after ) {
	if ( ( before ^ after ) & UI_IGNORE_GLOBAL_CSS )
		sVariableChanges.fetch_add( 1, std::memory_order_relaxed );
}

void UIStyle::resetGlobalDefinition( bool force ) {
	const auto setDefinition = [this]( std::shared_ptr<ElementDefinition> definition ) {
		if ( definition == mGlobalDefinition )
			return;
		if ( ( mGlobalDefinition && !mGlobalDefinition->getVariables().empty() ) ||
			 ( definition && !definition->getVariables().empty() ) )
			sVariableChanges.fetch_add( 1, std::memory_order_relaxed );
		mGlobalDefinition = std::move( definition );
	};
	const auto& stylesheet = mWidget->getUISceneNode()->getStyleSheet();
	if ( mWidget->getFlags() & UI_IGNORE_GLOBAL_CSS ) {
		setDefinition( nullptr );
		mLoadedStyleSheet = &stylesheet;
		mLoadedVersion = stylesheet.getVersion();
		return;
	}

	if ( !force && &stylesheet == mLoadedStyleSheet && stylesheet.getVersion() == mLoadedVersion )
		return;

	setDefinition( stylesheet.getElementStyles( mWidget, false ) );

	mLoadedStyleSheet = &stylesheet;
	mLoadedVersion = stylesheet.getVersion();
}

void UIStyle::resetCachedProperties() {
	if ( mElementStyle )
		mElementStyle->clearCachedProperties();
}

void UIStyle::load() {
	removeStructurallyVolatileWidgetFromParent();

	resetGlobalDefinition( true );

	unsubscribeNonCacheableStyles();

	subscribeNonCacheableStyles();

	addStructurallyVolatileWidgetFromParent();

	// applyInheritedProperties();
}

void UIStyle::onDocumentDirectionChanged() {
	auto usesDirection = []( const UIStyle* style ) {
		return style && style->mGlobalDefinition && style->mGlobalDefinition->mUsesDirection;
	};
	auto* scene = mWidget->getUISceneNode();
	if ( scene && ( usesDirection( this ) ||
					std::any_of( links().relatedWidgets.begin(), links().relatedWidgets.end(),
								 [&]( const UIWidget* widget ) {
									 return usesDirection( widget->getUIStyle() );
								 } ) ) ) {
		// Inheritance and related widgets must see the direction after propagation completes.
		scene->invalidateStyleState( mWidget );
	}
}

void UIStyle::applyInheritedProperties() {
	const auto& props = StyleSheetSpecification::instance()->getInheritableProperties();
	mWidget->beginAttributesTransaction();
	for ( const auto& propId : props ) {
		if ( !hasLocalProperty( propId ) ) {
			UIStyle* inheritedStyle = nullptr;
			auto inheritedProp = getInheritedProperty( propId, &inheritedStyle );
			if ( inheritedProp ) {
				captureBaseValue( propId );
				auto resolvedProperty = inheritedStyle->resolveProperty( inheritedProp );
				mWidget->applyProperty( *resolvedProperty.get() );
			}
		}
	}
	mWidget->endAttributesTransaction();
}

void UIStyle::setStyleSheetProperties( const CSS::StyleSheetProperties& properties ) {
	for ( const auto& it : properties ) {
		setStyleSheetProperty( it.second );
	}
}

bool UIStyle::hasTransition( const std::string& propertyName ) {
	return mDefinition && mDefinition->getTransitions().get( String::hashToLower(
							  propertyName.c_str(), static_cast<Int64>( propertyName.size() ) ) );
}

StyleSheetPropertyAnimation* UIStyle::getAnimation( const PropertyDefinition* propertyDef ) {
	SmallVector<Action*, 4> actions;
	mWidget->getActionsByTag( propertyDef->getId(), actions );
	for ( auto* action : actions ) {
		if ( action->getId() == StyleSheetPropertyAnimation::ID ) {
			StyleSheetPropertyAnimation* animation =
				static_cast<StyleSheetPropertyAnimation*>( action );
			if ( animation->getAnimationOrigin() == AnimationOrigin::Animation ) {
				return animation;
			}
		}
	}
	return NULL;
}

bool UIStyle::hasAnimation( const PropertyDefinition* propertyDef ) {
	return NULL != getAnimation( propertyDef );
}

TransitionDefinition UIStyle::getTransition( const std::string& propertyName ) {
	TransitionDefinition transition;
	if ( !mDefinition )
		return transition;
	const auto* computed = mDefinition->getTransitions().get(
		String::hashToLower( propertyName.c_str(), static_cast<Int64>( propertyName.size() ) ) );
	if ( !computed )
		return transition;
	transition.property = propertyName;
	transition.timingFunction = computed->timingFunction;
	transition.timingFunctionParameters.assign( computed->timingFunctionParameters.begin(),
												computed->timingFunctionParameters.end() );
	transition.delay = computed->delay;
	transition.duration = computed->duration;
	return transition;
}

bool UIStyle::isChangingState() const {
	return mChangingState;
}

StyleSheetVariable UIStyle::getVariable( const std::string& variable ) {
	const StyleSheetVariable* resolved = getVariableRef( variable );
	return resolved ? *resolved : StyleSheetVariable();
}

Color UIStyle::getColorVariable( const std::string& variable, Color fallback ) {
	const StyleSheetVariable* resolved = getVariableRef( variable );
	return resolved ? Color::fromString( resolved->getValue() ) : fallback;
}

const StyleSheetVariable* UIStyle::getVariableRef( const std::string& variable ) {
	return getVariableRef( String::hash( variable ) );
}

const StyleSheetVariable* UIStyle::getVariableRef( String::HashType nameHash, UIStyle** owner ) {
	// A variable is usually declared several ancestors up, so this visits many styles that
	// declare none.
	for ( UIStyle* style = this; style; ) {
		UIWidget* widget = style->mWidget;
		if ( widget && widget->getUISceneNode() )
			style->resetGlobalDefinition();

		const StyleSheetVariable* localVariable = nullptr;
		if ( style->mElementStyle && !style->mElementStyle->getVariables().empty() ) {
			const auto& variables = style->mElementStyle->getVariables();
			if ( auto it = variables.find( nameHash ); it != variables.end() )
				localVariable = &it->second;
		}

		if ( style->mGlobalDefinition && !style->mGlobalDefinition->getVariables().empty() ) {
			const auto& variables = style->mGlobalDefinition->getVariables();
			if ( auto it = variables.find( nameHash );
				 it != variables.end() &&
				 ( !localVariable ||
				   it->second.getSpecificity() > localVariable->getSpecificity() ) )
				localVariable = &it->second;
		}

		if ( localVariable ) {
			if ( owner )
				*owner = style;
			return localVariable;
		}

		Node* parentWidget = widget ? widget->getParentWidget() : nullptr;
		style = parentWidget ? parentWidget->asType<UIWidget>()->getUIStyle() : nullptr;
	}

	return nullptr;
}

bool UIStyle::getForceReapplyProperties() const {
	return mForceReapplyProperties;
}

void UIStyle::setForceReapplyProperties( bool forceReapplyProperties ) {
	mForceReapplyProperties = forceReapplyProperties;
}

bool UIStyle::getDisableAnimations() const {
	return mDisableAnimations;
}

void UIStyle::setDisableAnimations( bool disableAnimations ) {
	mDisableAnimations = disableAnimations;
}

bool UIStyle::isStructurallyVolatile() const {
	return mGlobalDefinition && mGlobalDefinition->isStructurallyVolatile();
}

void UIStyle::reloadFontFamily() {
	if ( mDefinition && mDefinition->getPropertyIds().contains( PropertyId::FontFamily ) ) {
		StyleSheetProperty* fontProp = mDefinition->getProperty( PropertyId::FontFamily );
		if ( fontProp )
			applyStyleSheetProperty( *fontProp, nullptr,
									 isTransientProperty( PropertyId::FontFamily ) );
	}
}

void UIStyle::addStructurallyVolatileChild( UIWidget* widget ) {
	ensureLinks().structurallyVolatileChildren.insert( widget );
}

void UIStyle::removeStructurallyVolatileChild( UIWidget* widget ) {
	if ( mLinks )
		mLinks->structurallyVolatileChildren.erase( widget );
}

const UnorderedSet<UIWidget*>& UIStyle::getStructurallyVolatileChildren() const {
	return links().structurallyVolatileChildren;
}

const UIStyle::Links& UIStyle::links() const {
	static const Links None;
	return mLinks ? *mLinks : None;
}

UIStyle::Links& UIStyle::ensureLinks() {
	if ( !mLinks )
		mLinks = std::make_unique<Links>();
	return *mLinks;
}

const CSS::StyleSheetProperty* UIStyle::getProperty( const CSS::PropertyId& id ) const {
	const auto* gProp = mGlobalDefinition ? mGlobalDefinition->getProperty( id ) : nullptr;
	const auto* elProp = mElementStyle ? mElementStyle->getPropertyById( id ) : nullptr;
	if ( elProp && gProp )
		return elProp->getSpecificity() > gProp->getSpecificity() ? elProp : gProp;
	return elProp ? elProp : gProp;
}

bool UIStyle::hasProperty( const CSS::PropertyId& propertyId ) const {
	return ( mGlobalDefinition && mGlobalDefinition->getProperty( propertyId ) ) ||
		   ( mElementStyle && mElementStyle->getPropertyById( propertyId ) );
}

bool UIStyle::hasLocalProperty( PropertyId propId ) const {
	return ( mElementStyle && mElementStyle->getPropertyById( propId ) ) ||
		   ( mDefinition && mDefinition->getProperty( propId ) );
}

UIStyle::PropertySource UIStyle::getPropertySource( PropertyId propId ) {
	const auto* definition = StyleSheetSpecification::instance()->getProperty( propId );
	if ( !definition )
		return {};
	UIStyle* owner = this;
	const StyleSheetProperty* property = getLocalProperty( propId );
	if ( !property ) {
		if ( !definition->isInherited() )
			return {};
		property = getInheritedProperty( propId, &owner );
	}
	while ( property && owner ) {
		bool inherit;
		{
			auto resolved = owner->resolveProperty( property );
			inherit = !definition->isIndexed() && resolved.get()->value() == "inherit";
		}
		if ( !inherit ) {
			const StyleSheetStyle* rule = nullptr;
			const bool element =
				owner->mElementStyle && property == owner->mElementStyle->getPropertyById( propId );
			if ( !element && owner->mDefinition ) {
				const auto& styles = owner->mDefinition->getStyles();
				for ( auto it = styles.rbegin(); it != styles.rend(); ++it ) {
					const auto* candidate = ( *it )->getPropertyById( propId );
					if ( candidate && candidate->getSpecificity() == property->getSpecificity() &&
						 candidate->getDeclarationOrder() == property->getDeclarationOrder() ) {
						rule = *it;
						break;
					}
				}
			}
			return { property, rule, owner->mWidget };
		}
		property = owner->getInheritedProperty( propId, &owner );
	}
	return {};
}

CSS::StyleSheetProperty* UIStyle::getInheritedProperty( CSS::PropertyId propId,
														UIStyle** ownerStyle ) const {
	if ( ownerStyle )
		*ownerStyle = nullptr;

	Node* parentNode = mWidget->getParent();
	while ( parentNode && parentNode->isWidget() ) {
		UIWidget* parent = parentNode->asType<UIWidget>();
		UIStyle* parentStyle = parent->getUIStyle();
		if ( parentStyle ) {
			auto prop = parentStyle->getLocalProperty( propId );
			if ( prop ) {
				if ( ownerStyle )
					*ownerStyle = parentStyle;
				return prop;
			}
		}
		parentNode = parent->getParent();
	}
	return nullptr;
}

void UIStyle::subscribeRelated( UIWidget* widget ) {
	ensureLinks().relatedWidgets.insert( widget );
}

void UIStyle::unsubscribeRelated( UIWidget* widget ) {
	if ( mLinks )
		mLinks->relatedWidgets.erase( widget );
}

void UIStyle::applyLightDarkValue( std::string& value ) {
	std::string::size_type tokenStart = 0;
	std::string::size_type tokenEnd = 0;

	while ( true ) {
		tokenStart = CSS::CSSFunctionBounds::findFunction( value, "light-dark(", tokenStart );
		if ( tokenStart != std::string::npos ) {
			tokenEnd = CSS::CSSFunctionBounds::findFunctionEnd( value, tokenStart );
			if ( tokenEnd != std::string::npos ) {
				auto fn( value.substr( tokenStart, tokenEnd - tokenStart + 1 ) );
				auto function( FunctionString::parse( fn ) );
				auto size = function.getParameters().size();
				if ( size > 0 ) {
					const Uint32 index =
						size == 1 || mWidget->getUISceneNode()->getColorSchemePreference() ==
										 ColorSchemePreference::Light
							? 0
							: 1;
					std::string chosen( function.getParameters()[index] );
					// A string stays one, its text never read as a function.
					if ( function.parameterWasString( index ) ) {
						// The parameter keeps its escapes but those of its quotes: quoted again
						// with those, the rest decoded once, when the property unquotes it.
						std::string quoted( "\"" );
						for ( std::size_t c = 0; c < chosen.size(); ++c ) {
							if ( chosen[c] == '\\' && c + 1 < chosen.size() ) {
								quoted += chosen[c];
								quoted += chosen[++c];
							} else {
								if ( chosen[c] == '"' )
									quoted += '\\';
								quoted += chosen[c];
							}
						}
						quoted += '"';
						chosen = std::move( quoted );
					}
					CSS::CSSFunctionBounds::replaceOutsideQuotes( value, fn, chosen );
					tokenStart += chosen.size();
					continue;
				}
				tokenStart = tokenEnd;
			} else {
				break;
			}
		} else {
			break;
		}
	};
}

void UIStyle::setVariableFromValue( StyleSheetProperty* property, VariableInputs* inputs,
									const VariableReference* reference ) {
	if ( property->getVarCache().empty() && !property->isLightDarkValue() )
		return;

	std::string& value = property->mutableValue();
	static constexpr int maxDepth = 16;
	const bool keepQuotes =
		reference ? reference->keepQuotes
				  : property->getPropertyDefinition() &&
						property->getPropertyDefinition()->getType() == PropertyType::String;

	for ( int depth = 0; depth < maxDepth; depth++ ) {
		bool changed = false;
		if ( !property->getVarCache().empty() ) {
			// A var() fallback can hold another var(), whose text also appears on its own. Resolve
			// the enclosing var() first, or replacing the inner one would rewrite the enclosing
			// definition and leave it unresolved.
			// Most values hold a single var(), which needs no ordering; gradients hold a few.
			const auto varCache = property->getVarCache();
			SmallVector<const VariableFunctionCache*, 4> ordered;
			for ( const auto& var : varCache )
				ordered.push_back( &var );
			if ( ordered.size() > 1 ) {
				std::stable_sort( ordered.begin(), ordered.end(),
								  []( const auto* a, const auto* b ) {
									  return a->definition.size() > b->definition.size();
								  } );
			}
			for ( const auto* var : ordered ) {
				for ( const auto& val : var->variableList ) {
					// A fallback that is not a custom property name is a literal value. A quoted
					// one in a string property keeps its quotes, so it stays one string, read as
					// text, also as another function's parameter; elsewhere it is given without
					// them, as a parameter is.
					if ( !String::startsWith( val, "--" ) ) {
						const bool quoted = CSS::CSSFunctionBounds::isWholeQuoted( val );
						CSS::CSSFunctionBounds::replaceOutsideQuotes(
							value, var->definition,
							quoted && !keepQuotes
								? std::string_view( val ).substr( 1, val.size() - 2 )
								: std::string_view( val ) );
						changed = true;
						break;
					}
					const auto nameHash = String::hash( val );
					UIStyle* owner = nullptr;
					const StyleSheetVariable* variable = getVariableRef( nameHash, &owner );
					if ( inputs ) {
						inputs->push_back(
							{ nameHash, variable ? variable->getValue() : std::string(),
							  variable != nullptr, reference ? reference->input : -1 } );
					}
					if ( nullptr == variable )
						continue;
					if ( variable->getValue().find( "var(" ) == std::string::npos ) {
						CSS::CSSFunctionBounds::replaceOutsideQuotes( value, var->definition,
																	  variable->getValue() );
						changed = true;
						break;
					}
					// Elements inherit the resolved value of a variable: the ones its value refers
					// to are those of the element that declares it, not of the one that uses it.
					// A variable that depends on itself has no value, as one that isn't declared.
					bool cyclic = false;
					for ( const auto* it = reference; it && !cyclic; it = it->previous )
						cyclic = it->variable == variable;
					if ( cyclic )
						continue;
					const VariableReference nested{
						variable, reference, inputs ? static_cast<Int32>( inputs->size() ) - 1 : -1,
						keepQuotes };
					StyleSheetProperty resolved;
					resolved.setValue( variable->getValue() );
					owner->setVariableFromValue( &resolved, inputs, &nested );
					if ( !resolved.getVarCache().empty() )
						continue;
					CSS::CSSFunctionBounds::replaceOutsideQuotes( value, var->definition,
																  resolved.getValue() );
					changed = true;
					break;
				}
			}
		}
		if ( property->isLightDarkValue() ) {
			applyLightDarkValue( value );
			changed = true;
		}
		if ( !changed )
			break;
		property->setValue( value );
		if ( property->getVarCache().empty() && !property->isLightDarkValue() )
			break;
	}
}

void UIStyle::applyLightDarkValues( CSS::StyleSheetProperty* style ) {}

void UIStyle::applyVarValues( StyleSheetProperty* property ) {
	substituteVarValues( property, nullptr );
}

void UIStyle::substituteVarValues( StyleSheetProperty* property, VariableInputs* inputs ) {
	if ( !property->needsValueSubstitution() )
		return;

	// Substitute in the whole value, as CSS substitutes before parsing. Setting the value splits
	// a layered property into its layers again, so one variable can hold several layers, and a
	// layer's own var() is part of the whole value too.
	if ( property->isVarValue() || property->isLightDarkValue() ) {
		setVariableFromValue( property, inputs );
		return;
	}

	for ( size_t i = 0; i < property->getPropertyIndexCount(); i++ )
		setVariableFromValue( property->getPropertyIndexRef( i ), inputs );
}

static bool hasSameVariables( const ElementDefinition* first, const ElementDefinition* second ) {
	static const StyleSheetVariables None;
	const auto& a = first ? first->getVariables() : None;
	const auto& b = second ? second->getVariables() : None;
	return a.size() == b.size() && std::all_of( a.begin(), a.end(), [&b]( const auto& variable ) {
			   auto it = b.find( variable.first );
			   return it != b.end() && it->second.getValue() == variable.second.getValue();
		   } );
}

UnorderedSet<UIWidget*>* UIStyle::sVariableWalks = nullptr;

UIStyle::VariableWalkScope::VariableWalkScope() : mOutermost( nullptr == sVariableWalks ) {
	if ( mOutermost )
		sVariableWalks = &mChanged;
}

UIStyle::VariableWalkScope::~VariableWalkScope() {
	if ( !mOutermost )
		return;
	sVariableWalks = nullptr;
	for ( UIWidget* widget : mChanged ) {
		// The walk of an element above it reaches this one's elements too.
		Node* above = widget->getParent();
		while ( above && !( above->isWidget() && mChanged.contains( above->asType<UIWidget>() ) ) )
			above = above->getParent();
		if ( !above )
			reapplySubstitutedBelow( widget );
	}
}

void UIStyle::reapplySubstitutedBelow( UIWidget* widget ) {
	for ( Node* child = widget->getFirstChild(); child; child = child->getNextNode() ) {
		if ( !child->isWidget() )
			continue;
		UIWidget* childWidget = child->asType<UIWidget>();
		UIStyle* style = childWidget->getUIStyle();
		if ( style && !style->mChangingState ) {
			style->mReapplySubstituted = true;
			style->onStateChange();
		}
		reapplySubstitutedBelow( childWidget );
	}
}

UIStyle::RelatedUpdate* UIStyle::sRelatedUpdate = nullptr;

UIStyle::TreeReloadScope::TreeReloadScope() : mPrevious( sRelatedUpdate ) {
	mUpdate.wholeTree = true;
	sRelatedUpdate = &mUpdate;
}

UIStyle::TreeReloadScope::~TreeReloadScope() {
	sRelatedUpdate = mPrevious;
}

void UIStyle::updateRelatedWidgets() {
	if ( links().relatedWidgets.empty() || ( sRelatedUpdate && sRelatedUpdate->wholeTree ) )
		return;

	// The related widgets have others of their own, usually the same ones: an ancestor is related
	// to every descendant a selector reaches through it, and so are the ones in between. Each is
	// updated once, by the outermost change, instead of once per path to it.
	RelatedUpdate update;
	const bool outermost = nullptr == sRelatedUpdate;
	if ( outermost ) {
		update.visited.insert( mWidget );
		sRelatedUpdate = &update;
	}
	for ( UIWidget* related : links().relatedWidgets )
		if ( sRelatedUpdate->visited.insert( related ).second )
			sRelatedUpdate->pending.push_back( related );
	if ( !outermost )
		return;

	ScopedOp op( [] {}, [] { sRelatedUpdate = nullptr; } );
	for ( size_t i = 0; i < update.pending.size(); i++ )
		if ( update.pending[i]->getUIStyle() )
			update.pending[i]->getUIStyle()->onStateChange();
}

void UIStyle::onStateChange() {
	if ( NULL == mWidget || NULL == mWidget->getUISceneNode() )
		return;

	mChangingState = true;

	auto prevDefinition = mDefinition;
	auto newDefinition =
		mWidget->getUISceneNode()->getStyleSheet().getElementStyles( mWidget, true );

	// reapplySubstitutedBelow() goes on to the elements below this one by itself.
	const bool reachedByWalk = mReapplySubstituted;
	mReapplySubstituted = false;
	const bool variablesChanged = !mFirstState && newDefinition != mDefinition &&
								  !hasSameVariables( mDefinition.get(), newDefinition.get() );

	if ( newDefinition != mDefinition || mForceReapplyProperties || mFirstState || reachedByWalk ) {
		PropertyIdSet changedProperties;

		if ( mDefinition )
			changedProperties = mDefinition->getPropertyIds();

		if ( newDefinition )
			changedProperties |= newDefinition->getPropertyIds();

		if ( !mForceReapplyProperties ) {
			if ( nullptr != newDefinition && !newDefinition->getPropertyIds().empty() ) {
				if ( nullptr != mDefinition ) {
					const PropertyIdSet propertiesInBothDefinitions =
						( mDefinition->getPropertyIds() & newDefinition->getPropertyIds() );

					for ( PropertyId id : propertiesInBothDefinitions ) {
						const StyleSheetProperty* p0 = mDefinition->getProperty( id );
						const StyleSheetProperty* p1 = newDefinition->getProperty( id );
						if ( nullptr != p0 && nullptr != p1 && *p0 == *p1 )
							changedProperties.erase( id );
					}
				}
			}
		}

		if ( newDefinition && ( reachedByWalk || variablesChanged ) ) {
			for ( const auto& declared : newDefinition->getProperties() ) {
				if ( declared.second.getPropertyDefinition() &&
					 declared.second.needsValueSubstitution() )
					changedProperties.insert(
						declared.second.getPropertyDefinition()->getPropertyId() );
			}
		}

		if ( mElementStyle ) {
			// Local raw values can stay unchanged while their resolved var()/light-dark() value
			// changes after a stylesheet update. A density reflow also needs literal inline
			// properties whose pixel values depend on density, such as font sizes and icons.
			// Other forced reloads (color scheme, contrast, viewport) don't change those.
			// Layout sizes are never re-applied as literals: density reflow rebuilds geometry
			// from the logical size, and the declared value can be stale. An owning layout can
			// replace it (UITabWidget fixes its pages' policies, UISplitter sizes lw="0" panes),
			// and re-applying it would undo that.
			// The exception is a length in device pixels, px or a rounded dp unit, which the
			// logical size cannot keep: it is a different logical size at each density.
			const bool reapplyLiterals =
				mForceReapplyProperties && mWidget->getUISceneNode()->isReflowingPixelDensity();
			const auto isDevicePixelLength = []( const std::string& value ) {
				// A keyword parses as px too: only a number has a unit.
				if ( value.empty() || !( std::isdigit( static_cast<unsigned char>( value[0] ) ) ||
										 value[0] == '.' ) )
					return false;
				switch ( StyleSheetLength::fromString( value ).getUnit() ) {
					case StyleSheetLength::Unit::Px:
					case StyleSheetLength::Unit::Dpr:
					case StyleSheetLength::Unit::Dprd:
					case StyleSheetLength::Unit::Dpru:
						return true;
					default:
						return false;
				}
			};
			for ( const auto& localProperty : mElementStyle->getProperties() ) {
				const auto* definition = localProperty.second.getPropertyDefinition();
				if ( !definition )
					continue;
				const PropertyId id = definition->getPropertyId();
				const bool layoutSize =
					id == PropertyId::LayoutWidth || id == PropertyId::LayoutHeight;
				if ( localProperty.second.needsValueSubstitution() ||
					 ( reapplyLiterals &&
					   ( !layoutSize || isDevicePixelLength( localProperty.second.getValue() ) ) ) )
					changedProperties.insert( id );
			}
		}

		// A stylesheet width or height sets the layout size through an important inline
		// declaration. Once no rule declares it, as after the stylesheet is replaced, that
		// declaration must go too, or it would outrank the new stylesheet's layout size forever.
		if ( mElementStyle && prevDefinition ) {
			const std::pair<PropertyId, PropertyId> sizes[] = {
				{ PropertyId::Width, PropertyId::LayoutWidth },
				{ PropertyId::Height, PropertyId::LayoutHeight } };
			for ( const auto& [sizeId, layoutId] : sizes ) {
				const StyleSheetProperty* previous = prevDefinition->getProperty( sizeId );
				if ( nullptr == previous ||
					 ( newDefinition && newDefinition->getProperty( sizeId ) ) )
					continue;
				// Only a stylesheet width or height makes an inline layout size exactly this
				// specific; an !important declaration adds to its own specificity. Its value can
				// differ from the rule's, resolved from a variable or stepped by a transition.
				const StyleSheetProperty* layout = mElementStyle->getPropertyById( layoutId );
				if ( nullptr == layout ||
					 layout->getSpecificity() != StyleSheetSelectorRule::SpecificityImportant ) {
					// Nothing injected, as for auto, which only sets the policy: the widget's
					// own layout size, or the one it had before, applies again.
					changedProperties.insert( layoutId );
					continue;
				}
				mElementStyle->getPropertiesRef().erase( layout->getPropertyDefinition()->getId() );
				for ( auto it = mReplacedLayoutSizes.begin(); it != mReplacedLayoutSizes.end();
					  ++it ) {
					if ( it->getPropertyId() == layoutId ) {
						mElementStyle->setProperty( *it );
						mReplacedLayoutSizes.erase( it );
						break;
					}
				}
				changedProperties.insert( layoutId );
			}
		}

		// Lengths in em measure again with another font size, even unchanged themselves.
		if ( newDefinition && changedProperties.contains( PropertyId::FontSize ) ) {
			for ( const auto& declared : newDefinition->getProperties() ) {
				if ( declared.second.getPropertyDefinition() &&
					 usesFontRelativeLength( declared.second ) )
					changedProperties.insert(
						declared.second.getPropertyDefinition()->getPropertyId() );
			}
		}

		mDefinition = newDefinition;
		mCountedStateless = nullptr;

		mForceReapplyProperties = false;

		addNewLayerProperties( changedProperties );

		// The first rules to apply save nearly every value they declare: take the room at once.
		if ( mBaseValues.empty() )
			mBaseValues.reserve( changedProperties.size() );

		mWidget->beginAttributesTransaction();

		for ( PropertyId prop : changedProperties ) {
			auto resolvedProperty = getResolvedLocalProperty( prop );
			const StyleSheetProperty* property = resolvedProperty.get();
			const auto kind = visibilityProperty( prop );
			if ( kind != VisibilityProperty::Untracked ) {
				Uint8 value = visibilityValue( kind, property );
				if ( property && property->getValue() == "inherit" ) {
					UIStyle* owner = nullptr;
					if ( auto* inherited = getInheritedProperty( prop, &owner ) ) {
						auto resolved = owner->resolveProperty( inherited );
						value = visibilityValue( kind, resolved.get() );
					}
				}
				auto& previous = mResolvedVisibilityState[static_cast<size_t>( kind )];
				const bool unchanged = value != 0 && previous == value;
				previous = value;
				// Compare the resolved value so unchanged CSS variables preserve runtime state
				// while a media rule that changes a variable still takes effect.
				if ( unchanged && !mFirstState && mWidget->getUISceneNode()->mDensityTransition )
					continue;
			}

			if ( nullptr == property || NULL == property->getPropertyDefinition() ) {
				if ( prop == PropertyId::Direction ) {
					// C++ can update the document override while a CSS direction is active.
					mWidget->applyDirectionOverride( mWidget->getDocumentDirectionOverride(),
													 false );
					continue;
				}
				const auto def = StyleSheetSpecification::instance()->getProperty( prop );
				// No rule declares it any longer: a transition toward a declared value is over.
				stopTransition( def, 0, true );
				// An image no longer declared, as after a stylesheet is replaced, means no image,
				// except for the layers the widget had of its own, which their fallbacks restore.
				// Those layers stay, keeping their own size and position; the rest go.
				removeUndeclaredLayers( prop, ownLayersEnd( prop, 0 ) );
				resetUndeclaredLayerProperty( def, prevDefinition );
				if ( restorePropertyFallbacks( prop, prevDefinition ) ) {
					// The widget's own value is back: one captured before the state set it is no
					// longer, and the application may change it before a rule declares it next.
					mBaseValues.eraseAll( prop );
					continue;
				}
				// An inherited property takes an ancestor's value; with no ancestor declaring it,
				// like any other, the value the widget had before the style set one.
				if ( def && def->isInherited() ) {
					UIStyle* inheritedStyle = nullptr;
					StyleSheetProperty* inheritedProp =
						getInheritedProperty( prop, &inheritedStyle );
					if ( inheritedProp ) {
						auto resolvedInheritedProperty =
							inheritedStyle->resolveProperty( inheritedProp );
						// Applied as any declared value is, so a transition toward the old one
						// can't overwrite it later.
						applyStyleSheetProperty( *resolvedInheritedProperty.get(), prevDefinition,
												 false );
						propagateAppliedProperty( *resolvedInheritedProperty.get() );
						continue;
					}
				}
				restoreBaseValue( prop, prevDefinition );
				continue;
			}

			captureBaseValue( prop );
			// A width or height sets the layout size, which goes back to its own value with them.
			if ( prop == PropertyId::Width )
				captureBaseValue( PropertyId::LayoutWidth );
			else if ( prop == PropertyId::Height )
				captureBaseValue( PropertyId::LayoutHeight );

			// Resolve "inherit" keyword to parent's value
			// Direction inheritance is cached by UINode; preserve the specified inherit value
			// instead of turning it into a fixed override copied from an ancestor's stylesheet.
			if ( prop != PropertyId::Direction && property->getValue() == "inherit" &&
				 !property->getPropertyDefinition()->isIndexed() ) {
				UIStyle* inheritedStyle = nullptr;
				StyleSheetProperty* inheritedProp = getInheritedProperty( prop, &inheritedStyle );
				if ( inheritedProp ) {
					if ( property->getPropertyDefinition()->getPropertyId() ==
						 PropertyId::FontSize ) {
						Node* parentNode = mWidget->getParent();
						if ( parentNode && parentNode->isWidget() ) {
							Float parentPxSize =
								mWidget->getAbsoluteFontSize( parentNode->asType<UIWidget>() );
							StyleSheetProperty resolved(
								property->getPropertyDefinition(),
								String::fromFloat( PixelDensity::pxToDp( parentPxSize ), "dp" ),
								property->getIndex() );
							mWidget->applyProperty( resolved );
							mWidget->propagateInheritedProperty( resolved );
						}
					} else {
						auto resolvedInheritedProperty =
							inheritedStyle->resolveProperty( inheritedProp );
						mWidget->applyProperty( *resolvedInheritedProperty.get() );
						mWidget->propagateInheritedProperty( *resolvedInheritedProperty.get() );
					}
				}
			} else {
				const bool transient = isTransientProperty( prop );
				if ( property->getPropertyDefinition()->isIndexed() ) {
					// Capture every layer before applying any of them. An earlier layer can
					// change the widget's indexed backing storage.
					if ( transient ) {
						for ( size_t i = 0; i < property->getPropertyIndexCount(); i++ ) {
							capturePropertyFallback( property->getPropertyIndex( i ) );
						}
					} else {
						captureLayerBaseValues( *property );
					}
					for ( size_t i = 0; i < property->getPropertyIndexCount(); i++ ) {
						applyStyleSheetProperty( property->getPropertyIndex( i ), prevDefinition,
												 false );
					}
					// A shorter transient declaration can leave higher indexes without a
					// winner even while another state remains active: the widget's own layers
					// return, and those another state added go.
					const Uint32 count = static_cast<Uint32>( property->getPropertyIndexCount() );
					// Layers the previous declaration reached past this one go back to their
					// initial value.
					resetUndeclaredLayerProperty( property->getPropertyDefinition(), prevDefinition,
												  static_cast<int>( count ) );
					auto applied =
						std::find_if( mAppliedLayerCounts.begin(), mAppliedLayerCounts.end(),
									  [prop]( const auto& entry ) { return entry.first == prop; } );
					if ( applied != mAppliedLayerCounts.end() )
						applied->second = count;
					else
						mAppliedLayerCounts.emplace_back( prop, count );
					const Uint32 ownEnd = ownLayersEnd( prop, count );
					restorePropertyFallbacks( prop, prevDefinition, count );
					if ( !transient ) {
						clearPropertyFallbacks( prop );
						removeUndeclaredLayers( prop, static_cast<int>( count ) );
					} else {
						removeUndeclaredLayers( prop, static_cast<int>( ownEnd ) );
					}
				} else {
					applyStyleSheetProperty( *property, prevDefinition, transient );
					if ( !transient )
						clearPropertyFallbacks( prop );
				}

				if ( property->getPropertyDefinition()->isInherited() )
					propagateAppliedProperty( *property );
			}
		}

		updateAnimations();

		// Even unchanged serialized values can acquire a different cascade priority. Logical
		// and physical properties share computed edges, so refresh their winners as a group.
		mWidget->refreshLogicalBoxProperties();

		mWidget->endAttributesTransaction();
	}

	updateRelatedWidgets();

	mChangingState = false;
	mFirstState = false;

	if ( variablesChanged && !reachedByWalk ) {
		if ( sVariableWalks )
			sVariableWalks->insert( mWidget );
		else
			reapplySubstitutedBelow( mWidget );
	}
}

bool UIStyle::declarationWins( const StyleSheetProperty& candidate,
							   const StyleSheetProperty& other ) {
	if ( candidate.getSpecificity() != other.getSpecificity() )
		return candidate.getSpecificity() > other.getSpecificity();

	const auto* candidateSource = getLocalProperty( candidate.getPropertyId() );
	const auto* otherSource = getLocalProperty( other.getPropertyId() );
	if ( candidateSource && otherSource ) {
		const bool candidateInline =
			mElementStyle &&
			candidateSource == mElementStyle->getPropertyById( candidate.getPropertyId() );
		const bool otherInline =
			mElementStyle && otherSource == mElementStyle->getPropertyById( other.getPropertyId() );
		if ( candidateInline != otherInline )
			return candidateInline;
		if ( !candidateInline && mDefinition ) {
			// Definitions retain matched rules in cascade order, including source positions
			// reserved before asynchronous loads finish. Parsing timestamps cannot express it.
			const auto& styles = mDefinition->getStyles();
			auto sourceIndex = [&]( const StyleSheetProperty* source ) {
				for ( size_t i = styles.size(); i > 0; --i ) {
					const auto* property =
						styles[i - 1]->getPropertyById( source->getPropertyId() );
					if ( property && property->getSpecificity() == source->getSpecificity() &&
						 property->getDeclarationOrder() == source->getDeclarationOrder() )
						return i;
				}
				return size_t( 0 );
			};
			const size_t candidateIndex = sourceIndex( candidateSource );
			const size_t otherIndex = sourceIndex( otherSource );
			if ( candidateIndex != otherIndex )
				return candidateIndex > otherIndex;
		}
	}
	return candidate.getDeclarationOrder() > other.getDeclarationOrder();
}

const StyleSheetProperty*
UIStyle::getStatelessStyleSheetProperty( const PropertyId& propertyId ) const {
	if ( propertyId == PropertyId::Invalid )
		return nullptr;

	const StyleSheetProperty* winner =
		mElementStyle && !mElementStyle->getSelector().hasPseudoClasses()
			? mElementStyle->getPropertyById( propertyId )
			: nullptr;

	if ( nullptr == mDefinition )
		return winner;

	for ( auto style : mDefinition->getStyles() ) {
		if ( style->getSelector().isCacheable() && !style->getSelector().hasPseudoClasses() ) {
			const StyleSheetProperty* property = style->getPropertyById( propertyId );
			if ( property && ( !winner || property->getSpecificity() >= winner->getSpecificity() ) )
				winner = property;
		}
	}

	return winner;
}

void UIStyle::capturePropertyFallback( const StyleSheetProperty& property ) {
	const PropertyDefinition* definition = property.getPropertyDefinition();
	if ( nullptr == definition || property.getPropertyId() == PropertyId::Direction )
		return;
	// Count the stateless layers after substitution: a variable can hold several of them.
	const StyleSheetProperty* stateless =
		getStatelessStyleSheetProperty( property.getPropertyId() );
	if ( stateless ) {
		if ( !definition->isIndexed() )
			return;
		if ( stateless != mCountedStateless ) {
			mCountedStateless = stateless;
			mCountedStatelessLayers = resolveProperty( stateless ).get()->getPropertyIndexCount();
		}
		if ( property.getIndex() < mCountedStatelessLayers )
			return;
	}

	for ( const auto& fallback : mPropertyFallbacks ) {
		if ( fallback.propertyId == property.getPropertyId() &&
			 fallback.index == property.getIndex() )
			return;
	}

	// A layer the widget does not have has nothing of its own to restore, and reading it would
	// create it: removing the state's layers is all that is left to do.
	if ( definition->isIndexed() ) {
		const bool background = String::startsWith( definition->getName(), "background-" );
		if ( background || String::startsWith( definition->getName(), "foreground-" ) ) {
			const bool hasLayers = background ? mWidget->hasBackground() : mWidget->hasForeground();
			UINodeDrawable* layers =
				!hasLayers ? nullptr
						   : ( background ? mWidget->getBackground() : mWidget->getForeground() );
			if ( nullptr == layers || !layers->layerExists( property.getIndex() ) )
				return;
		}
	}

	const bool inherited =
		definition->isInherited() && getInheritedProperty( property.getPropertyId() );
	// A width or height is where layout put the widget, not what it was given: its layout size is,
	// a policy such as match_parent included.
	if ( property.getPropertyId() == PropertyId::Width ||
		 property.getPropertyId() == PropertyId::Height )
		definition = StyleSheetSpecification::instance()->getProperty(
			property.getPropertyId() == PropertyId::Width ? PropertyId::LayoutWidth
														  : PropertyId::LayoutHeight );
	// Keep a serialized value in case the inherited declaration disappears before rollback.
	std::string value = mWidget->getPropertyString( definition, property.getIndex() );
	if ( inherited || !value.empty() ) {
		mPropertyFallbacks.push_back( { property.getPropertyId(), property.getIndex(), definition,
										asDeclaredValue( definition, std::move( value ) ),
										inherited } );
	}
}

bool UIStyle::usesFontRelativeLength( const StyleSheetProperty& property ) {
	// What a variable holds is only known once it is resolved.
	if ( property.needsValueSubstitution() )
		return true;
	const std::string& value = property.getValue();
	for ( size_t i = 1; i + 1 < value.size(); ++i ) {
		if ( !std::isdigit( static_cast<unsigned char>( value[i - 1] ) ) && value[i - 1] != '.' )
			continue;
		const std::string_view unit( std::string_view( value ).substr( i, 2 ) );
		if ( ( String::iequals( unit, "em" ) || String::iequals( unit, "ex" ) ||
			   String::iequals( unit, "ch" ) ) &&
			 ( i + 2 == value.size() ||
			   !std::isalnum( static_cast<unsigned char>( value[i + 2] ) ) ) )
			return true;
	}
	return false;
}

std::span<const PropertyId> UIStyle::getLayerProperties( bool background ) {
	static const PropertyId backgroundLayer[] = {
		PropertyId::BackgroundImage,	 PropertyId::BackgroundTint,
		PropertyId::BackgroundPositionX, PropertyId::BackgroundPositionY,
		PropertyId::BackgroundRepeat,	 PropertyId::BackgroundSize,
		PropertyId::BackgroundOrigin,	 PropertyId::BackgroundClip,
		PropertyId::BackgroundAttachment };
	static const PropertyId foregroundLayer[] = {
		PropertyId::ForegroundImage,	 PropertyId::ForegroundTint,
		PropertyId::ForegroundPositionX, PropertyId::ForegroundPositionY,
		PropertyId::ForegroundRepeat,	 PropertyId::ForegroundSize };
	if ( background )
		return backgroundLayer;
	return foregroundLayer;
}

void UIStyle::addNewLayerProperties( PropertyIdSet& changedProperties ) {
	for ( const bool background : { true, false } ) {
		const PropertyId imageId =
			background ? PropertyId::BackgroundImage : PropertyId::ForegroundImage;
		if ( !changedProperties.contains( imageId ) )
			continue;
		auto resolved = getResolvedLocalProperty( imageId );
		const StyleSheetProperty* image = resolved.get();
		if ( nullptr == image || 0 == image->getPropertyIndexCount() )
			continue;
		const bool hasLayers = background ? mWidget->hasBackground() : mWidget->hasForeground();
		UINodeDrawable* layers =
			!hasLayers ? nullptr
					   : ( background ? mWidget->getBackground() : mWidget->getForeground() );
		if ( layers && layers->layerExists( image->getPropertyIndexCount() - 1 ) )
			continue;
		for ( PropertyId id : getLayerProperties( background ) ) {
			if ( getLocalProperty( id ) )
				changedProperties.insert( id );
		}
	}
}

// Layers exist per image. A declaration with fewer images than the widget holds, such as a
// stylesheet replaced at runtime, must drop the layers it no longer declares.
void UIStyle::removeUndeclaredLayers( PropertyId propertyId, int count ) {
	bool removed = false;
	const bool background = propertyId == PropertyId::BackgroundImage;
	if ( background ) {
		removed = mWidget->hasBackground() && mWidget->getBackground()->removeLayersFrom( count );
	} else if ( propertyId == PropertyId::ForegroundImage ) {
		removed = mWidget->hasForeground() && mWidget->getForeground()->removeLayersFrom( count );
	}
	if ( !removed || !mRunningTransitions || 0 == *mRunningTransitions )
		return;
	// A transition still running on a removed layer would create it again on its next step.
	for ( PropertyId id : getLayerProperties( background ) ) {
		const auto* definition = StyleSheetSpecification::instance()->getProperty( id );
		if ( definition && definition->isIndexed() )
			stopTransition( definition, count, true );
	}
}

// A layer property no rule declares any longer, such as a size, goes back to its initial value on
// the layers the rules declared it for that remain, as on a layer a new image declares, except
// where a fallback restores the layer's own value. From fromIndex: past a shorter declaration.
void UIStyle::resetUndeclaredLayerProperty(
	const PropertyDefinition* definition, const std::shared_ptr<ElementDefinition>& prevDefinition,
	int fromIndex ) {
	if ( nullptr == definition || !definition->isIndexed() )
		return;
	const PropertyId id = definition->getPropertyId();
	if ( id == PropertyId::BackgroundImage || id == PropertyId::ForegroundImage )
		return;
	const bool background = String::startsWith( definition->getName(), "background-" );
	if ( !background && !String::startsWith( definition->getName(), "foreground-" ) )
		return;
	if ( background ? !mWidget->hasBackground() : !mWidget->hasForeground() )
		return;
	UINodeDrawable* layers = background ? mWidget->getBackground() : mWidget->getForeground();
	const StyleSheetProperty* declared =
		prevDefinition ? prevDefinition->getProperty( id ) : nullptr;
	if ( nullptr == declared )
		return;
	// The layers the style last applied it to: the previous declaration can be the same one, its
	// variables now holding fewer layers, or gone with them.
	auto applied = std::find_if( mAppliedLayerCounts.begin(), mAppliedLayerCounts.end(),
								 [id]( const auto& count ) { return count.first == id; } );
	int declaredLayers = 0;
	if ( applied != mAppliedLayerCounts.end() ) {
		declaredLayers = static_cast<int>( applied->second );
		// Gone, it reaches none from now on.
		if ( fromIndex == 0 )
			mAppliedLayerCounts.erase( applied );
	} else {
		declaredLayers =
			static_cast<int>( resolveProperty( declared ).get()->getPropertyIndexCount() );
	}
	const std::string initial( layers->getLayerInitialValue( definition ) );
	for ( int index = fromIndex; index < declaredLayers && layers->layerExists( index ); ++index ) {
		if ( std::any_of( mPropertyFallbacks.begin(), mPropertyFallbacks.end(),
						  [id, index]( const PropertyFallback& fallback ) {
							  return fallback.propertyId == id &&
									 fallback.index == static_cast<Uint32>( index );
						  } ) )
			continue;
		// The widget's own value for a layer it had, or the initial one.
		const auto* base = mBaseValues.find( id, static_cast<Uint32>( index ) );
		const std::string restored( base ? mBaseValues.getText( *base ) : initial );
		if ( base )
			mBaseValues.erase( base );
		if ( mWidget->getPropertyString( definition, index ) == restored )
			continue;
		StyleSheetProperty value( definition, restored, index );
		applyStyleSheetProperty( value, prevDefinition, false );
	}
}

Uint32 UIStyle::ownLayersEnd( PropertyId propertyId, Uint32 index ) const {
	while ( std::any_of( mPropertyFallbacks.begin(), mPropertyFallbacks.end(),
						 [propertyId, index]( const PropertyFallback& fallback ) {
							 return fallback.propertyId == propertyId && fallback.index == index;
						 } ) )
		++index;
	return index;
}

bool UIStyle::isTransientProperty( PropertyId propertyId ) const {
	const StyleSheetProperty* local =
		mElementStyle ? mElementStyle->getPropertyById( propertyId ) : nullptr;
	const StyleSheetProperty* winner =
		mDefinition ? mDefinition->getProperty( propertyId ) : nullptr;
	if ( nullptr == winner || ( local && local->getSpecificity() >= winner->getSpecificity() ) )
		return false;
	if ( winner->isVolatile() )
		return true;
	if ( mCurrentState == UIState::StateFlagNormal )
		return false;

	const StyleSheetProperty* sourceProperty = nullptr;
	const StyleSheetStyle* sourceStyle = nullptr;
	for ( const auto* style : mDefinition->getStyles() ) {
		const StyleSheetProperty* candidate = style->getPropertyById( propertyId );
		if ( candidate && ( !sourceProperty ||
							candidate->getSpecificity() >= sourceProperty->getSpecificity() ) ) {
			sourceProperty = candidate;
			sourceStyle = style;
		}
	}
	return sourceStyle && sourceStyle->getSelector().hasPseudoClasses();
}

bool UIStyle::restorePropertyFallbacks( PropertyId propertyId,
										const std::shared_ptr<ElementDefinition>& prevDefinition,
										Uint32 firstIndex ) {
	bool restored = false;
	bool handled = false;
	for ( const auto& fallback : mPropertyFallbacks ) {
		if ( fallback.propertyId != propertyId || fallback.index < firstIndex )
			continue;
		handled = true;

		// A layer removed with the images that made it has nothing left to restore: setting the
		// value would create the layer again.
		if ( fallback.definition->isIndexed() && fallback.index > 0 &&
			 propertyId != PropertyId::BackgroundImage &&
			 propertyId != PropertyId::ForegroundImage ) {
			const bool background =
				String::startsWith( fallback.definition->getName(), "background-" );
			if ( background ||
				 String::startsWith( fallback.definition->getName(), "foreground-" ) ) {
				const bool exists =
					background
						? mWidget->hasBackground() && mWidget->getBackground()->layerExists(
														  static_cast<int>( fallback.index ) )
						: mWidget->hasForeground() && mWidget->getForeground()->layerExists(
														  static_cast<int>( fallback.index ) );
				if ( !exists )
					continue;
			}
		}

		if ( fallback.inherited ) {
			UIStyle* ownerStyle = nullptr;
			StyleSheetProperty* inherited = getInheritedProperty( propertyId, &ownerStyle );
			if ( inherited ) {
				auto resolved = ownerStyle->resolveProperty( inherited );
				StyleSheetProperty value( *resolved.get() );
				value.setVolatile( false );
				applyStyleSheetProperty( value, prevDefinition, false );
				propagateAppliedProperty( value );
			} else if ( !fallback.nativeValue.empty() ) {
				StyleSheetProperty value( fallback.definition, fallback.nativeValue,
										  fallback.index );
				applyStyleSheetProperty( value, prevDefinition, false );
				propagateAppliedProperty( value );
			}
		} else {
			StyleSheetProperty value( fallback.definition, fallback.nativeValue, fallback.index );
			applyStyleSheetProperty( value, prevDefinition, false );
			// Descendants that inherited the state's value inherit the widget's own instead.
			if ( fallback.definition->isInherited() )
				propagateAppliedProperty( value );
		}
		restored = true;
	}
	if ( handled ) {
		mPropertyFallbacks.erase(
			std::remove_if( mPropertyFallbacks.begin(), mPropertyFallbacks.end(),
							[propertyId, firstIndex]( const PropertyFallback& fallback ) {
								return fallback.propertyId == propertyId &&
									   fallback.index >= firstIndex;
							} ),
			mPropertyFallbacks.end() );
	}
	return restored;
}

void UIStyle::BaseValues::reserve( size_t count ) {
	mRecords.reserve( mRecords.size() + count );
}

std::string UIStyle::BaseValues::getText( const Record& record ) const {
	if ( const auto* value = std::get_if<PropertyValue>( &record.value ) )
		return value->toString();
	const auto& text = std::get<Record::Text>( record.value );
	return { mText.data() + text.offset, text.length };
}

const UIStyle::BaseValues::Record* UIStyle::BaseValues::find( PropertyId propertyId ) const {
	for ( const auto& record : mRecords ) {
		if ( record.propertyId == propertyId )
			return &record;
	}
	return nullptr;
}

const UIStyle::BaseValues::Record* UIStyle::BaseValues::find( PropertyId propertyId,
															  Uint32 index ) const {
	for ( const auto& record : mRecords ) {
		if ( record.propertyId == propertyId && record.index == index )
			return &record;
	}
	return nullptr;
}

void UIStyle::BaseValues::add( PropertyId propertyId, std::string_view text, bool fromCode,
							   Uint32 index ) {
	mRecords.push_back( { propertyId, fromCode, index,
						  Record::Text{ static_cast<Uint32>( mText.size() ),
										static_cast<Uint32>( text.size() ) } } );
	mText.insert( mText.end(), text.begin(), text.end() );
}

void UIStyle::BaseValues::add( PropertyId propertyId, const PropertyValue& value, bool fromCode ) {
	mRecords.push_back( { propertyId, fromCode, 0, value } );
}

void UIStyle::BaseValues::erase( const Record* record ) {
	const auto* text = std::get_if<Record::Text>( &record->value );
	const Record::Text erased = text ? *text : Record::Text{ 0, 0 };
	mRecords.erase( mRecords.begin() + ( record - mRecords.data() ) );
	if ( 0 == erased.length )
		return;
	mText.erase( mText.begin() + erased.offset, mText.begin() + erased.offset + erased.length );
	for ( auto& other : mRecords ) {
		auto* otherText = std::get_if<Record::Text>( &other.value );
		if ( otherText && otherText->offset > erased.offset )
			otherText->offset -= erased.length;
	}
}

void UIStyle::BaseValues::eraseAll( PropertyId propertyId ) {
	while ( const Record* record = find( propertyId ) )
		erase( record );
}

void UIStyle::captureBaseValue( PropertyId propertyId ) {
	if ( propertyId == PropertyId::Direction )
		return;

	const PropertyDefinition* definition =
		StyleSheetSpecification::instance()->getProperty( propertyId );
	// Layers that stop being declared are removed instead. An inline declaration stays declared
	// for as long as the element lives.
	if ( nullptr == definition || definition->isIndexed() ||
		 ( mElementStyle && mElementStyle->getPropertyById( propertyId ) ) )
		return;

	// The position and size a widget reports are where layout put it, not the values it was given:
	// a width read back before layout would pin an element that sizes itself to its content. Its
	// layout size is the policy it was given instead, or its size where that is fixed.
	switch ( propertyId ) {
		case PropertyId::X:
		case PropertyId::Y:
		case PropertyId::Width:
		case PropertyId::Height:
			return;
		default:
			break;
	}

	if ( mBaseValues.find( propertyId ) )
		return;

	// visible and visibility are one state: the second captured while a rule declares the first
	// is what the widget was before that rule, not what the rule made it.
	if ( propertyId == PropertyId::Visible || propertyId == PropertyId::Visibility ) {
		const PropertyId other =
			propertyId == PropertyId::Visible ? PropertyId::Visibility : PropertyId::Visible;
		if ( const auto* base = mBaseValues.find( other ) ) {
			const std::string value( mBaseValues.getText( *base ) );
			const bool visible = other == PropertyId::Visible ? value == "true" : value != "hidden";
			mBaseValues.add( propertyId, propertyId == PropertyId::Visible
											 ? ( visible ? "true" : "false" )
											 : ( visible ? "visible" : "hidden" ) );
			return;
		}
	}

	// A minimum size given from code, not by the style, goes back to being one from code: as a
	// style minimum it would outlive the code's next change to it.
	const bool fromCode =
		( propertyId == PropertyId::MinWidth && mWidget->getMinWidthEq().empty() ) ||
		( propertyId == PropertyId::MinHeight && mWidget->getMinHeightEq().empty() );

	// An edge a logical declaration holds has the widget's own value under it.
	PropertyValue value;
	if ( const std::string* replaced = mWidget->getReplacedEdgeValue( propertyId ) )
		mBaseValues.add( propertyId, *replaced, fromCode );
	else if ( mWidget->readPropertyValue( definition, 0, value ) ) {
		eeASSERTM( value.toString() == mWidget->getPropertyString( definition ),
				   "getPropertyValue() and getPropertyString() give different values" );
		mBaseValues.add( propertyId, value, fromCode );
	} else
		mBaseValues.add( propertyId, mWidget->getPropertyString( definition ), fromCode );
}

void UIStyle::captureLayerBaseValues( const StyleSheetProperty& property ) {
	const PropertyDefinition* definition = property.getPropertyDefinition();
	const PropertyId id = definition->getPropertyId();
	// A layer goes with its image: an image no longer declared is no layer of its own.
	if ( id == PropertyId::BackgroundImage || id == PropertyId::ForegroundImage )
		return;
	const bool background = String::startsWith( definition->getName(), "background-" );
	if ( !background && !String::startsWith( definition->getName(), "foreground-" ) )
		return;
	if ( background ? !mWidget->hasBackground() : !mWidget->hasForeground() )
		return;
	UINodeDrawable* layers = background ? mWidget->getBackground() : mWidget->getForeground();
	// The layers the style already reached hold its values, not the widget's.
	Uint32 reached = 0;
	for ( const auto& applied : mAppliedLayerCounts )
		if ( applied.first == id )
			reached = applied.second;
	// The layers the style's own images make hold nothing of the widget's either.
	const StyleSheetProperty* images = getStatelessStyleSheetProperty(
		background ? PropertyId::BackgroundImage : PropertyId::ForegroundImage );
	if ( images )
		reached = eemax( reached, static_cast<Uint32>(
									  resolveProperty( images ).get()->getPropertyIndexCount() ) );
	const Uint32 count = static_cast<Uint32>( property.getPropertyIndexCount() );
	for ( Uint32 index = reached; index < count && layers->layerExists( index ); ++index ) {
		if ( !mBaseValues.find( id, index ) )
			mBaseValues.add( id, mWidget->getPropertyString( definition, index ), false, index );
	}
}

bool UIStyle::restoreBaseValue( PropertyId propertyId,
								const std::shared_ptr<ElementDefinition>& prevDefinition ) {
	// Each layer that stays got its own value back with its layer (resetUndeclaredLayerProperty):
	// the values left are those of layers that went, which go with them.
	const PropertyDefinition* definition =
		StyleSheetSpecification::instance()->getProperty( propertyId );
	if ( definition && definition->isIndexed() ) {
		mBaseValues.eraseAll( propertyId );
		return false;
	}
	const auto* base = mBaseValues.find( propertyId );
	if ( nullptr == base || nullptr == definition )
		return false;
	const std::string text( mBaseValues.getText( *base ) );
	const bool fromCode = base->fromCode;
	// A container has no font, color or any other property of text: there is no value for its
	// descendants to inherit.
	const bool unsupported = text.empty();
	// Restored, the value is the widget's own again, which the application may change before a rule
	// declares the property next: that rule captures it anew.
	mBaseValues.erase( base );
	// The widget's own value, never CSS: a string is quoted, so it is read as it is.
	StyleSheetProperty value( definition, definition->getType() == PropertyType::String
											  ? CSS::CSSFunctionBounds::quoteString( text )
											  : text );
	applyStyleSheetProperty( value, prevDefinition, false );
	// A minimum from code keeps the size it sets, no longer as the style's.
	if ( fromCode && propertyId == PropertyId::MinWidth )
		mWidget->setMinWidthEq( "" );
	else if ( fromCode && propertyId == PropertyId::MinHeight )
		mWidget->setMinHeightEq( "" );
	// Descendants that inherited the value going away inherit this one instead.
	if ( value.getPropertyDefinition()->isInherited() ) {
		if ( unsupported )
			restoreDescendantsBaseValue( propertyId );
		else
			propagateAppliedProperty( value );
	}
	return true;
}

void UIStyle::restoreDescendantsBaseValue( PropertyId propertyId ) {
	for ( Node* child = mWidget->getFirstChild(); child; child = child->getNextNode() ) {
		UIStyle* style = child->isWidget() ? child->asType<UIWidget>()->getUIStyle() : nullptr;
		if ( nullptr == style )
			continue;
		const StyleSheetProperty* own = style->hasLocalProperty( propertyId )
											? style->getCascadedProperty( propertyId )
											: nullptr;
		if ( own && own->getValue() != "inherit" )
			continue;
		if ( !style->restoreBaseValue( propertyId, style->mDefinition ) )
			style->restoreDescendantsBaseValue( propertyId );
	}
}

void UIStyle::clearPropertyFallbacks( PropertyId propertyId ) {
	mPropertyFallbacks.erase( std::remove_if( mPropertyFallbacks.begin(), mPropertyFallbacks.end(),
											  [propertyId]( const PropertyFallback& fallback ) {
												  return fallback.propertyId == propertyId;
											  } ),
							  mPropertyFallbacks.end() );
}

void UIStyle::updateState() {
	for ( int i = StateFlagCount - 1; i >= 0; i-- ) {
		if ( ( mState & getStateFlag( i ) ) == getStateFlag( i ) ) {
			if ( stateExists( getStateFlag( i ) ) ) {
				if ( mCurrentState != getStateFlag( i ) ) {
					mPreviousState = mCurrentState;
					mCurrentState = getStateFlag( i );
					break;
				}
			}
		}
	}

	onStateChange();
}

void UIStyle::subscribeNonCacheableStyles() {
	if ( nullptr == mGlobalDefinition )
		return;
	for ( auto& style : mGlobalDefinition->getStyles() ) {
		if ( !style->getSelector().isCacheable() ) {
			auto elements = style->getSelector().getRelatedElements( mWidget, false );

			if ( !elements.empty() ) {
				for ( auto& element : elements ) {
					UIWidget* widget = element->asType<UIWidget>();

					if ( NULL != widget && NULL != widget->getUIStyle() ) {
						widget->getUIStyle()->subscribeRelated( mWidget );

						ensureLinks().subscribedWidgets.insert( widget );
					}
				}
			}
		}
	}
}

void UIStyle::unsubscribeNonCacheableStyles() {
	if ( !mLinks )
		return;

	for ( auto& widget : mLinks->subscribedWidgets ) {
		if ( NULL != widget->getUIStyle() ) {
			widget->getUIStyle()->unsubscribeRelated( mWidget );
		}
	}

	mLinks->subscribedWidgets.clear();
}

void UIStyle::removeFromSubscribedWidgets( UIWidget* widget ) {
	if ( mLinks )
		mLinks->subscribedWidgets.erase( widget );
}

void UIStyle::removeRelatedWidgets() {
	if ( !mLinks )
		return;

	for ( auto& widget : mLinks->relatedWidgets ) {
		if ( NULL != widget->getUIStyle() ) {
			widget->getUIStyle()->removeFromSubscribedWidgets( mWidget );
		}
	}

	mLinks->relatedWidgets.clear();
}

void UIStyle::applyStyleSheetProperty( const StyleSheetProperty& originalProperty,
									   const std::shared_ptr<ElementDefinition>& prevDefinition,
									   bool transient ) {
	auto resolvedProperty = resolveProperty( &originalProperty );
	const StyleSheetProperty* property = resolvedProperty.get();

	const PropertyDefinition* propertyDefinition = property->getPropertyDefinition();

	if ( transient )
		capturePropertyFallback( *property );

	if ( !mDisableAnimations && !mFirstState && !mWidget->isSceneNodeLoading() &&
		 NULL != propertyDefinition &&
		 StyleSheetPropertyAnimation::animationSupported( propertyDefinition->getType() ) &&
		 hasTransition( property->getName() ) && !hasAnimation( propertyDefinition ) ) {
		std::string currentValue =
			mWidget->getPropertyString( propertyDefinition, property->getIndex() );
		std::string startValue( currentValue );

		if ( !startValue.empty() ) {
			// Get the real start value
			if ( nullptr != prevDefinition ) {
				auto prevProp = prevDefinition->getProperty( property->getPropertyId() );
				if ( nullptr != prevProp ) {
					auto resolvedPrevProperty = resolveProperty( prevProp );
					const StyleSheetProperty* curProperty = resolvedPrevProperty.get();
					if ( propertyDefinition->isIndexed() &&
						 property->getIndex() < curProperty->getPropertyIndexCount() ) {
						startValue =
							curProperty->getPropertyIndex( property->getIndex() ).getValue();
					} else {
						startValue = curProperty->getValue();
					}
				}
			}

			const ComputedTransitionDefinition* transitionInfo =
				mDefinition ? mDefinition->getTransitions().get( propertyDefinition->getId() )
							: nullptr;
			if ( nullptr == transitionInfo ) {
				stopTransition( propertyDefinition, property->getIndex() );
				mWidget->applyProperty( *property );
				return;
			}

			SmallVector<Action*, 4> previousTransitions;
			mWidget->getActionsByTag( propertyDefinition->getId(), previousTransitions );
			SmallVector<Action*, 4> removeTransitions;
			StyleSheetPropertyAnimation* prevTransition = NULL;

			if ( !previousTransitions.empty() ) {
				for ( auto& transition : previousTransitions ) {
					if ( transition->getId() == StyleSheetPropertyAnimation::ID ) {
						StyleSheetPropertyAnimation* tmpTransition =
							static_cast<StyleSheetPropertyAnimation*>( transition );
						if ( tmpTransition->getAnimationOrigin() == AnimationOrigin::Transition ) {
							if ( propertyDefinition->isIndexed() ) {
								if ( tmpTransition->getPropertyIndex() == property->getIndex() ) {
									prevTransition = tmpTransition;
									removeTransitions.push_back( prevTransition );
								}
							} else {
								prevTransition = tmpTransition;
								removeTransitions.push_back( prevTransition );
								break;
							}
						}
					}
				}
			}

			Time elapsed( Time::Zero );

			if ( NULL != prevTransition ) {
				if ( prevTransition->getEndValue() == property->getValue() ) {
					return;
				} else if ( prevTransition->getStartValue() == property->getValue() ) {
					Float currentProgress = prevTransition->getCurrentProgress();
					currentProgress = eemin( 1.f, currentProgress );
					if ( 0.f != currentProgress ) {
						elapsed = Milliseconds( ( 1.f - currentProgress ) *
												transitionInfo->duration.asMilliseconds() );
					} else {
						elapsed = transitionInfo->duration;
					}
					startValue = prevTransition->getEndValue();
				} else if ( startValue == prevTransition->getEndValue() ) {
					startValue = currentValue;
				}

				for ( auto& rem : removeTransitions ) {
					mWidget->removeAction( rem );
				}
			}

			StyleSheetPropertyAnimation* newTransition = StyleSheetPropertyAnimation::New(
				propertyDefinition, startValue, property->getValue(), property->getIndex(),
				transitionInfo->duration, transitionInfo->delay, transitionInfo->timingFunction,
				transitionInfo->timingFunctionParameters, AnimationOrigin::Transition );
			newTransition->setElapsed( elapsed );
			newTransition->setTag( propertyDefinition->getId() );
			if ( !mRunningTransitions )
				mRunningTransitions = std::make_shared<Uint32>( 0 );
			++*mRunningTransitions;
			newTransition->on( Action::OnDelete,
							   [running = mRunningTransitions](
								   Action*, const Action::ActionType& ) { --*running; } );
			mWidget->runAction( newTransition );
		} else {
			stopTransition( propertyDefinition, property->getIndex() );
			mWidget->applyProperty( *property );
		}
	} else {
		stopTransition( propertyDefinition, property->getIndex() );
		mWidget->applyProperty( *property );
	}
}

void UIStyle::propagateAppliedProperty( const StyleSheetProperty& property ) {
	mWidget->propagateInheritedProperty( property );

	// While the property transitions, the descendants get its destination at once: following every
	// step would visit the whole subtree each frame. A widget that forwards the property to a
	// child of its own, as a button does to its label, already gave that child the transition's
	// value: apply it again, so the destination is never drawn before the transition gets there.
	if ( !mRunningTransitions || 0 == *mRunningTransitions )
		return;
	SmallVector<Action*, 4> actions;
	mWidget->getActionsByTag( property.getPropertyDefinition()->getId(), actions );
	for ( Action* action : actions ) {
		if ( action->getId() != StyleSheetPropertyAnimation::ID )
			continue;
		auto* transition = static_cast<StyleSheetPropertyAnimation*>( action );
		// One stopped while the actions update stays listed until the update ends.
		if ( transition->getAnimationOrigin() == AnimationOrigin::Transition &&
			 !mWidget->getActionManager()->isRemovalPending( transition ) ) {
			transition->applyCurrentValue();
			return;
		}
	}
}

void UIStyle::stopTransition( const PropertyDefinition* definition, Uint32 index, bool andAbove ) {
	// A value applied at once, as while a theme replaces another, is the value: a transition still
	// running toward an older one would otherwise overwrite it as it finishes.
	if ( !mRunningTransitions || 0 == *mRunningTransitions || nullptr == definition )
		return;
	SmallVector<Action*, 4> actions;
	mWidget->getActionsByTag( definition->getId(), actions );
	for ( Action* action : actions ) {
		if ( action->getId() != StyleSheetPropertyAnimation::ID )
			continue;
		auto* transition = static_cast<StyleSheetPropertyAnimation*>( action );
		if ( transition->getAnimationOrigin() == AnimationOrigin::Transition &&
			 ( !definition->isIndexed() || transition->getPropertyIndex() == index ||
			   ( andAbove && transition->getPropertyIndex() > index ) ) )
			mWidget->removeAction( transition );
	}
}

void UIStyle::updateAnimations() {
	if ( !mDefinition || mDefinition->getAnimationProperties().empty() ) {
		if ( !links().animations.empty() ) {
			mLinks->animations.clear();
			removeAllAnimations();
		}
		return;
	}

	const auto& properties = mDefinition->getAnimationProperties();
	const auto substitutionCount =
		std::count_if( properties.begin(), properties.end(),
					   []( const auto* property ) { return property->needsValueSubstitution(); } );
	AnimationsMap animations;
	if ( substitutionCount == 0 ) {
		animations = AnimationDefinition::parseAnimationProperties( properties );
	} else {
		SmallVector<StyleSheetProperty, 4> substitutions;
		substitutions.reserve( substitutionCount );
		auto resolved = properties;
		for ( auto*& property : resolved ) {
			if ( !property->needsValueSubstitution() )
				continue;
			auto& substitution = substitutions.emplace_back( *property );
			// Resolve the whole declaration so a variable can expand into multiple list entries.
			setVariableFromValue( &substitution );
			property = &substitution;
		}
		animations = AnimationDefinition::parseAnimationProperties( resolved );
	}
	const bool needsRestart =
		animations.size() != links().animations.size() ||
		std::any_of( animations.begin(), animations.end(), [&]( const auto& entry ) {
			const auto previous = links().animations.find( entry.first );
			return previous == links().animations.end() ||
				   !hasEqualPlaybackParameters( previous->second, entry.second ) ||
				   previous->second.getFillMode() != entry.second.getFillMode();
		} );

	if ( needsRestart ) {
		if ( mLinks )
			mLinks->animations.clear();
		removeAllAnimations();
		startAnimations( animations );
		return;
	}

	if ( animations.empty() )
		return;

	for ( auto* action : mWidget->getActions() ) {
		if ( action->getId() != StyleSheetPropertyAnimation::ID )
			continue;
		auto* animation = static_cast<StyleSheetPropertyAnimation*>( action );
		if ( animation->getAnimationOrigin() != AnimationOrigin::Animation )
			continue;
		const auto definition = animations.find( animation->getAnimation().getName() );
		if ( definition != animations.end() )
			animation->setPaused( definition->second.isPaused() );
	}
}

void UIStyle::startAnimations( const CSS::AnimationsMap& animations ) {
	UISceneNode* uiSceneNode = mWidget->getUISceneNode();

	if ( NULL == uiSceneNode )
		return;

	ensureLinks().animations = animations;

	CSS::StyleSheet& styleSheet = uiSceneNode->getStyleSheet();
	for ( auto& anim : animations ) {
		if ( styleSheet.isKeyframesDefined( anim.first ) ) {
			const AnimationDefinition& animation = anim.second;
			const KeyframesDefinition& keyframes = styleSheet.getKeyframesDefinition( anim.first );
			auto propDefMap = keyframes.getPropertyDefinitionList();

			for ( auto& propertyDef : propDefMap ) {
				const PropertyDefinition* propDef = propertyDef.second;

				if ( StyleSheetPropertyAnimation::animationSupported( propDef->getType() ) ) {
					if ( propDef->isIndexed() ) {
						// One animation per layer, counted after substitution.
						auto resolvedProp =
							resolveProperty( mDefinition->getProperty( propDef->getPropertyId() ) );
						const StyleSheetProperty* prop = resolvedProp.get();
						if ( nullptr != prop ) {
							for ( size_t i = 0; i < prop->getPropertyIndexCount(); i++ ) {
								removeAnimation( propDef, i );
								StyleSheetPropertyAnimation* newAnimation =
									StyleSheetPropertyAnimation::fromAnimationKeyframes(
										animation, keyframes, propDef, mWidget, i );
								newAnimation->setFlags( animation.getId() );
								newAnimation->setTag( propDef->getId() );
								mWidget->runAction( newAnimation );
							}
						} else {
							removeAnimation( propDef, 0 );
							StyleSheetPropertyAnimation* newAnimation =
								StyleSheetPropertyAnimation::fromAnimationKeyframes(
									animation, keyframes, propDef, mWidget, 0 );
							newAnimation->setFlags( animation.getId() );
							newAnimation->setTag( propDef->getId() );
							mWidget->runAction( newAnimation );
						}
					} else {
						removeAnimation( propDef, 0 );
						StyleSheetPropertyAnimation* newAnimation =
							StyleSheetPropertyAnimation::fromAnimationKeyframes(
								animation, keyframes, propDef, mWidget, 0 );
						newAnimation->setFlags( animation.getId() );
						newAnimation->setTag( propDef->getId() );
						mWidget->runAction( newAnimation );
					}
				}
			}
		}
	}
}

void UIStyle::removeAllAnimations() {
	std::vector<Action*> actions = mWidget->getActions();
	std::vector<Action*> removeList;
	for ( auto& action : actions ) {
		if ( action->getId() == StyleSheetPropertyAnimation::ID ) {
			StyleSheetPropertyAnimation* animation =
				static_cast<StyleSheetPropertyAnimation*>( action );
			if ( animation->getAnimationOrigin() == AnimationOrigin::Animation ) {
				removeList.push_back( action );
			}
		}
	}
	if ( !removeList.empty() ) {
		for ( auto& action : removeList ) {
			static_cast<StyleSheetPropertyAnimation*>( action )->notifyClose();
		}
		mWidget->removeActions( removeList );
	}
}

void UIStyle::removeAnimation( const PropertyDefinition* propertyDefinition,
							   const Uint32& propertyIndex ) {
	std::vector<Action*> previousTransitions =
		mWidget->getActionsByTag( propertyDefinition->getId() );
	std::vector<Action*> removeTransitions;
	StyleSheetPropertyAnimation* prevTransition = NULL;

	if ( !previousTransitions.empty() ) {
		for ( auto& transition : previousTransitions ) {
			if ( transition->getId() == StyleSheetPropertyAnimation::ID ) {
				StyleSheetPropertyAnimation* tmpTransition =
					static_cast<StyleSheetPropertyAnimation*>( transition );
				if ( propertyDefinition->isIndexed() ) {
					if ( tmpTransition->getPropertyIndex() == propertyIndex ) {
						prevTransition = tmpTransition;
						removeTransitions.push_back( prevTransition );
					}
				} else {
					prevTransition = tmpTransition;
					removeTransitions.push_back( prevTransition );
					break;
				}
			}
		}

		mWidget->removeActions( removeTransitions );
	}
}

StyleSheetProperty* UIStyle::getLocalProperty( PropertyId propId ) {
	StyleSheetProperty* defProperty = mDefinition ? mDefinition->getProperty( propId ) : nullptr;
	StyleSheetProperty* elemProperty =
		mElementStyle ? mElementStyle->getPropertyById( propId ) : nullptr;
	if ( defProperty && elemProperty )
		return defProperty->getSpecificity() > elemProperty->getSpecificity() ? defProperty
																			  : elemProperty;
	return defProperty ? defProperty : elemProperty;
}

UIStyle::PropertyResolution UIStyle::resolveProperty( const StyleSheetProperty* property ) {
	if ( nullptr == property || !property->needsValueSubstitution() )
		return PropertyResolution{ nullptr, property };

	if ( auto shared = resolveSharedProperty( property ) )
		return PropertyResolution{ std::move( shared ) };

	const Uint32 slotIndex = mPropertyResolutionDepth;
	StyleSheetProperty* slot;
	if ( 0 == slotIndex ) {
		if ( !mPropertyResolutionSlot )
			mPropertyResolutionSlot = std::make_unique<StyleSheetProperty>();
		slot = mPropertyResolutionSlot.get();
	} else {
		const Uint32 nestedSlotIndex = slotIndex - 1;
		if ( nestedSlotIndex >= mNestedPropertyResolutionSlots.size() )
			mNestedPropertyResolutionSlots.emplace_back( std::make_unique<StyleSheetProperty>() );
		slot = mNestedPropertyResolutionSlots[nestedSlotIndex].get();
	}

	++mPropertyResolutionDepth;
	PropertyResolution resolution{ this, slot, slotIndex };
	if ( !slot->hasSameResolutionSource( *property ) )
		*slot = *property;
	applyVarValues( slot );
	return resolution;
}

ElementDefinition::ResolvedPropertyPtr
UIStyle::resolveSharedProperty( const StyleSheetProperty* property ) {
	if ( !mDefinition || !mWidget || !mWidget->getUISceneNode() )
		return {};
	ElementDefinition& definition = *mDefinition;
	const Uint16 slot = definition.getPropertySlot( property->getPropertyId() );
	if ( slot == ElementDefinition::NoSlot || definition.mSlotProperties[slot] != property )
		return {};

	// Inline variables are of this element alone: it gets every check.
	resetGlobalDefinition();
	const bool ownVariables = mElementStyle && !mElementStyle->getVariables().empty();
	if ( !ownVariables ) {
		// Taken before any check: a change made meanwhile ends the round.
		const auto& styleSheet = mWidget->getUISceneNode()->getStyleSheet();
		const ElementDefinition::VariableContext context{
			mWidget->getParentWidget(),
			mGlobalDefinition.get(),
			&styleSheet,
			styleSheet.getVersion(),
			Node::getParentChanges(),
			sVariableChanges.load( std::memory_order_relaxed ) };
		if ( !( context == definition.mCheckedContext ) ) {
			definition.mCheckedContext = context;
			++definition.mCheckedRound;
		}
	}

	const auto colorScheme = mWidget->getUISceneNode()->getColorSchemePreference();
	const auto isCurrent = [&]( const ElementDefinition::ResolvedProperty& kept ) {
		if ( kept.colorScheme != colorScheme )
			return false;
		if ( !ownVariables && kept.checkedRound == definition.mCheckedRound )
			return true;
		SmallVector<UIStyle*, 8> owners;
		for ( const auto& input : kept.inputs ) {
			UIStyle* owner = nullptr;
			UIStyle* from = input.referrer < 0 ? this : owners[input.referrer];
			const StyleSheetVariable* variable = from->getVariableRef( input.nameHash, &owner );
			if ( variable ? !input.found || variable->getValue() != input.value : input.found )
				return false;
			owners.push_back( owner );
		}
		return true;
	};

	auto& shared = definition.mResolvedProperties[slot];
	if ( shared && isCurrent( *shared ) ) {
		if ( !ownVariables )
			shared->checkedRound = definition.mCheckedRound;
		return shared;
	}

	// A result still being read is left as it is.
	if ( !shared || shared.isShared() )
		shared =
			ElementDefinition::ResolvedPropertyPtr( new ElementDefinition::ResolvedProperty() );
	shared->property = *property;
	shared->colorScheme = colorScheme;
	shared->inputs.clear();
	shared->checkedRound = ownVariables ? 0 : definition.mCheckedRound;
	substituteVarValues( &shared->property, &shared->inputs );
	return shared;
}

UIStyle::PropertyResolution UIStyle::getResolvedLocalProperty( PropertyId propId ) {
	return resolveProperty( getLocalProperty( propId ) );
}

void UIStyle::addStructurallyVolatileWidgetFromParent() {
	if ( mGlobalDefinition && mGlobalDefinition->isStructurallyVolatile() && mWidget->getParent() &&
		 mWidget->getParent()->isWidget() &&
		 mWidget->getParent()->asType<UIWidget>()->getUIStyle() ) {
		mWidget->getParent()->asType<UIWidget>()->getUIStyle()->addStructurallyVolatileChild(
			mWidget );
	}
}

void UIStyle::removeStructurallyVolatileWidgetFromParent() {
	if ( mGlobalDefinition && mGlobalDefinition->isStructurallyVolatile() && mWidget->getParent() &&
		 mWidget->getParent()->isWidget() &&
		 mWidget->getParent()->asType<UIWidget>()->getUIStyle() ) {
		mWidget->getParent()->asType<UIWidget>()->getUIStyle()->removeStructurallyVolatileChild(
			mWidget );
	}
}

}} // namespace EE::UI
