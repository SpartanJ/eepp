#include "utest.h"
#include <atomic>
#include <cmath>
#include <eepp/graphics/image.hpp>
#include <eepp/math/math.hpp>
#include <eepp/scene/eventdispatcher.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <eepp/ui/tools/uidiffview.hpp>
#include <eepp/ui/tools/uidocfindreplace.hpp>
#include <eepp/ui/tools/uiimageviewer.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/ui/uiselectbutton.hpp>
#include <thread>

using namespace EE;
using namespace EE::UI;
using namespace EE::UI::Tools;

UTEST( UIDiffView, LoadFromStringsAndVerifyDiffLines ) {
	UIApplication app( WindowSettings{ 800, 600, "eepp - unit tests" } );
	UIDiffView* diffView = UIDiffView::New();
	EXPECT_TRUE( diffView->findAllByType<UIImageViewer>( UI_TYPE_IMAGE_VIEWER ).empty() );

	std::string oldText = "line 1\nline 2\nline 3\nline 4";
	std::string newText = "line 1\nline 2 changed\nline 3\nline 4 added\nline 5";

	diffView->loadFromStrings( oldText, newText );
	EXPECT_TRUE( diffView->findAllByType<UIImageViewer>( UI_TYPE_IMAGE_VIEWER ).empty() );

	const auto& lines = diffView->getDiffLines();

	ASSERT_EQ( (size_t)7, lines.size() );

	EXPECT_EQ( UIDiffView::DiffLineType::Common, lines[0].type );
	EXPECT_TRUE( lines[0].text.toUtf8() == "line 1" );

	EXPECT_EQ( UIDiffView::DiffLineType::Added, lines[1].type );
	EXPECT_TRUE( lines[1].text.toUtf8() == "line 2 changed" );

	EXPECT_EQ( UIDiffView::DiffLineType::Removed, lines[2].type );
	EXPECT_TRUE( lines[2].text.toUtf8() == "line 2" );

	EXPECT_EQ( UIDiffView::DiffLineType::Common, lines[3].type );
	EXPECT_TRUE( lines[3].text.toUtf8() == "line 3" );

	EXPECT_EQ( UIDiffView::DiffLineType::Added, lines[4].type );
	EXPECT_TRUE( lines[4].text.toUtf8() == "line 4 added" );

	EXPECT_EQ( UIDiffView::DiffLineType::Added, lines[5].type );
	EXPECT_TRUE( lines[5].text.toUtf8() == "line 5" );

	EXPECT_EQ( UIDiffView::DiffLineType::Removed, lines[6].type );
	EXPECT_TRUE( lines[6].text.toUtf8() == "line 4" );

	const auto& text = diffView->getEditor()->getDocument().getText();

	std::string expectedCleanText =
		"line 1\nline 2 changed\nline 2\nline 3\nline 4 added\nline 5\nline 4\n";

	std::string textUtf8 = text.toUtf8();
	EXPECT_TRUE( expectedCleanText == textUtf8 );

	eeDelete( diffView );
}

UTEST( UIDiffView, LoadFromPatchAndVerifyCleanText ) {
	UIApplication app( WindowSettings{ 800, 600, "eepp - unit tests" } );
	UIDiffView* diffView = UIDiffView::New();

	std::string patchText = R"patch(+++ b/src/main.cpp
--- a/src/main.cpp
@@ -1,3 +1,3 @@
 int main() {
-  return 0;
+  return 1;
 }
)patch";

	diffView->loadFromPatch( patchText );

	const auto& lines = diffView->getDiffLines();

	ASSERT_EQ( (size_t)5, lines.size() );

	EXPECT_EQ( UIDiffView::DiffLineType::Common, lines[0].type );
	EXPECT_TRUE( lines[0].text.toUtf8() == "int main() {" );
	EXPECT_EQ( 1, lines[0].oldLineNum );
	EXPECT_EQ( 1, lines[0].newLineNum );

	EXPECT_EQ( UIDiffView::DiffLineType::Removed, lines[1].type );
	EXPECT_TRUE( lines[1].text.toUtf8() == "  return 0;" );
	EXPECT_EQ( 2, lines[1].oldLineNum );

	EXPECT_EQ( UIDiffView::DiffLineType::Added, lines[2].type );
	EXPECT_TRUE( lines[2].text.toUtf8() == "  return 1;" );
	EXPECT_EQ( 2, lines[2].newLineNum );

	EXPECT_EQ( UIDiffView::DiffLineType::Common, lines[3].type );
	EXPECT_TRUE( lines[3].text.toUtf8() == "}" );
	EXPECT_EQ( 3, lines[3].oldLineNum );
	EXPECT_EQ( 3, lines[3].newLineNum );

	const auto& text = diffView->getEditor()->getDocument().getText();

	std::string expectedCleanText = "int main() {\n  return 0;\n  return 1;\n}\n\n";

	std::string textUtf8 = text.toUtf8();
	EXPECT_TRUE( expectedCleanText == textUtf8 );

	eeDelete( diffView );
}

