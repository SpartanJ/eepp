#include "toolpages.hpp"
#include "gallery.hpp"
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/tools/uiaudioplayer.hpp>
#include <eepp/ui/tools/uicolorpicker.hpp>
#include <eepp/ui/tools/uidiffview.hpp>
#include <eepp/ui/tools/uifontpickerdialog.hpp>
#include <eepp/ui/tools/uiimageviewer.hpp>
#include <eepp/ui/tools/uimergeview.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uiconsole.hpp>
#include <eepp/ui/uifiledialog.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/ui/uitextedit.hpp>

using namespace EE::UI::Tools;

namespace {

constexpr const char* CodeSample = R"cpp(#include <eepp/ee.hpp>

// A minimal eepp application.
EE_MAIN_FUNC int main( int, char** ) {
	UIApplication app( { 1024, 768, "eepp - Hello World" } );
	app.getUI()->loadLayoutFromString( R"xml(
		<vbox layout_width="match_parent" layout_height="match_parent">
			<TextView text="Hello, World!" />
			<PushButton id="button" text="Click me" />
		</vbox>
	)xml" );
	return app.run();
}
)cpp";

void showMessageBox( Gallery& gallery, UIMessageBox::Type type, const String& message ) {
	auto* box = UIMessageBox::New( type, message );
	box->setTitle( "Message box" );
	box->setCloseShortcut( KEY_ESCAPE );
	box->on( Event::OnConfirm, [box, &gallery]( const Event* ) {
		String result( "confirmed" );
		if ( box->getTextInput() )
			result += ": " + box->getTextInput()->getText();
		else if ( box->getTextEdit() )
			result += ": " + box->getTextEdit()->getText();
		gallery.log( "MessageBox " + result );
	} );
	box->on( Event::OnCancel,
			 [&gallery]( const Event* ) { gallery.log( "MessageBox cancelled" ); } );
	box->showWhenReady();
}

