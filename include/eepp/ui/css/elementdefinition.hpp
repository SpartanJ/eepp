#ifndef EE_UI_CSS_ELEMENTDEFINITION_HPP
#define EE_UI_CSS_ELEMENTDEFINITION_HPP

#include <eepp/core/noncopyable.hpp>
#include <eepp/core/small_vector.hpp>
#include <eepp/ui/colorschemepreferences.hpp>
#include <eepp/ui/css/propertyidset.hpp>
#include <eepp/ui/css/stylesheetproperty.hpp>
#include <eepp/ui/css/stylesheetstyle.hpp>
#include <eepp/ui/css/transitiondefinition.hpp>

#include <memory>

namespace EE { namespace UI {

class UIStyle;

}} // namespace EE::UI

namespace EE { namespace UI { namespace CSS {

class EE_API ElementDefinition : NonCopyable {
  public:
	ElementDefinition( const StyleSheetStyleVector& styleSheetStyles );

	StyleSheetProperty* getProperty( const PropertyId& id );

	StyleSheetProperty* getPropertyByNameHash( const String::HashType& id );

	const PropertyIdSet& getPropertyIds() const;

	const StyleSheetProperties& getProperties() const;

	const std::vector<const CSS::StyleSheetProperty*>& getTransitionProperties() const;

	const ComputedTransitions& getTransitions() const;

	const std::vector<const CSS::StyleSheetProperty*>& getAnimationProperties() const;

	const StyleSheetVariables& getVariables() const;

	bool isStructurallyVolatile() const;

	const StyleSheetStyleVector& getStyles() const;

	void refresh();

  protected:
	friend class EE::UI::UIStyle;

	/** A property with its var() and light-dark() substituted, and all that the result depends on
	 * besides the property. Elements matching the same rules usually share it. */
	struct ResolvedProperty {
		struct Input {
			String::HashType nameHash;
			std::string value;
			bool found;
		};
		StyleSheetProperty property;
		SmallVector<Input, 2> inputs;
		ColorSchemePreference colorScheme;
	};

	StyleSheetStyleVector mStyles;
	StyleSheetProperties mProperties;
	StyleSheetVariables mVariables;
	PropertyIdSet mPropertyIds;
	std::vector<const CSS::StyleSheetProperty*> mTransitionProperties;
	ComputedTransitions mTransitions;
	std::vector<const CSS::StyleSheetProperty*> mAnimationProperties;
	/** Keyed as mProperties, whose values these are resolved from. Kept by UIStyle. */
	UnorderedMap<Uint32, std::shared_ptr<ResolvedProperty>> mResolvedProperties;
	bool mStructurallyVolatile;
	bool mUsesDirection{ false };

	void findVariables( const CSS::StyleSheetStyle* style );

	void resolveVariables();
};

}}} // namespace EE::UI::CSS

#endif // EE_UI_CSS_ELEMENTDEFINITION_HPP
