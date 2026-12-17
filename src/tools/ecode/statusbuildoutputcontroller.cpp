#include "statusbuildoutputcontroller.hpp"
#include "appconfig.hpp"
#include "builddiagnosticlines.hpp"
#include "notificationcenter.hpp"
#include "plugins/plugincontextprovider.hpp"
#include "projectdirectorytree.hpp"
#include <eepp/system/filesystem.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/tools/uidocfindreplace.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uilayoutcommandexecuter.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>

namespace ecode {

using namespace EE::System;

class StatusBuildOutputController::BuildDiagnostics : public UICodeEditorPlugin {
  public:
	BuildDiagnostics( BuildErrorDisplay mode, UISceneNode* scene ) :
		mMode( mode ), mLifetime( this, scene ) {}

	~BuildDiagnostics() override {
		mLifetime.invalidate();
		mBuilding = false;
		mFiles.clear();
		while ( !mEditors.empty() )
			mEditors.begin()->first->unregisterPlugin( this );
	}

	std::string getId() override { return "build-diagnostics"; }

	std::string getTitle() override { return "Build Diagnostics"; }

	std::string getDescription() override { return "Display compiler errors"; }

	bool isReady() const override { return true; }

	void onRegister( UICodeEditor* editor ) override {
		auto& entry = mEditors[editor];
		entry.changed = editor->on( Event::OnDocumentChanged,
									[this, editor]( const Event* ) { bind( editor ); } );
		entry.loaded = editor->on( Event::OnDocumentLoaded, [this, editor]( const Event* ) {
			if ( mBuilding || !mFiles.empty() ) {
				// Loading can notify the editor while the document is iterating its clients.
				mLifetime.weakHandle().run( [editor]( BuildDiagnostics* self ) {
					if ( self->mEditors.find( editor ) != self->mEditors.end() )
						self->bind( editor );
				} );
			}
		} );
		bind( editor );
	}

	void onUnregister( UICodeEditor* editor ) override {
		auto it = mEditors.find( editor );
		if ( it == mEditors.end() )
			return;
		editor->removeEventListener( it->second.changed );
		editor->removeEventListener( it->second.loaded );
		unbind( it->second );
		mEditors.erase( it );
		editor->invalidateDraw();
	}

	void setMode( BuildErrorDisplay mode ) {
		mMode = mode;
		invalidateEditors();
	}

	void setSelectedIssue( bool selectedOnly, const StatusMessage* issue ) {
		if ( !selectedOnly && !mSelectedOnly )
			return;
		mSelectedOnly = selectedOnly;
		mSelectedPath.clear();
		mSelectedBuildLine = -1;
		mSelectedMessage.clear();
		if ( selectedOnly && issue && issue->type == ProjectOutputParserTypes::Error &&
			 issue->line > 0 && !issue->file.empty() &&
			 !FileSystem::isRelativePath( issue->file ) ) {
			mSelectedPath = normalize( issue->file );
			mSelectedBuildLine = issue->line - 1;
			mSelectedMessage = issue->message.empty() ? issue->output : issue->message;
		}
		invalidateEditors();
	}

	void invalidateEditors() const {
		for ( const auto& [editor, binding] : mEditors )
			editor->invalidateDraw();
	}

	void clear() {
		mFiles.clear();
		mBuilding = false;
		pruneUnusedClients();
		invalidateEditors();
	}

	void start() {
		mFiles.clear();
		mBuilding = true;
		for ( const auto& [editor, binding] : mEditors )
			bind( editor );
	}

	void finish( const std::vector<StatusMessage>& messages ) {
		if ( !mBuilding )
			return;
		mBuilding = false;
		for ( const auto& message : messages ) {
			if ( message.type == ProjectOutputParserTypes::Error && message.line > 0 &&
				 !message.file.empty() && !FileSystem::isRelativePath( message.file ) ) {
				auto& file = mFiles[normalize( message.file )];
				file.add( message.line - 1,
						  message.message.empty() ? message.output : message.message );
			}
		}
		for ( auto& [path, file] : mFiles )
			file.finish();
		std::erase_if( mFiles, []( const auto& file ) { return file.second.lines().empty(); } );
		pruneUnusedClients();
		invalidateEditors();
	}

	const String* inlineMessage( UICodeEditor* editor, Int64 line ) const {
		if ( mMode != BuildErrorDisplay::InlineMessage )
			return nullptr;
		const auto* lines = findLines( editor );
		if ( !lines )
			return nullptr;
		auto match = lines->find( line );
		if ( match == lines->end() || !shows( match->second ) )
			return nullptr;
		const auto& message = mSelectedOnly ? mSelectedMessage : match->second.message;
		return !message.empty() &&
					   inlineBounds( editor, line ).getWidth() >= PixelDensity::dpToPx( 24.f )
				   ? &message
				   : nullptr;
	}

	void drawLineNumbersAfter( UICodeEditor* editor, const DocumentLineRange& lines,
							   const Vector2f& scroll, const Vector2f& screenStart,
							   const Float& height, const Float& numberWidth, const int&,
							   const Float& ) override {
		if ( mMode != BuildErrorDisplay::LineMarker || !editor->getShowLineNumber() )
			return;
		const auto* diagnostics = findLines( editor );
		if ( !diagnostics )
			return;
		auto& view = editor->getDocumentView();
		Primitives p;
		p.setColor( errorColor( editor ).blendAlpha( editor->getAlpha() ) );
		const Float padding = editor->getLineNumberPaddingRight();
		const Float width = std::min( PixelDensity::dpToPx( 2.f ), padding );
		if ( width < 1.f )
			return;
		const Float x = eefloor( screenStart.x + numberWidth - width );
		const Float markHeight = std::max( 1.f, eefloor( height * 0.55f ) );
		for ( auto it = diagnostics->lower_bound( lines.first );
			  it != diagnostics->end() && it->first <= lines.second; ++it ) {
			if ( !shows( it->second ) || !view.isLineVisible( it->first ) )
				continue;
			const Float y = scroll.y + view.getLineYOffset( it->first, height );
			p.drawRectangle( Rectf( { x, std::round( y + ( height - markHeight ) * 0.5f ) },
									{ eefloor( width ), markHeight } ) );
		}
	}

