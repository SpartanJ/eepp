#ifndef EE_UI_UISTYLE_HPP
#define EE_UI_UISTYLE_HPP

#include <atomic>
#include <eepp/graphics/fontstyleconfig.hpp>
#include <eepp/math/ease.hpp>
#include <eepp/ui/css/animationdefinition.hpp>
#include <eepp/ui/css/elementdefinition.hpp>
#include <eepp/ui/css/propertyidset.hpp>
#include <eepp/ui/css/propertyvalue.hpp>
#include <eepp/ui/css/stylesheetproperty.hpp>
#include <eepp/ui/css/stylesheetstyle.hpp>
#include <eepp/ui/css/transitiondefinition.hpp>
#include <eepp/ui/uistate.hpp>
#include <memory>
#include <span>
#include <string_view>
#include <variant>

namespace EE { namespace Graphics {
class Font;
}} // namespace EE::Graphics

namespace EE { namespace UI { namespace CSS {
class StyleSheetPropertyAnimation;
class StyleSheet;
}}} // namespace EE::UI::CSS

namespace EE { namespace UI {

using namespace EE::UI::CSS;

class UIWidget;

class EE_API UIStyle : public UIState {
  public:
	static UIStyle* New( UIWidget* widget );

	UIStyle( const UIStyle& ) = delete;
	UIStyle& operator=( const UIStyle& ) = delete;
	UIStyle( UIStyle&& ) = delete;
	UIStyle& operator=( UIStyle&& ) = delete;

	virtual ~UIStyle();

	bool stateExists( const Uint32& state ) const;

	void load();

	void onStateChange();

	const StyleSheetProperty* getStatelessStyleSheetProperty( const PropertyId& propertyId ) const;

	void setStyleSheetProperties( const StyleSheetProperties& properties );

	void setStyleSheetProperty( const StyleSheetProperty& property );

	void setStyleSheetVariable( const StyleSheetVariable& variable );

	bool hasTransition( const std::string& propertyName );

	StyleSheetPropertyAnimation* getAnimation( const PropertyDefinition* propertyDef );

	bool hasAnimation( const PropertyDefinition* propertyDef );

	TransitionDefinition getTransition( const std::string& propertyName );

	bool isChangingState() const;

	StyleSheetVariable getVariable( const std::string& variable );

	/** Resolve a color variable without copying its stored text. */
	Color getColorVariable( const std::string& variable, Color fallback );

	bool getForceReapplyProperties() const;

	void setForceReapplyProperties( bool forceReapplyProperties );

	bool getDisableAnimations() const;

	void setDisableAnimations( bool disableAnimations );

	bool isStructurallyVolatile() const;

	void reloadFontFamily();

	void addStructurallyVolatileChild( UIWidget* widget );

	void removeStructurallyVolatileChild( UIWidget* widget );

	const UnorderedSet<UIWidget*>& getStructurallyVolatileChildren() const;

	const StyleSheetProperty* getProperty( const PropertyId& id ) const;

	bool hasProperty( const PropertyId& propertyId ) const;

	bool hasLocalProperty( PropertyId propId ) const;

	StyleSheetProperty* getInheritedProperty( PropertyId propId,
											  UIStyle** ownerStyle = nullptr ) const;

	void resetGlobalDefinition( bool force = false );

	void resetCachedProperties();

	void applyInheritedProperties();

	/** Tells that the flags of a widget changed: with UI_IGNORE_GLOBAL_CSS it no longer declares
	 * the variables of the rules it matches, which its descendants may be using. */
	static void onFlagsChange( Uint64 before, Uint64 after );

	const std::shared_ptr<ElementDefinition> getDefinition() const { return mDefinition; }

	void applyVarValues( StyleSheetProperty* style );

	/**
	 * @return The declaration that currently wins the cascade for @p propId in the widget's
	 * current state (element style or matched rules), without var() substitution.
	 */
	const StyleSheetProperty* getCascadedProperty( PropertyId propId ) {
		return getLocalProperty( propId );
	}

	struct PropertySource {
		const StyleSheetProperty* property{ nullptr };
		const StyleSheetStyle* rule{ nullptr };
		UIWidget* widget{ nullptr };
	};

	/** Returns the declaration supplying a property, following CSS inheritance and resolved
	 * inherit values. A null rule denotes an element style; an empty result denotes native/default
	 * state. Borrowed pointers are valid only until the next style or tree change. */
	PropertySource getPropertySource( PropertyId propId );

