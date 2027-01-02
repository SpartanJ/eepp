#include "utest.hpp"
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/uuid.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uidropdownlist.hpp>
#include <eepp/ui/uifiledialog.hpp>
#include <eepp/ui/uilistbox.hpp>
#include <eepp/ui/uimultimodelview.hpp>
#include <eepp/ui/uiscenenode.hpp>

using namespace EE;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

UTEST( UIFileDialog, OpenedDialogFollowsItsFilters ) {
	UIApplication app(
		WindowSettings( 640, 480, "eepp - File Dialog Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	const std::string path =
		Sys::getTempPath() + "eepp-file-dialog-" + UUID().toString() + FileSystem::getOSSlash();
	ASSERT_TRUE( FileSystem::makeDir( path ) );
	for ( const auto* name : { "a.css", "b.xml", "c.txt", ".hidden.css" } )
		FileSystem::fileWrite( path + name, "x" );
	// The name isn't enough on Windows, where being hidden is an attribute of the file.
	FileSystem::fileHide( path + ".hidden.css" );
	ASSERT_TRUE( FileSystem::fileIsHidden( path + ".hidden.css" ) );
	FileSystem::makeDir( path + "folder" );

	auto* dialog = UIFileDialog::New( UIFileDialog::DefaultFlags, "*.css", path );
	dialog->addFilePattern( "*.xml;*.txt" );
	dialog->addFilePattern( "*" );
	auto* types = dialog->getFileTypeList()->getListBox();
	const auto count = [dialog] { return dialog->getMultiView()->getModel()->rowCount(); };
	dialog->setShowHidden( false );
	EXPECT_EQ( count(), 2u );
	types->setSelected( 1 );
	EXPECT_EQ( count(), 3u );
	types->setSelected( 2 );
	EXPECT_EQ( count(), 4u );
	dialog->setShowHidden( true );
	EXPECT_EQ( count(), 5u );
	dialog->setShowOnlyFolders( true );
	EXPECT_EQ( count(), 1u );

	for ( const auto* name : { "a.css", "b.xml", "c.txt", ".hidden.css", "folder" } )
		FileSystem::fileRemove( path + name );
	FileSystem::fileRemove( path );
}
