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
#include <utility>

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
			/** The input whose value refers to this one, looked up from the element that declares
			 * that value, or -1 when the property refers to it itself. Always an earlier input. */
			Int32 referrer;
		};
		StyleSheetProperty property;
		SmallVector<Input, 2> inputs;
		ColorSchemePreference colorScheme;
		Uint32 users{ 0 };
	};

	/** Shares a resolved property. Styles are only applied from one thread, and every property
	 * applied to a widget takes and releases one of these, so the count is a plain integer:
	 * std::shared_ptr counts with atomic operations. */
	class ResolvedPropertyPtr {
	  public:
		ResolvedPropertyPtr() = default;

		explicit ResolvedPropertyPtr( ResolvedProperty* property ) : mProperty( property ) {
			acquire();
		}

		ResolvedPropertyPtr( const ResolvedPropertyPtr& other ) : mProperty( other.mProperty ) {
			acquire();
		}

		ResolvedPropertyPtr( ResolvedPropertyPtr&& other ) noexcept :
			mProperty( std::exchange( other.mProperty, nullptr ) ) {}

		ResolvedPropertyPtr& operator=( ResolvedPropertyPtr other ) noexcept {
			std::swap( mProperty, other.mProperty );
			return *this;
		}

		~ResolvedPropertyPtr() {
			if ( mProperty && --mProperty->users == 0 )
				delete mProperty;
		}

		bool isShared() const { return mProperty && mProperty->users > 1; }

		ResolvedProperty& operator*() const { return *mProperty; }

		ResolvedProperty* operator->() const { return mProperty; }

		explicit operator bool() const { return nullptr != mProperty; }

	  private:
		ResolvedProperty* mProperty{ nullptr };

		void acquire() {
			if ( mProperty )
				++mProperty->users;
		}
	};

	StyleSheetStyleVector mStyles;
	StyleSheetProperties mProperties;
	StyleSheetVariables mVariables;
	PropertyIdSet mPropertyIds;
	std::vector<const CSS::StyleSheetProperty*> mTransitionProperties;
	ComputedTransitions mTransitions;
	std::vector<const CSS::StyleSheetProperty*> mAnimationProperties;
	/** Keyed as mProperties, whose values these are resolved from. Kept by UIStyle. */
	UnorderedMap<Uint32, ResolvedPropertyPtr> mResolvedProperties;
	bool mStructurallyVolatile;
	bool mUsesDirection{ false };

	void findVariables( const CSS::StyleSheetStyle* style );

	void resolveVariables();
};

}}} // namespace EE::UI::CSS

#endif // EE_UI_CSS_ELEMENTDEFINITION_HPP
