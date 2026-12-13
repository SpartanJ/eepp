#include <eepp/ui/doc/languages/swig.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

SyntaxDefinition& addSwig() {
	auto* manager = SyntaxDefinitionManager::instance();
	auto syntax = manager->getByLSPName( "cpp" );
	syntax.setLanguageName( "SWIG" ).setFileTypes( { "%.i$", "%.swg$" } ).setHeaders( {} );
	syntax.addPatternsToFront( {
		{ { "%%[{}]" }, "keyword" },
		// At the start of a line, also recognize macros from SWIG's library.
		{ { "^[ \t]*(%%[%a_][%w_]*)" }, std::vector<std::string>{ "normal", "keyword" } },
		// Elsewhere, only recognize known directives so a%b keeps its C++ meaning.
		{ { R"rx(%(?:apply|beginfile|clear|constant|define|echo|enddef|endoffile|extend|feature|fragment|ignore|immutable|import|importfile|include|includefile|inline|insert|module|mutable|namewarn|native|parms|pragma|rename|template|typedef|typemap|types|varargs|warn)\b)rx" },
		  "keyword",
		  "",
		  SyntaxPatternMatchType::RegEx },
	} );
	return manager->add( std::move( syntax ) );
}

}}}} // namespace EE::UI::Doc::Language