std::vector<GalleryPage> dialogPages() {
	return {
		{ "MessageBox", "Modal message boxes for confirmations and simple input.",
		  R"xml(
			<hbox class="demo-hrow">
				<PushButton id="ok" text="OK" />
				<PushButton id="ok_cancel" text="OK / Cancel" />
				<PushButton id="yes_no" text="Yes / No" />
				<PushButton id="input" text="Text input" />
				<PushButton id="text_edit" text="Multi-line input" />
			</hbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  const std::pair<const char*, UIMessageBox::Type> buttons[] = {
				  { "ok", UIMessageBox::OK },
				  { "ok_cancel", UIMessageBox::OK_CANCEL },
				  { "yes_no", UIMessageBox::YES_NO },
				  { "input", UIMessageBox::INPUT },
				  { "text_edit", UIMessageBox::TEXT_EDIT } };
			  for ( const auto& [id, type] : buttons ) {
				  preview->find( id )->onClick( [&gallery, type]( const MouseEvent* ) {
					  showMessageBox( gallery, type,
									  type == UIMessageBox::INPUT || type == UIMessageBox::TEXT_EDIT
										  ? "Type something:"
										  : "Do you want to continue?" );
				  } );
			  }
		  } },
		{ "FileDialog", "The eepp file browser, for opening files or picking folders.",
		  R"xml(
			<hbox class="demo-hrow">
				<PushButton id="open" text="Open file" icon="document-open" />
				<PushButton id="folder" text="Select folder" icon="folder-open" />
				<PushButton id="save" text="Save file" icon="document-save" />
			</hbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  const auto open = [&gallery]( Uint32 flags, const String& title ) {
				  auto* dialog =
					  UIFileDialog::New( UIFileDialog::DefaultFlags | flags, "*", "assets" );
				  dialog->setTitle( title );
				  dialog->setCloseShortcut( KEY_ESCAPE );
				  const auto report = [dialog, &gallery]( const Event* ) {
					  gallery.log( "FileDialog: " + String( dialog->getFullPath() ) );
				  };
				  dialog->on( Event::OpenFile, report );
				  dialog->on( Event::SaveFile, report );
				  dialog->center();
				  dialog->show();
			  };
			  preview->find( "open" )->onClick(
				  [open]( const MouseEvent* ) { open( 0, "Open file" ); } );
			  preview->find( "folder" )->onClick( [open]( const MouseEvent* ) {
				  open( UIFileDialog::AllowFolderSelect | UIFileDialog::ShowOnlyFolders,
						"Select folder" );
			  } );
			  preview->find( "save" )->onClick(
				  [open]( const MouseEvent* ) { open( UIFileDialog::SaveDialog, "Save file" ); } );
		  } },
		{ "ColorPicker", "Picks a color in HSV, RGB or hexadecimal.",
		  R"xml(
			<hbox class="demo-hrow">
				<PushButton id="pick" text="Pick a color" icon="color-picker" />
				<Widget id="swatch" layout_width="48dp" layout_height="24dp" background-color="#3daee9" border-width="1dp" border-color="#888" />
			</hbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* swatch = preview->find<UIWidget>( "swatch" );
			  preview->find( "pick" )->onClick( [swatch, &gallery]( const MouseEvent* event ) {
				  auto* picker =
					  UIColorPicker::NewModal( event->getNode(), [swatch, &gallery]( Color color ) {
						  swatch->setBackgroundColor( color );
						  gallery.log( "ColorPicker: " + color.toHexString() );
					  } );
				  picker->setColor( swatch->getBackgroundColor() );
			  } );
		  } },
		{ "FontPickerDialog", "Browses the installed fonts with a live preview.",
		  R"xml(
			<vbox layout_width="match_parent">
				<PushButton id="pick" class="demo-row" text="Pick a font" icon="font-size" />
				<TextView id="sample" text="The quick brown fox jumps over the lazy dog" font-size="18dp" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* sample = preview->find<UITextView>( "sample" );
			  preview->find( "pick" )->onClick( [sample, &gallery]( const MouseEvent* ) {
				  auto* dialog = UIFontPickerDialog::New();
				  dialog->setCloseShortcut( KEY_ESCAPE );
				  dialog->setOnFontPicked( [sample, &gallery]( const UIFontSelection& selection ) {
					  if ( selection.font.path.empty() )
						  return;
					  // One font per file: picking the same font again reuses the loaded one.
					  auto& scope = *gallery.getUI()->getResourceScope();
					  const std::string name( "gallery-font:" + selection.font.path );
					  FontPtr font = scope.findFont( name );
					  if ( !font ) {
						  auto loaded = FontTrueType::New( name, scope );
						  if ( !loaded->loadFromFile( selection.font.path ) )
							  return;
						  font = loaded;
					  }
					  sample->setFont( font.get() );
					  sample->setFontSize( PixelDensity::dpToPx( selection.size ) );
					  gallery.log( String::format( "FontPickerDialog: %s %u",
												   selection.font.family.c_str(),
												   selection.size ) );
				  } );
				  dialog->center();
				  dialog->show();
			  } );
		  } },
		{ "AudioPlayer", "Plays audio files with play, pause, seek and volume controls.",
		  R"xml(
			<AudioPlayer id="player" layout_width="match_parent" layout_height="64dp" />
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  preview->find<UIAudioPlayer>( "player" )
				  ->loadFromPath( "assets/sounds/music.ogg", false );
		  } },
	};
}