UTEST( UIDiffView, MultiFileViewerUsesRequestedViewMode ) {
	UIApplication app( WindowSettings{ 800, 600, "eepp - unit tests" } );
	std::string patchText = R"patch(diff --git a/first.txt b/first.txt
--- a/first.txt
+++ b/first.txt
@@ -1 +1 @@
-old
+new
diff --git a/second.txt b/second.txt
--- a/second.txt
+++ b/second.txt
@@ -1 +1 @@
-before
+after
)patch";

	auto* viewer = UIMultiDiffView::New( patchText, "", UIDiffView::ViewMode::SideBySide, true );
	const auto& diffViews = viewer->getDiffViews();
	ASSERT_EQ( size_t{ 2 }, diffViews.size() );
	EXPECT_EQ( size_t{ 2 }, viewer->getFileCount() );
	EXPECT_EQ( size_t{ 2 }, viewer->getAddedLines() );
	EXPECT_EQ( size_t{ 2 }, viewer->getRemovedLines() );
	EXPECT_TRUE( viewer->isToolbarVisible() );
	for ( const auto* diffView : diffViews ) {
		EXPECT_EQ( UIDiffView::ViewMode::SideBySide, diffView->getViewMode() );
		EXPECT_FALSE( diffView->isViewModeToggleVisible() );
		EXPECT_FALSE( diffView->isCompleteViewToggleVisible() );
		EXPECT_TRUE( diffView->isInteractiveFileHeader() );
	}

	viewer->setViewMode( UIDiffView::ViewMode::Unified );
	viewer->setCollapsed( true );
	EXPECT_EQ( UIDiffView::ViewMode::Unified, viewer->getViewMode() );
	EXPECT_TRUE( viewer->isCollapsed() );
	for ( const auto* diffView : diffViews ) {
		EXPECT_EQ( UIDiffView::ViewMode::Unified, diffView->getViewMode() );
		EXPECT_TRUE( diffView->isCollapsed() );
		EXPECT_TRUE( diffView->getViewLines().empty() );
	}
	viewer->setCollapsed( false );
	for ( const auto* diffView : diffViews ) {
		EXPECT_FALSE( diffView->isCollapsed() );
		EXPECT_FALSE( diffView->getViewLines().empty() );
	}

	eeDelete( viewer );
}