	void drawAfterLineText( UICodeEditor* editor, const Int64& line, Vector2f, const Float&,
							const Float& ) override {
		const auto* message = inlineMessage( editor, line );
		if ( !message || message->empty() )
			return;

		Text text( "", editor->getFont(), editor->getFontSize() );
		text.setStyleConfig( editor->getFontStyleConfig() );
		text.setTabWidth( editor->getTabWidth() );
		editor->drawInlineAnnotation( text, message->view(), inlineBounds( editor, line ),
									  errorColor( editor ) );
	}

  private:
	struct Binding {
		TextDocument* doc{ nullptr };
		Uint32 changed{ 0 };
		Uint32 loaded{ 0 };
	};

	class Client : public TextDocument::Client {
	  public:
		Client( BuildDiagnostics& owner, const std::shared_ptr<TextDocument>& doc ) :
			doc( doc ), owner( owner ) {
			doc->registerClient( this );
		}

		~Client() override {
			if ( auto document = doc.lock() )
				document->unregisterClient( this );
		}

		void onDocumentTextChanged( const DocumentContentChange& change ) override {
			const auto& first = change.range.start();
			const auto& last = change.range.end();
			const Int64 added = std::count( change.text.begin(), change.text.end(), '\n' );
			const bool preservesLast =
				change.text.empty()
					? first.line() < last.line() && first.column() == 0 && last.column() == 0
					: first.column() == 0 && change.text.back() == '\n';
			owner.documentChanged( doc, BuildDiagnosticLines::Edit{ first.line(), last.line(),
																	added, preservesLast } );
		}
		void onDocumentReset( TextDocument* document ) override {
			if ( !document->isLoading() )
				owner.documentChanged( doc, std::nullopt );
		}
		void onDocumentReloaded( TextDocument* ) override {
			owner.documentChanged( doc, std::nullopt );
		}
		void onDocumentDirtyOnFileSystem( TextDocument* ) override {
			owner.documentChanged( doc, std::nullopt );
		}
		void onDocumentMoved( TextDocument* ) override {
			owner.documentChanged( doc, std::nullopt );
		}

		void onDocumentUndoRedo( const TextDocument::UndoRedo& ) override {}

		void onDocumentCursorChange( const TextPosition& ) override {}

		void onDocumentSelectionChange( const TextRange& ) override {}

		void onDocumentLineCountChange( const size_t&, const size_t& ) override {}

		void onDocumentLineChanged( const Int64& ) override {}

		void onDocumentSaved( TextDocument* ) override { owner.documentSaved( doc ); }

		void onDocumentClosed( TextDocument* ) override {}

		Type getTextDocumentClientType() override { return Auxiliary; }

		std::weak_ptr<TextDocument> doc;
		std::string path;
		size_t views{ 0 };

	  private:
		BuildDiagnostics& owner;
	};

	BuildErrorDisplay mMode;
	MainThreadLifetime<BuildDiagnostics> mLifetime;
	UnorderedMap<UICodeEditor*, Binding> mEditors;
	UnorderedMap<TextDocument*, std::unique_ptr<Client>> mDocuments;
	UnorderedMap<std::string, BuildDiagnosticLines> mFiles;
	bool mBuilding{ false };
	bool mSelectedOnly{ false };
	std::string mSelectedPath;
	Int64 mSelectedBuildLine{ -1 };
	String mSelectedMessage;

	bool shows( const BuildDiagnosticLines::Diagnostic& diagnostic ) const {
		return !mSelectedOnly || diagnostic.buildLine == mSelectedBuildLine;
	}

	static std::string normalize( const std::string& path ) {
		auto canonical = FileSystem::getRealPath( path, true );
		return canonical.empty() ? path : canonical;
	}

	static Rectf inlineBounds( UICodeEditor* editor, Int64 line ) {
		const auto end =
			editor->getScreenPosition( editor->getDocument().endOfLine( { line, 0 } ) );
		const Float left = editor->getScreenScroll().x + editor->getScroll().x;
		const Float start = std::max( left, end.Left + PixelDensity::dpToPx( 24.f ) );
		return { { start, end.Top },
				 { std::max( 0.f, left + editor->getViewportWidth() - start ), end.getHeight() } };
	}

	static Color errorColor( UICodeEditor* editor ) {
		return editor->getColorScheme().getEditorSyntaxStyle( String::hash( "error" ) ).color;
	}

	const BuildDiagnosticLines::Lines* findLines( UICodeEditor* editor ) const {
		if ( mFiles.empty() )
			return nullptr;
		auto binding = mEditors.find( editor );
		if ( binding == mEditors.end() || !binding->second.doc )
			return nullptr;
		auto client = mDocuments.find( binding->second.doc );
		if ( client == mDocuments.end() ||
			 ( mSelectedOnly && client->second->path != mSelectedPath ) )
			return nullptr;
		auto file = mFiles.find( client->second->path );
		return file == mFiles.end() ? nullptr : &file->second.lines();
	}

	void unbind( Binding& binding ) {
		if ( binding.doc ) {
			auto it = mDocuments.find( binding.doc );
			if ( --it->second->views == 0 ) {
				if ( auto doc = it->second->doc.lock(); doc && doc->isDirty() ) {
					const auto& path = it->second->path;
					if ( !path.empty() && ( mBuilding || mFiles.find( path ) != mFiles.end() ) )
						mFiles[path].invalidate();
				}
				mDocuments.erase( it );
			}
		}
		binding.doc = nullptr;
	}

	void pruneUnusedClients() {
		if ( mBuilding )
			return;
		for ( auto& [editor, binding] : mEditors ) {
			if ( binding.doc && !hasDiagnostics( mDocuments.at( binding.doc )->path ) )
				unbind( binding );
		}
	}

	bool hasDiagnostics( const std::string& path ) const {
		auto file = mFiles.find( path );
		return file != mFiles.end() && !file->second.lines().empty();
	}

