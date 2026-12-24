#ifndef EE_UI_CSS_STYLESHEETSPECIFICATION_HPP
#define EE_UI_CSS_STYLESHEETSPECIFICATION_HPP

#include <eepp/config.hpp>
#include <eepp/core/containers.hpp>
#include <eepp/system/functionstring.hpp>
#include <eepp/system/singleton.hpp>
#include <eepp/ui/css/drawableimageparser.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/css/propertyidset.hpp>
#include <eepp/ui/css/shorthanddefinition.hpp>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace EE { namespace UI {
class UIWidget;
}} // namespace EE::UI

namespace EE { namespace UI { namespace CSS {

class PropertySpecification;

typedef std::function<bool( const UIWidget* node, int a, int b, const FunctionString& data )>
	StyleSheetNodeSelector;

struct StructuralSelector {
	StructuralSelector( StyleSheetNodeSelector selector, int a = 0, int b = 0,
						const FunctionString& data = {} ) :
		selector( selector ), a( a ), b( b ), data( data ) {}
	StyleSheetNodeSelector selector;
	int a;
	int b;
	FunctionString data;
};

class EE_API StyleSheetSpecification {
	SINGLETON_DECLARE_HEADERS( StyleSheetSpecification )
  public:
	StyleSheetSpecification();

	~StyleSheetSpecification();

	PropertyDefinition& registerProperty( PropertyId id, std::string_view propertyName,
										  std::string_view defaultValue, bool inherited = false );

	PropertyDefinition* registerProperty( std::string_view propertyName,
										  std::string_view defaultValue, bool inherited = false );

	const PropertyDefinition* getProperty( const PropertyId& id ) const;

	const PropertyDefinition* getProperty( const char* name ) const;

	const PropertyDefinition* getProperty( std::string_view name ) const;

	const PropertyDefinition* getProperty( const std::string& name ) const;

	const PropertyIdSet& getInheritableProperties() const;

	ShorthandDefinition& registerShorthand( ShorthandId id, const std::string& name,
											const std::vector<std::string>& properties,
											const std::string& shorthandFuncName );

	ShorthandDefinition* registerShorthand( const std::string& name,
											const std::vector<std::string>& properties,
											const std::string& shorthandFuncName );

	const ShorthandDefinition* getShorthand( const ShorthandId& id ) const;

	const ShorthandDefinition* getShorthand( const std::string& name ) const;

	bool isShorthand( const std::string& name ) const;

	void registerNodeSelector( const std::string& name, StyleSheetNodeSelector nodeSelector );

	StructuralSelector getStructuralSelector( const std::string& name );

	void registerShorthandParser( const std::string& name,
								  ShorthandParserFunc shorthandParserFunc );

	ShorthandParserFunc getShorthandParser( const std::string& name );

	DrawableImageParser& getDrawableImageParser();

  protected:
	PropertySpecification* mPropertySpecification;
	DrawableImageParser mDrawableImageParser;
	UnorderedMap<std::string, ShorthandParserFunc> mShorthandParsers;
	UnorderedMap<std::string, StyleSheetNodeSelector> mNodeSelectors;

	void registerDefaultShorthandParsers();

	void registerDefaultProperties();

	void registerDefaultNodeSelectors();

	void validateBuiltinRegistrations();
};

}}} // namespace EE::UI::CSS

#endif