std::vector<GalleryPage> toolPages() {
	return {
		{ "CodeEditor", "A full code editor with syntax highlighting, minimap and find/replace.",
		  R"xml(
			<CodeEditor id="editor" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  auto* editor = preview->find<UICodeEditor>( "editor" );
			  editor->getDocument().setSyntaxDefinition(
				  SyntaxDefinitionManager::instance()->getByLanguageName( "C++" ) );
			  editor->getDocument().textInput( CodeSample );
			  editor->getDocument().moveToStartOfDoc();
			  editor->showMinimap( true );
		  } },
		{ "DocFindReplace",
		  "The find and replace bar used by CodeEditor. Press Ctrl+F in the editor or use the "
		  "button.",
		  R"xml(
			<vbox layout_width="match_parent" layout_height="match_parent">
				<PushButton id="find" class="demo-row" text="Find" icon="find-replace" />
				<CodeEditor id="editor" layout_width="match_parent" layout_height="0dp" layout_weight="1" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  auto* editor = preview->find<UICodeEditor>( "editor" );
			  editor->getDocument().setSyntaxDefinition(
				  SyntaxDefinitionManager::instance()->getByLanguageName( "C++" ) );
			  editor->getDocument().textInput( CodeSample );
			  editor->getDocument().moveToStartOfDoc();
			  preview->find( "find" )->onClick( [editor]( const MouseEvent* ) {
				  editor->setFocus();
				  editor->showFindReplace();
			  } );
		  } },
		{ "DiffView", "Compares two texts, side by side or unified.",
		  R"xml(
			<DiffView id="diff" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  preview->find<Tools::UIDiffView>( "diff" )->loadFromStrings(
				  "int main() {\n\tprintf( \"Hello\\n\" );\n\treturn 0;\n}\n",
				  "#include <cstdio>\n\nint main() {\n\tprintf( \"Hello, World!\\n\" );\n\treturn "
				  "0;\n}\n",
				  "hello.cpp" );
		  } },
		{ "MergeView", "Resolves merge conflicts, choosing each side or both.",
		  R"xml(
			<MergeView id="merge" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  auto result = std::make_shared<Doc::TextDocument>();
			  result->setSyntaxDefinition(
				  SyntaxDefinitionManager::instance()->getByLanguageName( "C++" ) );
			  result->textInput( "int main() {\n"
								 "<<<<<<< ours\n"
								 "\tprintf( \"Hello\\n\" );\n"
								 "=======\n"
								 "\tputs( \"Hello, World!\" );\n"
								 ">>>>>>> theirs\n"
								 "\treturn 0;\n"
								 "}\n" );
			  result->resetUndoRedo();
			  Tools::MergeInput input;
			  input.resultDocument = std::move( result );
			  input.path = "hello.cpp";
			  input.stage2.text = "int main() {\n\tprintf( \"Hello\\n\" );\n\treturn 0;\n}\n";
			  input.stage2.label = "Ours";
			  input.stage2.present = true;
			  input.stage3.text = "int main() {\n\tputs( \"Hello, World!\" );\n\treturn 0;\n}\n";
			  input.stage3.label = "Theirs";
			  input.stage3.present = true;
			  preview->find<Tools::UIMergeView>( "merge" )->load( std::move( input ) );
		  } },
		{ "ImageViewer", "Views an image with zoom and pan. Use the mouse wheel to zoom.",
		  R"xml(
			<ImageViewer id="viewer" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  preview->find<Tools::UIImageViewer>( "viewer" )
				  ->loadImageAsync( "assets/sprites/7.png" );
		  } },
		{ "TextureViewer",
		  "Lists every texture loaded by the application. Click one to view it.",
		  R"xml(
			<TextureViewer layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  {} },
		{ "Console", "An in-application command console with history. Type help.",
		  R"xml(
			<Console id="console" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* console = preview->find<UIConsole>( "console" );
			  console->addCommand( "hello", [console, &gallery]( const auto& ) {
				  console->pushText( "Hello from the widget gallery!" );
				  gallery.log( "Console command: hello" );
			  } );
			  console->pushText( "Type 'help' for the available commands, or 'hello'." );
		  } },
		{ "WidgetInspector",
		  "Inspects the live widget tree, its geometry and computed CSS. F11 also opens it.",
		  R"xml(
			<PushButton id="inspect" text="Open widget inspector" icon="node-tree" />
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  preview->find( "inspect" )->onClick( [&gallery]( const MouseEvent* ) {
				  UIWidgetInspector::create( gallery.getUI() );
			  } );
		  } },
	};
}

} // namespace

void ToolPages::add( Gallery& gallery ) {
	gallery.addCategory( "Dialogs", dialogPages() );
	gallery.addCategory( "Tools", toolPages() );
}
