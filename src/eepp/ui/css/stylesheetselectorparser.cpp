#include <eepp/ui/css/stylesheetselectorparser.hpp>

#include <eepp/system/functionstring.hpp>

namespace EE { namespace UI { namespace CSS {

StyleSheetSelectorParser::StyleSheetSelectorParser() {}

StyleSheetSelectorParser::StyleSheetSelectorParser( std::string name ) {
	System::FunctionString::forEachParameter( name, [this]( std::string_view item, bool quoted ) {
		if ( !quoted ) {
			std::string selector( item );
			String::replaceAll( selector, "\n", "" );
			String::replaceAll( selector, "\t", "" );
			selectors.emplace_back( selector );
		}
		return true;
	} );
}

}}} // namespace EE::UI::CSS
