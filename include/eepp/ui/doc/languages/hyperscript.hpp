#ifndef EE_UI_DOC_HYPERSCRIPT_HPP
#define EE_UI_DOC_HYPERSCRIPT_HPP

#include <eepp/ui/doc/syntaxdefinition.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

struct HyperscriptSyntax {
	static void registerLanguage( SyntaxDefinitionManager& manager );
	static std::vector<SyntaxPattern> patterns();
};

}}}} // namespace EE::UI::Doc::Language

#endif
