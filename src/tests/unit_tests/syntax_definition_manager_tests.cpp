#include "utest.hpp"

#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

using namespace EE::UI::Doc;

UTEST( SyntaxDefinitionManager, explicitExtensionPriorityOverridesHtmlHeader ) {
	auto* manager = SyntaxDefinitionManager::createSingleton();
	auto& preferred =
		manager->add( { "Syntax Priority Test", { "%.eeppsyntaxpriority$" }, {}, {}, "" } );
	preferred.setExtensionPriority( true );

	constexpr auto htmlHeader = "<!DOCTYPE html>\n<html>";
	EXPECT_EQ( &preferred, &manager->find( "test.eeppsyntaxpriority", htmlHeader ) );
	EXPECT_EQ( &manager->getByLanguageName( "HTML" ), &manager->find( "test.html", htmlHeader ) );

	auto originalAssociations = manager->getFileAssociations();
	auto associations = originalAssociations;
	associations["*.eeppsyntaxpriority"] = "html";
	manager->setFileAssociations( std::move( associations ) );
	EXPECT_EQ( &manager->getByLanguageName( "HTML" ),
			   &manager->find( "test.eeppsyntaxpriority", htmlHeader ) );
	manager->setFileAssociations( std::move( originalAssociations ) );
}