	/** The inline declarations, or null when the widget has none. */
	const StyleSheetStyle* getElementStyle() const { return mElementStyle.get(); }

	/** Compares declarations of different IDs that map to the same computed edge. Rule order
	 * follows stylesheet attachment order; declaration order only breaks ties within a rule. */
	bool declarationWins( const StyleSheetProperty& candidate, const StyleSheetProperty& other );

	/** @return Widgets whose styles are refreshed when this widget changes state. */
	const UnorderedSet<UIWidget*>& getRelatedWidgets() const { return links().relatedWidgets; }

  private:
	/** The related widgets reached by a change in progress. */
	struct RelatedUpdate {
		UnorderedSet<UIWidget*> visited;
		SmallVector<UIWidget*, 16> pending;
		bool wholeTree{ false };
	};

  public:
	/** While it lives, a change doesn't update the related widgets: every widget of the tree is
	 * being updated by itself. */
	class EE_API TreeReloadScope {
	  public:
		TreeReloadScope();

		~TreeReloadScope();

		TreeReloadScope( const TreeReloadScope& ) = delete;

		TreeReloadScope& operator=( const TreeReloadScope& ) = delete;

	  private:
		RelatedUpdate mUpdate;
		RelatedUpdate* mPrevious;
	};

	/** While it lives, the elements below those whose variables change are updated once, at its
	 * end: the changed elements of a tree are usually inside of each other. */
	class EE_API VariableWalkScope {
	  public:
		VariableWalkScope();

		~VariableWalkScope();

		VariableWalkScope( const VariableWalkScope& ) = delete;

		VariableWalkScope& operator=( const VariableWalkScope& ) = delete;

	  private:
		UnorderedSet<UIWidget*> mChanged;
		bool mOutermost;
	};

  protected:
	static UnorderedSet<UIWidget*>* sVariableWalks;

	// Saves a descendant's own value before an inherited one reaches it.
	friend class UIWidget;
	friend class UINode;

	class EE_API PropertyResolution {
	  public:
		PropertyResolution( const PropertyResolution& ) = delete;
		PropertyResolution& operator=( const PropertyResolution& ) = delete;
		PropertyResolution( PropertyResolution&& other ) noexcept;
		PropertyResolution& operator=( PropertyResolution&& ) = delete;
		~PropertyResolution();

		const StyleSheetProperty* get() const { return mProperty; }

	  private:
		friend class UIStyle;
		static constexpr Uint32 NoSlot = static_cast<Uint32>( -1 );

		PropertyResolution( UIStyle* owner, const StyleSheetProperty* property,
							Uint32 slot = NoSlot ) :
			mOwner( owner ), mProperty( property ), mSlot( slot ) {}

		PropertyResolution( ElementDefinition::ResolvedPropertyPtr shared ) :
			mOwner( nullptr ),
			mProperty( &shared->property ),
			mSlot( NoSlot ),
			mShared( std::move( shared ) ) {}

		void release();

		UIStyle* mOwner;
		const StyleSheetProperty* mProperty;
		Uint32 mSlot;
		/** Keeps a result shared through the definition alive while it is read. */
		ElementDefinition::ResolvedPropertyPtr mShared;
	};