	void bind( UICodeEditor* editor ) {
		auto document = editor->getDocumentRef();
		auto& binding = mEditors.at( editor );
		if ( binding.doc != document.get() )
			unbind( binding );
		if ( !document || ( !mBuilding && mFiles.empty() && !binding.doc ) )
			return;
		auto path = document->hasFilepath() ? normalize( document->getFilePath() ) : "";
		if ( !mBuilding && !hasDiagnostics( path ) ) {
			unbind( binding );
			return;
		}
		if ( !binding.doc ) {
			auto& client = mDocuments[document.get()];
			if ( !client )
				client = std::make_unique<Client>( *this, document );
			++client->views;
			binding.doc = document.get();
		}
		// Compiler positions refer to the file on disk.
		if ( mBuilding && !path.empty() && document->isDirty() &&
			 mFiles.find( path ) == mFiles.end() )
			mFiles[path].invalidate();
		mDocuments.at( document.get() )->path = std::move( path );
		editor->invalidateDraw();
	}

	void documentSaved( const std::weak_ptr<TextDocument>& weakDoc ) {
		if ( !Engine::isMainThread() ) {
			mLifetime.weakHandle().run(
				[weakDoc]( BuildDiagnostics* self ) { self->documentSaved( weakDoc ); } );
			return;
		}
		auto doc = weakDoc.lock();
		if ( !doc )
			return;
		auto it = mDocuments.find( doc.get() );
		if ( it != mDocuments.end() && it->second->path != normalize( doc->getFilePath() ) )
			documentChanged( weakDoc, std::nullopt );
	}

