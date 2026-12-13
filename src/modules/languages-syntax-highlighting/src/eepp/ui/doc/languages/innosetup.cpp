#include <eepp/ui/doc/languages/innosetup.hpp>
#include <eepp/ui/doc/languages/pascal.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

SyntaxDefinition& addInnoSetup() {
	constexpr auto RegEx = SyntaxPatternMatchType::RegEx;
	auto* manager = SyntaxDefinitionManager::instance();
	auto pascal = PascalSyntax::make( "Inno Setup Pascal" );
	pascal.addPatternsToFront( {
		{ { R"iss((?i)^[\t ]*\[code\][\t ]*(?=\r?\n|\z))iss" }, "keyword", "", RegEx },
		{ { R"iss(^[\t ]*#[\t ]*[A-Za-z_][A-Za-z0-9_]*[^\r\n]*)iss" }, "keyword", "", RegEx },
		{ { R"iss(\{#[^{}\r\n]*\})iss" }, "keyword", "", RegEx },
	} );
	pascal.addSymbols( { "ansichar", "ansistring", "int64", "longword", "pchar", "string",
						 "tarrayofstring", "tdatetime", "tform", "tinputquerywizardpage",
						 "tmsgboxtype", "tobject", "twizardform", "variant", "widechar",
						 "widestring" },
					   "type" );
	pascal.addSymbols( { "mbinformation", "mbconfirmation", "mberror", "mbcriticalerror", "idyes",
						 "idno", "idok", "idcancel", "wizardform", "uninstallprogressform" },
					   "literal" );
	pascal.addSymbols( { "initializewizard", "initializesetup", "log", "msgbox", "expandconstant",
						 "assigned", "setlength", "length", "inttostr" },
					   "function" );
	pascal.setVisible( false );
	manager->add( std::move( pascal ) );

	// A new section header (including [/Code]) ends Pascal. Another [Code] does not.
	// No global line-comment prefix: ';' outside [Code], '//' inside.
	return manager->add(
		{ "Inno Setup",
		  { "%.iss$", "%.[iI][sS][sS]$" },
		  {
			  { { R"iss((?i)^[\t ]*\[code\][\t ]*(?=\r?\n|\z))iss",
				  R"iss((?i)^[\t ]*\[(?!code\])/?[a-z][a-z0-9_]*\][\t ]*(?=\r?\n|\z))iss" },
				"keyword",
				"Inno Setup Pascal",
				RegEx },
			  { { R"iss(^[\t ]*\[/?[A-Za-z][A-Za-z0-9_]*\][\t ]*(?=\r?\n|\z))iss" },
				"keyword",
				"",
				RegEx },
			  { { R"iss(^[\t ]*;[^\r\n]*)iss" }, "comment", "", RegEx },
			  { { R"iss(^[\t ]*#[\t ]*[A-Za-z_][A-Za-z0-9_]*[^\r\n]*)iss" }, "keyword", "", RegEx },
			  { { R"iss(\{#[^{}\r\n]*\})iss" }, "keyword", "", RegEx },
			  { { R"iss(\{\{)iss" }, "normal", "", RegEx },
			  { { R"iss(\{(?:[A-Za-z\\][^{}\r\n]*|%[^{}\r\n]+)\})iss" }, "literal", "", RegEx },
			  { { R"iss((^[\t ]*[A-Za-z0-9_][A-Za-z0-9_.-]*)([\t ]*=))iss" },
				{ "normal", "parameter", "operator" },
				"",
				RegEx },
			  { { R"iss((^[\t ]*|;[\t ]*)([A-Za-z][A-Za-z0-9_]*)([\t ]*:))iss" },
				{ "normal", "normal", "parameter", "operator" },
				"",
				RegEx },
			  { { R"iss("(?:[^"\r\n]|"")*(?:"|(?=\r?\n|\z)))iss" }, "string", "", RegEx },
		  },
		  {},
		  "",
		  {},
		  "innosetup" } );
}

}}}} // namespace EE::UI::Doc::Language