	// Keep the flags first so they can reuse UIState's tail padding.
	bool mChangingState : 1;
	bool mForceReapplyProperties : 1;
	bool mDisableAnimations : 1;
	bool mFirstState : 1;
	bool mReapplySubstituted : 1 { false };
	UIWidget* mWidget;
	// Most widgets have no inline style: it's created with its first declaration.
	std::unique_ptr<StyleSheetStyle> mElementStyle;
	std::shared_ptr<ElementDefinition> mGlobalDefinition;
	std::shared_ptr<ElementDefinition> mDefinition;
	// Few widgets have any of these, and the empty tables of all of them were over half of the size
	// of a style: they're created together with the first one that is needed.
	struct Links {
		AnimationsMap animations;
		UnorderedSet<UIWidget*> relatedWidgets;
		UnorderedSet<UIWidget*> subscribedWidgets;
		UnorderedSet<UIWidget*> structurallyVolatileChildren;
	};
	std::unique_ptr<Links> mLinks;
	Uint32 mPropertyResolutionDepth{ 0 };
	// Last resolved declarations for visible, enabled, display and visibility. Zero is absent.
	Uint8 mResolvedVisibilityState[4]{};
	Uint64 mLoadedVersion{ 0 };
	const StyleSheet* mLoadedStyleSheet{ nullptr };
	/** Lazily allocated for styles that use substitutions. The common, non-reentrant resolution
	 * needs no container allocation; nested slots are retained for later reuse. */
	std::unique_ptr<StyleSheetProperty> mPropertyResolutionSlot;
	SmallVector<std::unique_ptr<StyleSheetProperty>, 2> mNestedPropertyResolutionSlots;
	struct PropertyFallback {
		PropertyId propertyId;
		Uint32 index;
		const PropertyDefinition* definition;
		std::string nativeValue;
		bool inherited;
	};
	SmallVector<PropertyFallback, 0> mPropertyFallbacks;
	/** The widget's own values of the properties stylesheets declare, as they were before the
	 * first declaration applied, restored once no rule declares them, as after a theme change.
	 * Every styled widget saves a couple dozen, nearly all never restored: most are saved as
	 * numbers, and only those that are not take text, packed in one buffer. */
	class EE_API BaseValues {
	  public:
		struct Record {
			PropertyId propertyId;
			// A minimum size given from code, not by the style: restored as one from code.
			bool fromCode;
			// For a layer property, the layer: a layer the widget had of its own keeps it.
			Uint32 index;
			struct Text {
				Uint32 offset;
				Uint32 length;
			};
			std::variant<CSS::PropertyValue, Text> value;
		};

		bool empty() const { return mRecords.empty(); }

		/** Takes the room for @p count values more. */
		void reserve( size_t count );

		/** @return The value of a property, of its first saved layer if it has many, or null. Valid
		 * until the next change. */
		const Record* find( PropertyId propertyId ) const;

		const Record* find( PropertyId propertyId, Uint32 index ) const;

		std::string getText( const Record& record ) const;

		void add( PropertyId propertyId, std::string_view text, bool fromCode = false,
				  Uint32 index = 0 );

		void add( PropertyId propertyId, const CSS::PropertyValue& value, bool fromCode = false );

		void erase( const Record* record );

		/** Erases every layer of a property. */
		void eraseAll( PropertyId propertyId );

	  private:
		SmallVector<Record, 0> mRecords;
		SmallVector<char, 0> mText;
	};
	BaseValues mBaseValues;
	// For each layer property, how many layers the style last applied it to: the layers past a
	// shorter declaration, or all of them once it leaves, go back to their initial value, and no
	// layer it never reached does.
	SmallVector<std::pair<PropertyId, Uint32>, 0> mAppliedLayerCounts;
	// Inline layout sizes, as from markup, that a stylesheet width or height replaced with its
	// important declaration; they return when no rule declares that width or height any more.
	SmallVector<StyleSheetProperty, 0> mReplacedLayoutSizes;
	// Transitions of this style still running, counted by the transitions themselves, which can
	// outlive the style: stopTransition() looks for them only while there are any.
	std::shared_ptr<Uint32> mRunningTransitions;
	// The stateless declaration capturePropertyFallback() last counted the layers of, after
	// substitution, so the layers of one declaration resolve it once. Cleared each state change.
	const StyleSheetProperty* mCountedStateless{ nullptr };
	size_t mCountedStatelessLayers{ 0 };

	explicit UIStyle( UIWidget* widget );

	void onDocumentDirectionChanged();

	void applyLightDarkValues( StyleSheetProperty* style );

	void applyLightDarkValue( std::string& newValue );

	StyleSheetStyle& ensureElementStyle();

	/** What the style holds, or an empty one that is shared. */
	const Links& links() const;

	Links& ensureLinks();

	const StyleSheetVariable* getVariableRef( const std::string& variable );

	/** @param owner Receives the style of the element that declares the variable. */
	const StyleSheetVariable* getVariableRef( String::HashType nameHash,
											  UIStyle** owner = nullptr );

	/** Counts the changes of the variables any element declares, by its rules or its own, so what
	 * was resolved from them before is known to need a check. */
	static std::atomic<Uint64> sVariableChanges;

	/** Filled with every variable read, in order. */
	using VariableInputs = decltype( ElementDefinition::ResolvedProperty::inputs );

	/** A variable whose own value is being resolved. Refers to the ones that led to it. */
	struct VariableReference {
		const StyleSheetVariable* variable;
		const VariableReference* previous;
		Int32 input;
		bool keepQuotes;
	};

