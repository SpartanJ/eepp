#ifndef EE_UI_DOC_Pascal
#define EE_UI_DOC_Pascal

#include <eepp/ui/doc/syntaxdefinition.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

struct PascalSyntax {
	static SyntaxDefinition make( const std::string& name, std::vector<std::string> files = {} );
};

extern SyntaxDefinition& addPascal();

}}}} // namespace EE::UI::Doc::Language

#endif