UTEST( UIDiffView, SingleFileFindRevealsMatches ) {
	UIApplication app(
		WindowSettings{ 800, 300, "eepp - unit tests" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	std::string patch = "diff --git a/file.txt b/file.txt\n"
						"--- a/file.txt\n+++ b/file.txt\n@@ -0,0 +1,96 @@\n";
	for ( int line = 0; line < 96; ++line )
		patch += line == 32 || line == 64 ? "+needle\n" : "+filler\n";

	auto* scene = app.getUI();
	auto* dispatcher = scene->getEventDispatcher();
	const auto mod = KeyMod::getDefaultModifier();
	for ( auto mode : { UIDiffView::ViewMode::Unified, UIDiffView::ViewMode::SideBySide } ) {
		auto* view = UIDiffView::New();
		view->setParent( scene->getRoot() );
		view->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		view->setPixelsSize( 800, 300 );
		view->setViewMode( mode );
		view->loadFromPatch( patch );
		scene->flushDirtyStyleAndLayout();

		auto* editor =
			mode == UIDiffView::ViewMode::Unified ? view->getEditor() : view->getRightEditor();
		editor->setFocus();
		dispatcher->sendKeyDown( KEY_F, SCANCODE_F, 0, mod );
		scene->update( Time::Zero );
		scene->update( Seconds( 0.25f ) );
		auto* bar = editor->getFindReplace();
		ASSERT_TRUE( bar && bar->isVisible() );
		auto* input = bar->querySelector<UITextInput>( ".input-find" );
		ASSERT_TRUE( input );

		const auto expectVisibleMatch = [&]( Int64 line ) {
			scene->update( Time::Zero );
			const auto& doc = editor->getDocument();
			const auto selection = doc.getSelection( true );
			EXPECT_TRUE( doc.getSelectedText() == "needle" );
			EXPECT_EQ( line, selection.start().line() );
			const auto match = editor->getScreenPosition( selection.start() );
			EXPECT_GE( match.Top, editor->getScreenPos().y );
			EXPECT_LE( match.Bottom,
					   editor->getScreenPos().y + editor->getPixelsSize().getHeight() );
			if ( mode == UIDiffView::ViewMode::SideBySide )
				EXPECT_EQ( editor->getScroll().y, view->getLeftEditor()->getScroll().y );
		};

		input->setText( "needle" );
		expectVisibleMatch( 32 );
		dispatcher->sendKeyDown( KEY_RETURN, SCANCODE_RETURN, 0, 0 );
		expectVisibleMatch( 64 );
		dispatcher->sendKeyDown( KEY_G, SCANCODE_G, 0, mod | KEYMOD_SHIFT );
		expectVisibleMatch( 32 );

		view->close();
		scene->update( Time::Zero );
	}
}

UTEST( UIDiffView, MultiFileFindNavigatesInDisplayOrder ) {
	UIApplication app(
		WindowSettings{ 800, 300, "eepp - unit tests" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	std::string patch = R"patch(diff --git a/first.txt b/first.txt
--- a/first.txt
+++ b/first.txt
@@ -1 +1 @@
-match match old
+match new
diff --git a/middle.txt b/middle.txt
--- a/middle.txt
+++ b/middle.txt
@@ -1 +1,41 @@
-before
)patch";
	for ( int i = 0; i < 41; ++i )
		patch += "+filler\n";
	patch += R"patch(diff --git a/last.txt b/last.txt
--- a/last.txt
+++ b/last.txt
@@ -1 +1 @@
-before
+match last )patch";
	patch += std::string( 210, 'x' ) + " needle\n";

	auto* viewer = UIMultiDiffView::New( patch );
	const auto& files = viewer->getDiffViews();
	ASSERT_EQ( size_t{ 3 }, files.size() );
	auto* scene = app.getUI();
	scene->flushDirtyStyleAndLayout();
	auto* first = files.front()->getEditor();
	auto* last = files.back()->getEditor();
	last->setFocus();
	auto* dispatcher = scene->getEventDispatcher();
	const auto mod = KeyMod::getDefaultModifier();
	dispatcher->sendKeyDown( KEY_F, SCANCODE_F, 0, mod );
	scene->update( Time::Zero );
	scene->update( Seconds( 0.25f ) );
	scene->flushDirtyStyleAndLayout();
	auto* bar = viewer->querySelector<UIDocFindReplace>( "docfindreplace" );
	ASSERT_TRUE( bar && bar->isVisible() && bar->isReplaceDisabled() );
	EXPECT_FALSE( last->getFindReplace() );
	auto* input = bar->querySelector<UITextInput>( ".input-find" );
	ASSERT_TRUE( input );
	EXPECT_TRUE( dispatcher->getFocusNode() == input );
	const auto barPosition = bar->getScreenPos();
	EXPECT_NEAR( viewer->getScreenPos().x + viewer->getPixelsSize().getWidth(),
				 barPosition.x + bar->getPixelsSize().getWidth(), 1.f );

	input->setText( "match" );
	EXPECT_TRUE( first->getDocument().getSelection( true ).start() == TextPosition( 0, 0 ) );
	EXPECT_TRUE( first->getDocument().getSelectedText() == "match" );
	dispatcher->sendKeyDown( KEY_RETURN, SCANCODE_RETURN, 0, 0 );
	EXPECT_TRUE( first->getDocument().getSelection( true ).start() == TextPosition( 0, 6 ) );
	dispatcher->sendKeyDown( KEY_G, SCANCODE_G, 0, mod );
	EXPECT_TRUE( first->getDocument().getSelection( true ).start() == TextPosition( 1, 0 ) );
	dispatcher->sendKeyDown( KEY_G, SCANCODE_G, 0, mod );
	EXPECT_FALSE( first->getDocument().hasSelection() );
	EXPECT_TRUE( last->getDocument().getSelectedText() == "match" );
	EXPECT_TRUE( bar->getScreenPos() == barPosition );
	auto* viewport = viewer->getScrollView()->getContainer();
	const auto match = last->getScreenPosition( last->getDocument().getSelection().start() );
	EXPECT_GE( match.Top, viewport->getScreenPos().y );
	EXPECT_LE( match.Bottom, viewport->getScreenPos().y + viewport->getPixelsSize().getHeight() );

	dispatcher->sendKeyDown( KEY_G, SCANCODE_G, 0, mod );
	EXPECT_TRUE( first->getDocument().getSelection( true ).start() == TextPosition( 0, 0 ) );
	dispatcher->sendKeyDown( KEY_G, SCANCODE_G, 0, mod | KEYMOD_SHIFT );
	EXPECT_TRUE( last->getDocument().getSelectedText() == "match" );

	viewer->setViewMode( UIDiffView::ViewMode::SideBySide );
	auto* left = files.front()->getLeftEditor();
	auto* right = files.front()->getRightEditor();
	EXPECT_TRUE( left->getDocument().getSelectedText() == "match" );
	dispatcher->sendKeyDown( KEY_G, SCANCODE_G, 0, mod );
	dispatcher->sendKeyDown( KEY_G, SCANCODE_G, 0, mod );
	EXPECT_TRUE( right->getDocument().getSelectedText() == "match" );

	input->setText( "needle" );
	auto* lastRight = files.back()->getRightEditor();
	const auto needle = lastRight->getDocument().getSelection( true );
	EXPECT_TRUE( lastRight->getDocument().getSelectedText() == "needle" );
	EXPECT_GT( lastRight->getScroll().x, 0.f );
	EXPECT_GE( lastRight->getScreenPosition( needle.start() ).Left,
			   lastRight->getScreenPos().x + lastRight->getGutterWidth() );
	EXPECT_LE( lastRight->getScreenPosition( needle.end() ).Left,
			   viewport->getScreenPos().x + viewport->getPixelsSize().getWidth() );

	viewer->setCollapsed( true );
	input->setText( "last" );
	EXPECT_TRUE( files.front()->isCollapsed() );
	EXPECT_TRUE( files[1]->isCollapsed() );
	EXPECT_FALSE( files.back()->isCollapsed() );
	EXPECT_TRUE( lastRight->getDocument().getSelectedText() == "last" );
	input->setText( "LAST" );
	EXPECT_TRUE( lastRight->getDocument().getSelectedText() == "last" );
	dispatcher->sendKeyDown( KEY_S, SCANCODE_S, 0, mod );
	EXPECT_TRUE( input->hasClass( "error" ) );
	dispatcher->sendKeyDown( KEY_S, SCANCODE_S, 0, mod );
	EXPECT_TRUE( lastRight->getDocument().getSelectedText() == "last" );
	input->setText( "l[a]st" );
	dispatcher->sendKeyDown( KEY_P, SCANCODE_P, 0, mod );
	EXPECT_TRUE( lastRight->getDocument().getSelectedText() == "last" );
	input->setText( "missing" );
	EXPECT_TRUE( input->hasClass( "error" ) );
	input->setText( "" );
	EXPECT_FALSE( input->hasClass( "error" ) );
	EXPECT_FALSE( lastRight->getDocument().hasSelection() );
	dispatcher->sendKeyDown( KEY_ESCAPE, SCANCODE_ESCAPE, 0, 0 );
	dispatcher->sendKeyDown( KEY_F, SCANCODE_F, 0, mod );
	scene->update( Seconds( 0.25f ) );
	scene->update( Seconds( 0.25f ) );
	EXPECT_TRUE( bar->isVisible() );
	EXPECT_TRUE( dispatcher->getFocusNode() == input );
	EXPECT_EQ( 0.f, bar->getPosition().y );
	dispatcher->sendKeyDown( KEY_ESCAPE, SCANCODE_ESCAPE, 0, 0 );
	scene->update( Seconds( 0.25f ) );
	scene->update( Seconds( 0.25f ) );
	EXPECT_FALSE( bar->isVisible() );

	eeDelete( viewer );
}

UTEST( UIDiffView, PreparedMultiFileDiffBuildsViewer ) {
	std::string patchText = R"patch(diff --git a/first.txt b/first.txt
--- a/first.txt
+++ b/first.txt
@@ -1 +1 @@
-old
+new
diff --git a/second.txt b/second.txt
--- a/second.txt
+++ b/second.txt
@@ -1 +1 @@
-before
+new second
)patch";

	std::shared_ptr<UIDiffView::PreparedMultiFileDiff> prepared;
	std::thread worker(
		[&prepared, &patchText] { prepared = UIDiffView::prepareMultiFileDiff( patchText ); } );
	worker.join();
	ASSERT_TRUE( prepared );
	UIApplication app(
		WindowSettings{ 800, 600, "eepp - unit tests" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	auto* viewer = UIDiffView::NewMultiFileDiffViewer( std::move( prepared ), "",
													   UIDiffView::ViewMode::SideBySide );
	ASSERT_TRUE( viewer );
	viewer->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	auto diffViews = viewer->findAllByType<UIDiffView>( UI_TYPE_DIFF_VIEW );
	ASSERT_EQ( size_t{ 2 }, diffViews.size() );
	EXPECT_TRUE( diffViews[0]->getFileName().toUtf8() == "first.txt" );
	EXPECT_TRUE( diffViews[1]->getFileName().toUtf8() == "second.txt" );
	EXPECT_EQ( UIDiffView::ViewMode::SideBySide, diffViews[0]->getViewMode() );

	auto* scene = app.getUI();
	scene->flushDirtyStyleAndLayout();
	auto* right = diffViews[0]->getRightEditor();
	right->setFocus();
	auto* dispatcher = scene->getEventDispatcher();
	const auto mod = KeyMod::getDefaultModifier();
	dispatcher->sendKeyDown( KEY_F, SCANCODE_F, 0, mod );
	scene->update( Time::Zero );
	scene->update( Seconds( 0.25f ) );
	scene->flushDirtyStyleAndLayout();
	auto* bar = viewer->querySelector<UIDocFindReplace>( "docfindreplace" );
	ASSERT_TRUE( bar && bar->isVisible() );
	EXPECT_FALSE( right->getFindReplace() );
	EXPECT_FALSE( viewer->getContainer()->isParentOf( bar ) );
	EXPECT_GE( viewer->getContainer()->getScreenPos().y,
			   bar->getScreenPos().y + bar->getPixelsSize().getHeight() );
	auto* input = bar->querySelector<UITextInput>( ".input-find" );
	ASSERT_TRUE( input );
	input->setText( "new" );
	EXPECT_TRUE( right->getDocument().getSelectedText() == "new" );
	dispatcher->sendKeyDown( KEY_G, SCANCODE_G, 0, mod );
	EXPECT_FALSE( right->getDocument().hasSelection() );
	EXPECT_TRUE( diffViews[1]->getRightEditor()->getDocument().getSelectedText() == "new" );
	UIDiffView::setMultiFileViewMode( viewer, UIDiffView::ViewMode::Unified );
	EXPECT_TRUE( diffViews[0]->getEditor()->getDocument().getSelectedText() == "new" );

	eeDelete( viewer );
}

UTEST( UIDiffView, PreparedMultiFileDiffHonorsCancellation ) {
	auto cancelled = std::make_shared<std::atomic_bool>( true );
	EXPECT_FALSE( UIDiffView::prepareMultiFileDiff( "diff --git a/a b/a\n", cancelled ) );
}

UTEST( UIDiffView, MultiFileViewerHandlesLargePatches ) {
	UIApplication app( WindowSettings{ 800, 600, "eepp - unit tests" } );
	app.getUI()->flushDirtyStyleAndLayout();
	constexpr size_t fileCount = 128;
	std::string patchText;
	patchText.reserve( fileCount * 160 );
	for ( size_t i = 0; i < fileCount; ++i ) {
		const std::string fileName( "file" + std::to_string( i ) + ".txt" );
		patchText += "diff --git a/" + fileName + " b/" + fileName + "\n--- a/" + fileName +
					 "\n+++ b/" + fileName + "\n@@ -1 +1 @@\n-old\n+new\n";
	}

	auto* viewer = UIMultiDiffView::New( patchText );
	EXPECT_EQ( fileCount, viewer->getDiffViews().size() );
	EXPECT_TRUE( viewer->findAllByType<UIImageViewer>( UI_TYPE_IMAGE_VIEWER ).empty() );
	EXPECT_FALSE( viewer->getUISceneNode()->isLoading() );

	eeDelete( viewer );
}

UTEST( UIDiffView, LoadFromFileImageDiffUsesImageViewers ) {
	UIApplication app( WindowSettings{ 800, 600, "eepp - unit tests" } );

	std::string oldImagePath( "/tmp/eepp-uidiffview-old.png" );
	std::string newImagePath( "/tmp/eepp-uidiffview-new.png" );
	Graphics::Image oldImage( 8, 8, 4, Color::Red );
	Graphics::Image newImage( 8, 8, 4, Color::Blue );
	ASSERT_TRUE( oldImage.saveToFile( oldImagePath, Graphics::Image::SaveType::PNG ) );
	ASSERT_TRUE( newImage.saveToFile( newImagePath, Graphics::Image::SaveType::PNG ) );

	UIDiffView* diffView = UIDiffView::New();
	diffView->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	diffView->setPixelsSize( 400, 200 );
	diffView->loadFromFile( oldImagePath, newImagePath );

	EXPECT_TRUE( diffView->isImageDiff() );
	EXPECT_TRUE( diffView->getLeftImageViewer()->isVisible() );
	EXPECT_TRUE( diffView->getRightImageViewer()->isVisible() );
	EXPECT_EQ( size_t{ 2 }, diffView->findAllByType<UIImageViewer>( UI_TYPE_IMAGE_VIEWER ).size() );
	EXPECT_FALSE( diffView->getEditor()->isVisible() );
	EXPECT_FALSE( diffView->getLeftEditor()->isVisible() );
	EXPECT_FALSE( diffView->getRightEditor()->isVisible() );
	EXPECT_TRUE( diffView->getFileName().toUtf8() == "eepp-uidiffview-new.png" );

	auto toggles = diffView->findAllByType<UISelectButton>( UI_TYPE_SELECTBUTTON );
	ASSERT_EQ( size_t{ 2 }, toggles.size() );
	auto* modeToggle = toggles[0];
	auto* completeToggle = toggles[1];
	modeToggle->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	modeToggle->setPixelsSize( 100, 24 );
	for ( auto mode : { UIDiffView::ViewMode::Unified, UIDiffView::ViewMode::SideBySide,
						UIDiffView::ViewMode::Unified } ) {
		app.getUI()->flushDirtyStyleAndLayout();
		const Vector2f clickPos = modeToggle->convertToWorldSpace( { 50, 12 } );
		auto* hit = diffView->overFind( clickPos );
		ASSERT_EQ( modeToggle, hit );
		app.getUI()->getEventDispatcher()->sendMouseClick( hit, clickPos.asInt(), EE_BUTTON_LMASK );
		EXPECT_EQ( mode, diffView->getViewMode() );
		EXPECT_EQ( mode != UIDiffView::ViewMode::Unified, modeToggle->isSelected() );
		EXPECT_EQ( completeToggle, diffView->getLastChild() );
		EXPECT_EQ( modeToggle, completeToggle->getPrevNode() );
		EXPECT_EQ( mode == UIDiffView::ViewMode::SideBySide,
				   diffView->getLeftImageViewer()->isVisible() );
		EXPECT_EQ( mode == UIDiffView::ViewMode::SideBySide,
				   diffView->getRightImageViewer()->isVisible() );
		const auto viewers = diffView->findAllByType<UIImageViewer>( UI_TYPE_IMAGE_VIEWER );
		ASSERT_EQ( size_t{ 3 }, viewers.size() );
		EXPECT_EQ( mode == UIDiffView::ViewMode::Unified, viewers[2]->isVisible() );
		EXPECT_TRUE( viewers[2]->hasImage() );
	}

	diffView->loadFromStrings( "old", "new" );
	completeToggle->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	completeToggle->setPixelsSize( 80, 24 );
	app.getUI()->flushDirtyStyleAndLayout();
	const Vector2f clickPos = completeToggle->convertToWorldSpace( { 40, 12 } );
	auto* hit = diffView->overFind( clickPos );
	ASSERT_EQ( completeToggle, hit );
	app.getUI()->getEventDispatcher()->sendMouseClick( hit, clickPos.asInt(), EE_BUTTON_LMASK );
	EXPECT_TRUE( diffView->isCompleteView() );
	EXPECT_FALSE( completeToggle->isSelected() );

	eeDelete( diffView );
	FileSystem::fileRemove( oldImagePath );
	FileSystem::fileRemove( newImagePath );
}

UTEST( UIDiffView, LoadFromPatchImageDiffUsesProvidedOldFile ) {
	UIApplication app( WindowSettings{ 800, 600, "eepp - unit tests" } );

	std::string oldImagePath( "/tmp/eepp-uidiffview-patch-old.png" );
	std::string newImagePath( "/tmp/eepp-uidiffview-patch-new.png" );
	Graphics::Image oldImage( 8, 8, 4, Color::Red );
	Graphics::Image newImage( 8, 8, 4, Color::Blue );
	ASSERT_TRUE( oldImage.saveToFile( oldImagePath, Graphics::Image::SaveType::PNG ) );
	ASSERT_TRUE( newImage.saveToFile( newImagePath, Graphics::Image::SaveType::PNG ) );

	std::string patchText = R"patch(diff --git a/assets/logo.png b/assets/logo.png
index 1234567..89abcde 100644
Binary files a/assets/logo.png and b/assets/logo.png differ
)patch";

	UIDiffView* diffView = UIDiffView::New();
	diffView->setPixelsSize( 400, 200 );
	diffView->loadFromPatch( patchText, newImagePath, oldImagePath );

	EXPECT_TRUE( diffView->isImageDiff() );
	EXPECT_EQ( UIDiffView::ViewMode::SideBySide, diffView->getViewMode() );
	EXPECT_TRUE( diffView->getLeftImageViewer()->isVisible() );
	EXPECT_TRUE( diffView->getRightImageViewer()->isVisible() );
	EXPECT_TRUE( diffView->getFileName().toUtf8() == "logo.png" );

	eeDelete( diffView );
	FileSystem::fileRemove( oldImagePath );
	FileSystem::fileRemove( newImagePath );
}

UTEST( UIDiffView, MultiFileImageRowsResizeAfterAsyncLoad ) {
	UIApplication app( WindowSettings{ 800, 600, "eepp - unit tests" } );
	auto* scene = app.getUI();
	scene->setThreadPool( ThreadPool::createShared( 2 ) );

	auto repoPath = FileSystem::createTempDirectory( "eepp-diff-preview-" );
	ASSERT_FALSE( repoPath.empty() );
	FileSystem::dirAddSlashAtEnd( repoPath );
	constexpr int expandedHeightDp = 500;
	// Keep the source taller than the cap and avoid rounding error when scaling it to fit.
	const int largeImageHeight =
		Math::nextPowOfTwo( Graphics::PixelDensity::dpToPxI( expandedHeightDp ) + 1 );
	ASSERT_TRUE( Graphics::Image( 128, largeImageHeight, 4, Color::Red )
					 .saveToFile( repoPath + "large.png", Graphics::Image::SaveType::PNG ) );
	ASSERT_TRUE( Graphics::Image( 32, 32, 4, Color::Blue )
					 .saveToFile( repoPath + "small.png", Graphics::Image::SaveType::PNG ) );

	const auto* patchText = R"patch(diff --git a/large.png b/large.png
new file mode 100644
Binary files /dev/null and b/large.png differ
diff --git a/small.png b/small.png
new file mode 100644
Binary files /dev/null and b/small.png differ
diff --git a/text.txt b/text.txt
--- a/text.txt
+++ b/text.txt
@@ -1 +1 @@
-before
+after
)patch";
	auto* viewer = UIMultiDiffView::New( patchText, repoPath, UIDiffView::ViewMode::Unified );
	viewer->setParent( scene->getRoot() );
	scene->flushDirtyStyleAndLayout();
	const auto& diffs = viewer->getDiffViews();
	ASSERT_EQ( size_t{ 3 }, diffs.size() );
	auto* large = diffs[0]->getRightImageViewer();
	auto* small = diffs[1]->getRightImageViewer();
	ASSERT_TRUE( large && small );

	const Float loadingHeight = std::ceil( Graphics::PixelDensity::dpToPx( 64 ) );
	const Float maxHeight =
		Graphics::PixelDensity::dpToPx( UIDiffView::DefaultImagePreviewMaxHeight );
	const Float imageGap = std::ceil( Graphics::PixelDensity::dpToPx( 8 ) );
	EXPECT_EQ( loadingHeight, diffs[0]->getPixelsSize().y );
	const auto imagesLoaded = [&] {
		return large->getImage()->getDrawable() && small->getImage()->getDrawable();
	};
	Clock clock;
	while ( !imagesLoaded() && clock.getElapsedTime() < Seconds( 5 ) ) {
		Scene::SceneManager::instance()->update( Seconds( 1.f / 60.f ) );
		Sys::sleep( Milliseconds( 1 ) );
	}
	scene->flushDirtyStyleAndLayout();

	EXPECT_TRUE( imagesLoaded() );
	EXPECT_EQ( maxHeight, diffs[0]->getPixelsSize().y );
	EXPECT_EQ( std::floor( maxHeight ), large->getImage()->getPixelsSize().y );
	EXPECT_EQ( std::ceil( maxHeight ) + imageGap, diffs[1]->getPixelsPosition().y );
	EXPECT_EQ( loadingHeight, diffs[1]->getPixelsSize().y );
	EXPECT_EQ( 32.f, small->getImage()->getPixelsSize().y );
	EXPECT_EQ( loadingHeight + imageGap,
			   diffs[2]->getPixelsPosition().y - diffs[1]->getPixelsPosition().y );

	for ( const auto height : { 240, expandedHeightDp } ) {
		diffs[0]->setMaxHeightEq( std::to_string( height ) + "dp" );
		scene->flushDirtyStyleAndLayout();
		const Float heightPx = Graphics::PixelDensity::dpToPx( height );
		EXPECT_EQ( heightPx, diffs[0]->getPixelsSize().y );
		EXPECT_EQ( std::floor( heightPx ), large->getImage()->getPixelsSize().y );
		EXPECT_EQ( std::ceil( heightPx ) + imageGap, diffs[1]->getPixelsPosition().y );
	}

	eeDelete( viewer );
	FileSystem::dirRemoveAll( repoPath );
}