	void documentChanged( const std::weak_ptr<TextDocument>& weakDoc,
						  std::optional<BuildDiagnosticLines::Edit> edit ) {
		if ( !Engine::isMainThread() ) {
			mLifetime.weakHandle().run( [weakDoc, edit]( BuildDiagnostics* self ) {
				self->documentChanged( weakDoc, edit );
			} );
			return;
		}
		auto doc = weakDoc.lock();
		if ( !doc )
			return;
		auto it = mDocuments.find( doc.get() );
		if ( it == mDocuments.end() )
			return;
		const auto& path = it->second->path;
		auto file = mFiles.find( path );
		if ( !path.empty() && ( file != mFiles.end() || mBuilding ) ) {
			auto& state = file != mFiles.end() ? file->second : mFiles[path];
			if ( edit )
				state.apply( *edit, mBuilding );
			else
				state.invalidate();
			if ( !mBuilding ) {
				if ( state.lines().empty() ) {
					mFiles.erase( file );
					// Defer unregistration until the document finishes dispatching this event.
					mLifetime.weakHandle().run(
						[]( BuildDiagnostics* self ) { self->pruneUnusedClients(); } );
				}
				invalidateEditors();
			}
		}
		if ( !edit ) {
			const auto newPath = doc->hasFilepath() ? normalize( doc->getFilePath() ) : "";
			if ( mBuilding && !newPath.empty() && newPath != path )
				mFiles[newPath].invalidate();
			it->second->path = newPath;
		}
	}
};

StatusBuildOutputController::StatusBuildOutputController( UISplitter* mainSplitter,
														  UISceneNode* uiSceneNode,
														  PluginContextProvider* pluginContext ) :
	StatusBarElement( mainSplitter, uiSceneNode, pluginContext ), mLifetime( this, uiSceneNode ) {
	updateErrorDisplay();
}

StatusBuildOutputController::~StatusBuildOutputController() {
	mLifetime.invalidate();
}

void StatusBuildOutputController::registerEditor( UICodeEditor* editor ) {
	if ( mDiagnostics )
		editor->registerPlugin( mDiagnostics.get() );
}

void StatusBuildOutputController::updateErrorDisplay() {
	const auto mode = mContext->getConfig().build.errorDisplay;
	if ( mode == BuildErrorDisplay::Off ) {
		mDiagnostics.reset();
	} else if ( mDiagnostics ) {
		mDiagnostics->setMode( mode );
	} else {
		mDiagnostics = std::make_unique<BuildDiagnostics>( mode, mContext->getUISceneNode() );
		mContext->getSplitter()->forEachEditor(
			[this]( UICodeEditor* editor ) { registerEditor( editor ); } );
	}
	updateSelectedDiagnostic();
}

void StatusBuildOutputController::updateSelectedDiagnostic() {
	if ( !mDiagnostics )
		return;
	const bool selectedOnly = mContext->getConfig().build.showSelectedErrorOnly;
	const StatusMessage* issue = nullptr;
	if ( selectedOnly && mIssuesFromBuild && mTableIssues &&
		 !mTableIssues->getSelection().isEmpty() ) {
		const auto row = mTableIssues->getSelection().first().row();
		if ( row >= 0 && static_cast<size_t>( row ) < mStatusResults.size() )
			issue = &mStatusResults[row];
	}
	mDiagnostics->setSelectedIssue( selectedOnly, issue );
}

void StatusBuildOutputController::cancelBuildDiagnostics() {
	mBuildCancelled = true;
	if ( mDiagnostics )
		mDiagnostics->clear();
}

void StatusBuildOutputController::clearBuildDiagnostics() {
	++mBuildGeneration;
	mIssuesFromBuild = false;
	updateSelectedDiagnostic();
	if ( mDiagnostics )
		mDiagnostics->clear();
	if ( mBuildButton && mStopButton ) {
		mBuildButton->setEnabled( true );
		mStopButton->setEnabled( false );
	}
}

bool StatusBuildOutputController::hasInlineDiagnostic( UICodeEditor* editor, Int64 line ) const {
	return mDiagnostics && mDiagnostics->inlineMessage( editor, line ) != nullptr;
}

static std::string getProjectOutputParserTypeToString( const ProjectOutputParserTypes& type ) {
	switch ( type ) {
		case ProjectOutputParserTypes::Error:
			return "error";
		case ProjectOutputParserTypes::Warning:
			return "warning";
		case ProjectOutputParserTypes::Notice:
			return "notice";
	}
	return "notice";
}

UIPushButton* StatusBuildOutputController::getBuildButton() {
	if ( mContext->getSidePanel() ) {
		UIWidget* tab = mContext->getSidePanel()->find<UIWidget>( "build_tab_view" );
		if ( tab )
			return tab->find<UIPushButton>( "build_button" );
	}
	return nullptr;
}

UIPushButton* StatusBuildOutputController::getBuildAndRunButton() {
	if ( mContext->getSidePanel() ) {
		UIWidget* tab = mContext->getSidePanel()->find<UIWidget>( "build_tab_view" );
		if ( tab )
			return tab->find<UIPushButton>( "build_and_run_button" );
	}
	return nullptr;
}

UIPushButton* StatusBuildOutputController::getCleanButton() {
	if ( mContext->getSidePanel() ) {
		UIWidget* tab = mContext->getSidePanel()->find<UIWidget>( "build_tab_view" );
		if ( tab )
			return tab->find<UIPushButton>( "clean_button" );
	}
	return nullptr;
}

std::optional<StatusMessage>
StatusBuildOutputController::parseStatusResult( const std::vector<PatternHolder>& patterns,
												const std::string& text,
												const std::string& workingDir ) {
	PatternMatcher::Range matches[12];
	for ( const auto& pattern : patterns ) {
		if ( pattern.pattern.matches( text, matches ) ) {
			StatusMessage status;
			status.type = pattern.config.type;

			for ( int i = 0; i < (int)pattern.pattern.getNumMatches(); ++i ) {
				if ( !matches[i].isValid() )
					break;

				if ( i == 0 ) {
					status.output = text;
					continue;
				}

				std::string subtxt =
					text.substr( matches[i].start, matches[i].end - matches[i].start );
				if ( pattern.config.patternOrder.message == i ) {
					auto nl = subtxt.find_first_of( '\n' );
					if ( nl == std::string::npos ) {
						status.message = std::move( subtxt );
					} else {
						status.message = subtxt.substr( 0, nl );
					}
				} else if ( pattern.config.patternOrder.file == i ) {
					bool isRelativePath = FileSystem::isRelativePath( subtxt );
					status.file = !subtxt.empty() && isRelativePath
									  ? FileSystem::getRealPath( workingDir + subtxt )
									  : FileSystem::getRealPath( subtxt );
					if ( isRelativePath ) {
						FileInfo file( status.file );
						if ( !file.exists() || !file.isRegularFile() )
							status.file = subtxt;
					}
					status.fileName = FileSystem::fileNameFromPath( status.file );
				} else if ( pattern.config.patternOrder.line == i ) {
					int l;
					if ( String::fromString( l, subtxt ) )
						status.line = l;
				} else if ( pattern.config.patternOrder.col == i ) {
					int c;
					if ( String::fromString( c, subtxt ) )
						status.col = c;
				}
			}

			return status;
		}
	}
	return std::nullopt;
}

void StatusBuildOutputController::appendStatusResults( std::vector<StatusMessage> messages ) {
	if ( messages.empty() )
		return;
	mStatusResults.insert( mStatusResults.end(), std::make_move_iterator( messages.begin() ),
						   std::make_move_iterator( messages.end() ) );
	if ( mTableIssues->getModel() )
		mTableIssues->getModel()->invalidate();
}

static void safeInsertBuffer( TextDocument& doc, const std::string& buffer ) {
	doc.insert( 0, doc.endOfDoc(), buffer );
}

static std::string_view removeRelativeSubPaths( std::string_view path ) {
	for ( auto pos = path.find_first_of( "/\\" ); pos != std::string_view::npos;
		  pos = path.find_first_of( "/\\" ) ) {
		const auto component = path.substr( 0, pos );
		if ( component != "." && component != ".." )
			break;
		path.remove_prefix( pos + 1 );
	}
	return path;
}

void StatusBuildOutputController::runBuild( const std::string& buildName,
											const std::string& buildType,
											const ProjectBuildOutputParser& outputParser,
											bool isClean,
											std::function<void( int exitStatus )> doneFn ) {
	if ( nullptr == mContext->getProjectBuildManager() )
		return;

	auto pbm = mContext->getProjectBuildManager();

	show();
	showBuildOutput();

	mIssuesFromBuild = false;
	mStatusResults.clear();
	if ( mTableIssues ) {
		mTableIssues->getSelection().clear();
		if ( mTableIssues->getModel() )
			mTableIssues->getModel()->invalidate();
	}
	mIssuesFromBuild = !isClean;
	updateSelectedDiagnostic();
	mBuildOutput->getDocument().reset();
	mBuildOutput->invalidateLongestLineWidth();
	mBuildOutput->setScrollY( mBuildOutput->getMaxScroll().y );

	std::vector<SyntaxPattern> patterns;

	struct ParseState {
		std::vector<PatternHolder> patterns;
		std::string line;
		std::string workingDir;
		const ProjectBuildCommand* command{ nullptr };

		std::optional<StatusMessage> parseLine() const {
			return parseStatusResult( patterns, line, workingDir );
		}
	};
	auto parserState = std::make_shared<ParseState>();
	const auto generation = ++mBuildGeneration;
	mBuildCancelled = false;

	auto configs = { outputParser.getPresetConfig(), outputParser.getConfig() };
	for ( const auto& config : configs ) {
		for ( const auto& parser : config ) {
			parserState->patterns.push_back( { LuaPatternStorage( parser.pattern ), parser } );

			SyntaxPattern ptn( { parser.pattern },
							   getProjectOutputParserTypeToString( parser.type ) );

			patterns.emplace_back( std::move( ptn ) );
		}
	}
	if ( !isClean && mDiagnostics ) {
		if ( parserState->patterns.empty() )
			mDiagnostics->clear();
		else
			mDiagnostics->start();
	}

	patterns.emplace_back( SyntaxPattern(
		{ "%d%d%d%d%-%d%d%-%d%d%s%d%d%:%d%d%:%d%d%:.*[Ee][Rr][Rr][Oo][Rr].*[^\n]+" }, "error" ) );
	patterns.emplace_back( SyntaxPattern(
		{ "%d%d%d%d%-%d%d%-%d%d%s%d%d%:%d%d%:%d%d%:.*[Ww][Aa][Rr][Nn][Ii][Nn][Gg].*[^\n]+" },
		"warning" ) );
	patterns.emplace_back(
		SyntaxPattern( { "%d%d%d%d%-%d%d%-%d%d%s%d%d%:%d%d%:%d%d%:[^\n]+" }, "notice" ) );

	auto syntaxDef = std::make_shared<SyntaxDefinition>( "custom_build", std::vector<std::string>{},
														 std::move( patterns ) );

	mBuildOutput->getDocument().setSyntaxDefinition( syntaxDef );
	mBuildOutput->getVScrollBar()->setValue( 1.f );
	mBuildOutput->getDocument().getHighlighter()->setMaxTokenizationLength( 2048 );
	mBuildOutput->setLineWrapMode( LineWrapMode::Word );

	mScrollLocked = true;

	UIPushButton* buildButton = getBuildButton();
	UIPushButton* buildAndRunButton = getBuildAndRunButton();
	UIPushButton* cleanButton = getCleanButton();

	bool enableBuildButton = false;
	bool enableCleanButton = false;

	if ( isClean && buildButton && buildButton->isEnabled() ) {
		buildButton->setEnabled( false );
		enableBuildButton = true;
	}

	if ( !isClean && cleanButton && cleanButton->isEnabled() ) {
		cleanButton->setEnabled( false );
		enableCleanButton = true;
	}

	if ( isClean ) {
		if ( cleanButton )
			cleanButton->setText( mContext->i18n( "cancel_clean", "Cancel Clean" ) );
	} else {
		if ( buildButton )
			buildButton->setText( mContext->i18n( "cancel_build", "Cancel Build" ) );
	}

	buildAndRunButton->setEnabled( false );

	mBuildButton->setEnabled( false );

	mStopButton->setEnabled( true );

	const auto updateBuildButton = [this, isClean, enableBuildButton, enableCleanButton]() {
		UIPushButton* buildButton = getBuildButton();
		UIPushButton* buildAndRunButton = getBuildAndRunButton();
		UIPushButton* cleanButton = getCleanButton();

		if ( !isClean && buildButton ) {
			buildButton->runOnMainThread( [this, buildButton] {
				buildButton->setText( mContext->i18n( "build", "Build" ) );
			} );
		}

		if ( isClean && cleanButton ) {
			cleanButton->runOnMainThread( [this, cleanButton] {
				cleanButton->setText( mContext->i18n( "clean", "Clean" ) );
			} );
		}

		if ( enableBuildButton && buildButton )
			buildButton->ensureMainThread( [buildButton] { buildButton->setEnabled( true ); } );

		if ( enableCleanButton && cleanButton )
			cleanButton->ensureMainThread( [cleanButton] { cleanButton->setEnabled( true ); } );

		if ( buildAndRunButton ) {
			buildAndRunButton->ensureMainThread(
				[buildAndRunButton] { buildAndRunButton->setEnabled( true ); } );
		}

		mBuildButton->ensureMainThread( [this] {
			mBuildButton->setEnabled( true );
			mStopButton->setEnabled( false );
		} );
	};

	auto res = pbm->build(
		buildName,
		[this]( const auto& key, const auto& def ) { return mContext->i18n( key, def ); },
		buildType,
		[weak = mLifetime.weakHandle(), parserState, generation]( auto, std::string buffer,
																  const ProjectBuildCommand* cmd ) {
			std::vector<StatusMessage> messages;
			if ( cmd ) {
				if ( parserState->command != cmd ) {
					if ( !parserState->line.empty() ) {
						if ( auto status = parserState->parseLine() )
							messages.emplace_back( std::move( *status ) );
						parserState->line.clear();
					}
					parserState->command = cmd;
					parserState->workingDir = cmd->workingDir;
				}
				size_t start = 0;
				for ( size_t nl = buffer.find( '\n' ); nl != std::string::npos;
					  nl = buffer.find( '\n', start ) ) {
					parserState->line.append( buffer, start, nl - start );
					if ( auto status = parserState->parseLine() )
						messages.emplace_back( std::move( *status ) );
					parserState->line.clear();
					start = nl + 1;
				}
				parserState->line.append( buffer, start, std::string::npos );
			}
			weak.run( [generation, buffer = std::move( buffer ), messages = std::move( messages )](
						  StatusBuildOutputController* self ) mutable {
				if ( self->mBuildGeneration != generation )
					return;
				safeInsertBuffer( self->mBuildOutput->getDocument(), buffer );
				if ( self->mScrollLocked )
					self->mBuildOutput->setScrollY( self->mBuildOutput->getMaxScroll().y );
				self->appendStatusResults( std::move( messages ) );
			} );
		},
		[weak = mLifetime.weakHandle(), parserState, generation, updateBuildButton, isClean,
		 doneFn]( auto exitCode, const ProjectBuildCommand* ) {
			std::vector<StatusMessage> tail;
			if ( !parserState->line.empty() ) {
				if ( auto status = parserState->parseLine() )
					tail.emplace_back( std::move( *status ) );
			}
			weak.run( [generation, updateBuildButton, isClean, doneFn, exitCode,
					   tail = std::move( tail )]( StatusBuildOutputController* self ) mutable {
				if ( self->mBuildGeneration != generation )
					return;
				self->appendStatusResults( std::move( tail ) );
				const bool failed = exitCode != EXIT_SUCCESS;
				const String result =
					isClean
						? ( failed
								? self->mContext->i18n( "clean_failed", "Clean run with errors\n" )
								: self->mContext->i18n( "clean_successful",
														"Clean run successfully\n" ) )
						: ( failed
								? self->mContext->i18n( "build_failed", "Build run with errors\n" )
								: self->mContext->i18n( "build_successful",
														"Build run successfully\n" ) );
				safeInsertBuffer( self->mBuildOutput->getDocument(),
								  Sys::getDateTimeStr() + ": " + result );
				if ( self->mScrollLocked )
					self->mBuildOutput->setScrollY( self->mBuildOutput->getMaxScroll().y );
				if ( !isClean && !self->mBuildCancelled ) {
					if ( self->mDiagnostics )
						self->mDiagnostics->finish( self->mStatusResults );
					if ( failed && self->mContext->getConfig().build.openIssuesOnFailure &&
						 self->mContainer->isVisible() && self->mBuildOutput->isVisible() &&
						 std::any_of( self->mStatusResults.begin(), self->mStatusResults.end(),
									  []( const StatusMessage& message ) {
										  return message.type == ProjectOutputParserTypes::Error;
									  } ) ) {
						// Switch tabs without stealing focus from the editor.
						self->showIssues( self->mContainer->hasFocusWithin() );
					}
				}
				updateBuildButton();
				if ( !self->mContext->getWindow()->hasFocus() )
					self->mContext->getWindow()->flash( WindowFlashOperation::UntilFocused );
			} );
			if ( doneFn )
				doneFn( exitCode );
		},
		isClean );

	if ( !res.isValid() ) {
		if ( !isClean && mDiagnostics )
			mDiagnostics->finish( {} );
		mContext->getNotificationCenter()->addNotification( res.errorMsg );
		updateBuildButton();
		if ( doneFn )
			doneFn( EXIT_FAILURE );
	}
}

UIWidget* StatusBuildOutputController::getWidget() {
	return mContainer;
}

UIWidget* StatusBuildOutputController::createWidget() {
	if ( nullptr == mContainer )
		createContainer();
	return mContainer;
}

UICodeEditor* StatusBuildOutputController::getContainer() {
	return mBuildOutput;
}

void StatusBuildOutputController::showIssues( bool focus ) {
	mBuildOutput->setVisible( false );
	mTableIssues->setVisible( true );
	mButOutput->setSelected( false );
	mButIssues->setSelected( true );
	if ( focus )
		mTableIssues->setFocus();
}

void StatusBuildOutputController::showBuildOutput() {
	mBuildOutput->setVisible( true );
	mTableIssues->setVisible( false );
	mButOutput->setSelected( true );
	mButIssues->setSelected( false );
	mBuildOutput->setFocus();
}

class StatusMessageModel : public Model {
  public:
	static std::shared_ptr<StatusMessageModel> create( std::vector<StatusMessage>& data,
													   UISceneNode* sceneNode ) {
		return std::make_shared<StatusMessageModel>( data, sceneNode );
	}