	/** @param reference The variable whose value @p property holds, or null for a declaration.
	 * With one, @p property has no definition: its value is part of another one. */
	void setVariableFromValue( StyleSheetProperty* property, VariableInputs* inputs = nullptr,
							   const VariableReference* reference = nullptr );

	void substituteVarValues( StyleSheetProperty* property, VariableInputs* inputs );

	void updateState();

	static RelatedUpdate* sRelatedUpdate;

	void updateRelatedWidgets();

	void subscribeNonCacheableStyles();

	void unsubscribeNonCacheableStyles();

	void subscribeRelated( UIWidget* widget );

	void unsubscribeRelated( UIWidget* widget );

	void removeFromSubscribedWidgets( UIWidget* widget );

	void removeRelatedWidgets();

	/** @param transient Whether only the current state declares it, as isTransientProperty() tells:
	 * the value it replaces is kept, to return with the state. */
	void applyStyleSheetProperty( const StyleSheetProperty& property,
								  const std::shared_ptr<ElementDefinition>& prevDefinition,
								  bool transient );

	void capturePropertyFallback( const StyleSheetProperty& property );

	bool isTransientProperty( PropertyId propertyId ) const;

	/** @return True if a value has a length in em, ex or ch, which follows the font size. */
	static bool usesFontRelativeLength( const CSS::StyleSheetProperty& property );

	/** The properties of an image layer: the image and those that place and color it. */
	static std::span<const PropertyId> getLayerProperties( bool background );

	void removeUndeclaredLayers( PropertyId propertyId, int count );

	/** Adds the layer properties to apply again when a changed image list declares layers the
	 * widget does not have: a new layer starts from the initial values, also where the
	 * declaration of its size or position did not change. */
	void addNewLayerProperties( PropertyIdSet& changedProperties );

	void resetUndeclaredLayerProperty( const PropertyDefinition* definition,
									   const std::shared_ptr<ElementDefinition>& prevDefinition,
									   int fromIndex = 0 );

	/** Propagates a value just applied with applyStyleSheetProperty() to the descendants that
	 * inherit it. */
	void propagateAppliedProperty( const StyleSheetProperty& property );

	/** Stops the running transitions of a property at index, or with andAbove at index and every
	 * one after it. */
	void stopTransition( const PropertyDefinition* definition, Uint32 index,
						 bool andAbove = false );

	/** The first layer from index on with no fallback to restore: the layers below it from index
	 * are the widget's own, the ones from it on a state's. */
	Uint32 ownLayersEnd( PropertyId propertyId, Uint32 index ) const;

	bool restorePropertyFallbacks( PropertyId propertyId,
								   const std::shared_ptr<ElementDefinition>& prevDefinition,
								   Uint32 firstIndex = 0 );

	void clearPropertyFallbacks( PropertyId propertyId );

	void captureBaseValue( PropertyId propertyId );

	/** Saves the values a layer property had on the layers the widget already has, before a
	 * rule first sets it there: they come back once no rule declares it. */
	void captureLayerBaseValues( const StyleSheetProperty& property );

	bool restoreBaseValue( PropertyId propertyId,
						   const std::shared_ptr<ElementDefinition>& prevDefinition );

	/** Gives the descendants that inherited a property their own value back, when the widget that
	 * declared it has no value of its own for them to inherit. */
	void restoreDescendantsBaseValue( PropertyId propertyId );

	void updateAnimations();

	void startAnimations( const AnimationsMap& animations );

	void removeAllAnimations();

	void removeAnimation( const PropertyDefinition* propertyDefinition,
						  const Uint32& propertyIndex );

	StyleSheetProperty* getLocalProperty( PropertyId propId );

	PropertyResolution resolveProperty( const StyleSheetProperty* property );

	/** @return @p property resolved through the result its definition keeps, or null when it isn't
	 * a property of the current definition. */
	ElementDefinition::ResolvedPropertyPtr
	resolveSharedProperty( const StyleSheetProperty* property );

	PropertyResolution getResolvedLocalProperty( PropertyId propId );

	/** Applies again the declarations of every widget below @p widget that use var(). Theirs stay
	 * the same when an ancestor's variable changes, but what they resolve to doesn't. */
	static void reapplySubstitutedBelow( UIWidget* widget );

	void addStructurallyVolatileWidgetFromParent();

	void removeStructurallyVolatileWidgetFromParent();
};

}} // namespace EE::UI

#endif