	explicit StatusMessageModel( std::vector<StatusMessage>& data, UISceneNode* sceneNode ) :
		mData( data ), mSceneNode( sceneNode ) {}

	virtual size_t rowCount( const ModelIndex& ) const { return mData.size(); }

	virtual size_t columnCount( const ModelIndex& ) const { return 3; }

	virtual Variant data( const ModelIndex& index, ModelRole role ) const {
		eeASSERT( index.row() < (Int64)mData.size() );
		static UIIcon* errorIcon = mSceneNode->findIcon( "error" );
		static UIIcon* warnIcon = mSceneNode->findIcon( "warning" );
		if ( role == ModelRole::Display ) {
			switch ( index.column() ) {
				case 2:
					return Variant( mData[index.row()].line );
				case 1:
					return Variant( mData[index.row()].fileName.c_str() );
				case 0:
				default:
					return Variant( mData[index.row()].message );
			}
		} else if ( role == ModelRole::Icon && index.column() == 0 ) {
			return Variant( mData[index.row()].type == ProjectOutputParserTypes::Error ? errorIcon
																					   : warnIcon );
		} else if ( role == ModelRole::Class ) {
			return Variant( mData[index.row()].type == ProjectOutputParserTypes::Error
								? "theme-error"
								: "theme-warning" );
		} else if ( role == ModelRole::Custom ) {
			switch ( index.column() ) {
				case 0:
					return Variant( mData[index.row()].file.c_str() );
				case 1:
					return Variant( mData[index.row()].line );
				case 2:
					return Variant( mData[index.row()].col );
			}
		}
		return {};
	}

	virtual std::string columnName( const size_t& idx ) const {
		switch ( idx ) {
			case 2:
				return mSceneNode->i18n( "line", "Line" );
			case 1:
				return mSceneNode->i18n( "file", "File" );
			case 0:
				return mSceneNode->i18n( "message", "Message" );
		}
		return "";
	}

	virtual bool classModelRoleEnabled() { return true; }

  protected:
	std::vector<StatusMessage>& mData;
	UISceneNode* mSceneNode;
};

void StatusBuildOutputController::onLoadDone( const Variant& lineNum, const Variant& colNum ) {
	if ( mSplitter->curEditorExistsAndFocused() && lineNum.isValid() && colNum.isValid() &&
		 lineNum.is( Variant::Type::Int64 ) && colNum.is( Variant::Type::Int64 ) ) {
		TextPosition pos{ lineNum.asInt64() > 0 ? lineNum.asInt64() - 1 : 0, colNum.asInt64() };
		mSplitter->getCurEditor()->getDocument().setSelection( pos );
		mSplitter->getCurEditor()->goToLine( pos );
		mSplitter->addCurrentPositionToNavigationHistory();
	}
}

void StatusBuildOutputController::suggestIssueFile( std::string reportedPath ) {
	auto* tree = mContext->getDirTree();
	auto pool = mContext->getUISceneNode()->getThreadPool();
	if ( !tree || !pool )
		return;

	pool->run( [tree = tree->weak_from_this(), weak = mLifetime.weakHandle(),
				generation = mBuildGeneration, reportedPath = std::move( reportedPath )]() mutable {
		std::string suggestion;
		if ( auto project = tree.lock() ) {
			suggestion = FileSystem::getCanonicalPath(
				project->findUniqueFileBySuffix( removeRelativeSubPaths( reportedPath ) ) );
		}
		if ( suggestion.empty() )
			return;
		weak.run(
			[generation, reportedPath = std::move( reportedPath ),
			 suggestion = std::move( suggestion )]( StatusBuildOutputController* self ) mutable {
				if ( self->mBuildGeneration != generation )
					return;
				const auto message =
					self->mContext->i18n( "build_issue_file_suggestion",
										  "The compiler reported %s. Open this possible match?" );
				auto* dialog = UIMessageBox::New(
					UIMessageBox::OK_CANCEL,
					String::format( message.toUtf8().c_str(), reportedPath ) + "\n" + suggestion );
				dialog->setId( "build_issue_file_suggestion" );
				dialog->getButtonOK()->setText( self->mContext->i18n( "open", "Open" ) );
				dialog->setCloseShortcut( { KEY_ESCAPE } );
				dialog->on( Event::OnWindowReady,
							[dialog]( const Event* ) { dialog->getButtonCancel()->setFocus(); } );
				dialog->on( Event::OnConfirm,
							[weak = self->mLifetime.weakHandle(), generation,
							 suggestion = std::move( suggestion )]( const Event* ) mutable {
								weak.run( [generation, suggestion = std::move( suggestion )](
											  StatusBuildOutputController* controller ) {
									if ( controller->mBuildGeneration == generation )
										controller->mContext->focusOrLoadFile( suggestion );
								} );
							} );
				dialog->showWhenReady();
			} );
	} );
}

void StatusBuildOutputController::setHeaderWidth() {
	auto totWidth =
		eefloor( mTableIssues->getPixelsSize().getWidth() -
				 ( mTableIssues->getVerticalScrollBar()->isVisible()
					   ? mTableIssues->getVerticalScrollBar()->getPixelsSize().getWidth()
					   : 0.f ) );
	Float col1 = eefloor( totWidth * 0.80f );
	Float col2 = eefloor( totWidth * 0.15f );
	Float col3 = totWidth - col1 - col2;
	mTableIssues->setColumnWidth( 0, col1 );
	mTableIssues->setColumnWidth( 1, col2 );
	mTableIssues->setColumnWidth( 2, col3 );
}

void StatusBuildOutputController::createContainer() {
	if ( mContainer )
		return;
	const auto XML = R"xml(
	<hboxce id="build_output" class="vertical_bar" lw="mp" lh="mp" visible="false">
		<rellayce id="build_output_command_executer" lw="0" lw8="1" lh="mp" class="status_build_output_cont">
			<CodeEditor id="build_output_output" lw="mp" lh="mp" />
			<TableView id="build_output_issues" lw="mp" lh="mp" visible="false" />
			<SelectButton id="but_build_output_issues" text="@string(issues_capitalized, Issues)" lg="bottom|right" margin-right="1dp" margin-bottom="18dp" margin-right="19dp" />
			<SelectButton id="but_build_output_output" text="@string(output_capitalized, Output)" layout-to-left-of="but_build_output_issues" selected="true" />
		</rellayce>
		<vbox lw="16dp" lh="mp">
			<PushButton class="expand_status_bar_panel" lw="mp" tooltip="@string(expand_panel, Expand Panel)" />
			<PushButton id="build_output_clear" lw="mp" icon="icon(eraser, 12dp)" tooltip="@string(clear, Clear)" />
			<PushButton id="build_output_build" lw="mp" icon="icon(hammer, 12dp)" tooltip="@string(build, Build)" />
			<PushButton id="build_output_stop" lw="mp" icon="icon(stop, 12dp)" enabled="false" />
			<PushButton id="build_output_find" lw="mp" icon="icon(search, 12dp)" tooltip="@string(find, Find)" />
			<PushButton id="build_output_configure" lw="mp" icon="icon(settings, 12dp)" tooltip="@string(configure_ellipsis, Configure...)" />
		</vbox>
	</hboxce>
	)xml";

	if ( mMainSplitter->getLastWidget() != nullptr ) {
		mMainSplitter->getLastWidget()->setVisible( false );
		mMainSplitter->getLastWidget()->setParent( mUISceneNode );
	}

	mContainer = mContext->getUISceneNode()
					 ->loadLayoutFromString( XML, mMainSplitter )
					 ->asType<UIHLinearLayoutCommandExecuter>();

	mContainer->on( Event::KeyDown, [this]( const Event* event ) {
		auto ke = event->asKeyEvent();
		if ( ke->getSanitizedMod() == 0 && ke->getKeyCode() == EE::Window::KEY_ESCAPE &&
			 mSplitter->getCurEditor() ) {
			mSplitter->getCurEditor()->setFocus();
		}
	} );

	mRelLayCE = mContainer->find( "build_output_command_executer" )
					->asType<UIRelativeLayoutCommandExecuter>();

	mContext->getStatusBar()->registerStatusBarPanel( mContainer, mContainer );

	auto editor = mContainer->find<UICodeEditor>( "build_output_output" );
	mContainer->getKeyBindings().addKeybindsStringUnordered( mContext->getStatusBarKeybindings() );
	editor->getKeyBindings().addKeybindsStringUnordered( mContext->getStatusBarKeybindings() );

	editor->setLocked( true );
	editor->setLineBreakingColumn( 0 );
	editor->setShowLineNumber( false );
	editor->getDocument().reset();
	editor->getDocument().textInput(
		mContext->i18n( "no_build_has_been_run", "No build has been run" ), false );
	editor->setScrollY( editor->getMaxScroll().y );
	editor->setColorScheme( mContext->getSplitter()->getCurrentColorScheme() );
	mButOutput = mContainer->find<UISelectButton>( "but_build_output_output" );
	mButIssues = mContainer->find<UISelectButton>( "but_build_output_issues" );
	mTableIssues = mContainer->find<UITableView>( "build_output_issues" );
	mTableIssues->setHeadersVisible( true );
	mTableIssues->setModel(
		StatusMessageModel::create( mStatusResults, mContext->getUISceneNode() ) );
	setHeaderWidth();
	mTableIssues->on( Event::OnSizeChange, [this]( auto ) { setHeaderWidth(); } );
	mTableIssues->setOnSelectionChange( [this] { updateSelectedDiagnostic(); } );
	mTableIssues->onModelEvent( [this]( const ModelEvent* modelEvent ) {
		auto model = modelEvent->getModel();
		auto idx = modelEvent->getModelIndex();
		if ( modelEvent->getModelEventType() == ModelEventType::Open ) {
			Variant vPath( model->data( model->index( idx.row(), 0 ), ModelRole::Custom ) );
			if ( !vPath.isValid() || !vPath.isString() )
				return;
			std::string path( vPath.toString() );
			if ( path.empty() )
				return;
			if ( FileSystem::isRelativePath( path ) ) {
				suggestIssueFile( std::move( path ) );
				return;
			}
			Variant lineNum( model->data( model->index( idx.row(), 1 ), ModelRole::Custom ) );
			Variant colNum( model->data( model->index( idx.row(), 2 ), ModelRole::Custom ) );
			if ( auto* tab = mSplitter->isDocumentOpen( path ) ) {
				tab->getTabWidget()->setTabSelected( tab );
				onLoadDone( lineNum, colNum );
			} else if ( FileInfo file( path ); file.exists() && file.isRegularFile() ) {
				mContext->loadFileFromPath(
					std::move( path ), true, nullptr,
					[this, lineNum, colNum]( UICodeEditor*, const std::string& ) {
						onLoadDone( lineNum, colNum );
					},
					FileOpenMode::SvgAsText );
			}
		} else if ( modelEvent->getModelEventType() == ModelEventType::OpenMenu ) {
			UIPopUpMenu* menu = UIPopUpMenu::New();
			menu->add( mContext->i18n( "copy_error_message", "Copy Error Message" ),
					   mContext->findIcon( "copy" ) )
				->setId( "copy-error-message" );
			menu->add( mContext->i18n( "copy_file_path", "Copy File Path" ),
					   mContext->findIcon( "copy" ) )
				->setId( "copy-file-path" );
			menu->on( Event::OnItemClicked, [this, model, idx]( const Event* event ) {
				UIMenuItem* item = event->getNode()->asType<UIMenuItem>();
				std::string id( item->getId() );
				if ( id == "copy-error-message" ) {
					Variant msg( model->data( model->index( idx.row(), 0 ), ModelRole::Display ) );
					mContext->getWindow()->getClipboard()->setText( msg.toString() );
				} else if ( id == "copy-file-path" ) {
					Variant msg( model->data( model->index( idx.row(), 0 ), ModelRole::Custom ) );
					mContext->getWindow()->getClipboard()->setText( msg.toString() );
				}
			} );
			UITableCell* cell = mTableIssues->getCellFromIndex( idx );
			if ( modelEvent->getTriggerEvent()->getType() == Event::MouseClick ||
				 cell == nullptr ) {
				Vector2f pos( mContext->getWindow()->getInput()->getMousePos().asFloat() );
				menu->nodeToWorldTranslation( pos );
				UIMenu::findBestMenuPos( pos, menu );
				menu->setPixelsPosition( pos );
			} else {
				Vector2f pos( 0, cell->getPixelsSize().getHeight() );
				cell->nodeToWorldTranslation( pos );
				UIMenu::findBestMenuPos( pos, menu );
				menu->setPixelsPosition( pos );
			}
			menu->show();
		}
	} );

	mBuildOutput = editor;
	mBuildOutput->on( Event::OnScrollChange, [this]( auto ) {
		mScrollLocked = mBuildOutput->getMaxScroll().y == mBuildOutput->getScroll().y;
	} );
	mContainer->setVisible( false );

	mContainer->setCommand( "build-output-show-build-output", [this]() { showBuildOutput(); } );
	mContainer->setCommand( "build-output-show-build-issues", [this]() { showIssues(); } );
	mContainer->getKeyBindings().addKeybind(
		{ KEY_1, UICodeEditorSplitter::getDefaultSwitchToTabModifier() },
		"build-output-show-build-output" );
	mContainer->getKeyBindings().addKeybind(
		{ KEY_2, UICodeEditorSplitter::getDefaultSwitchToTabModifier() },
		"build-output-show-build-issues" );

	mBuildOutput->getDocument().setCommand( "build-output-show-build-output",
											[this]() { showBuildOutput(); } );
	mBuildOutput->getDocument().setCommand( "build-output-show-build-issues",
											[this]() { showIssues(); } );
	mBuildOutput->getKeyBindings().addKeybind(
		{ KEY_1, UICodeEditorSplitter::getDefaultSwitchToTabModifier() },
		"build-output-show-build-output" );
	mBuildOutput->getKeyBindings().addKeybind(
		{ KEY_2, UICodeEditorSplitter::getDefaultSwitchToTabModifier() },
		"build-output-show-build-issues" );
	mButOutput->onClick( [this]( auto ) { showBuildOutput(); } );
	mButIssues->onClick( [this]( auto ) { showIssues(); } );
	mButOutput->setTooltipText(
		mContainer->getKeyBindings().getCommandKeybindString( "build-output-show-build-output" ) );
	mButIssues->setTooltipText(
		mContainer->getKeyBindings().getCommandKeybindString( "build-output-show-build-issues" ) );

	mContainer->bind( "build_output_clear", mClearButton );
	mContainer->bind( "build_output_build", mBuildButton );
	mContainer->bind( "build_output_stop", mStopButton );
	mContainer->bind( "build_output_find", mFindButton );
	mContainer->bind( "build_output_configure", mConfigureButton );

	mClearButton->onClick( [this]( auto ) {
		mBuildOutput->getDocument().reset();
		mBuildOutput->invalidateLongestLineWidth();
		mBuildOutput->setScrollY( mBuildOutput->getMaxScroll().y );
	} );

	mBuildButton->onClick( [this]( auto ) {
		auto pbm = mContext->getProjectBuildManager();
		if ( nullptr == pbm )
			return;
		if ( !pbm->hasBuildConfig() ) {
			UIMessageBox::New( UIMessageBox::OK,
							   mContext->i18n( "must_configure_build_config",
											   "You must first add a build configuration" ) )
				->setCloseShortcut( { KEY_ESCAPE } )
				->setTitle( mContext->getWindowTitle() )
				->showWhenReady()
				->on( Event::OnConfirm, [this]( auto ) {
					auto pbm = mContext->getProjectBuildManager();
					if ( nullptr != pbm )
						pbm->selectTab();
				} );
			return;
		}
		pbm->buildCurrentConfig( this );
	} );

	mStopButton->onClick( [this]( auto ) {
		auto pbm = mContext->getProjectBuildManager();
		if ( nullptr == pbm )
			return;
		pbm->cancelBuild();
	} );

	mFindButton->onClick( [this]( auto ) {
		if ( mBuildOutput->getFindReplace() == nullptr ||
			 !mBuildOutput->getFindReplace()->isVisible() )
			mBuildOutput->showFindReplace();
		else if ( mBuildOutput->getFindReplace() ) {
			mBuildOutput->getFindReplace()->hide();
			mBuildOutput->setFocus();
		}
	} );

	mConfigureButton->onClick( [this]( auto ) {
		auto pbm = mContext->getProjectBuildManager();
		if ( nullptr == pbm )
			return;
		pbm->editCurrentBuild();
		hide();
	} );
}

} // namespace ecode
