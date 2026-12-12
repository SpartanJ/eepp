#include "../uisizeaxis.hpp"
#include <eepp/graphics/font.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/sprite.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <eepp/ui/tools/uidiffview.hpp>
#include <eepp/ui/tools/uidocfindreplace.hpp>
#include <eepp/ui/tools/uiimageviewer.hpp>
#include <eepp/ui/uiicon.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/window.hpp>

#include <dtl/dtl.hpp>

namespace EE { namespace UI { namespace Tools {

struct UIDiffView::PreparedPatch {
	std::vector<DiffLine> lines;
	std::string filename;
	std::string binaryOldPath;
	std::string binaryNewPath;
	std::string binaryFileName;
	bool hasCompleteFile{ false };
	bool isBinaryImage{ false };
};

class UIDiffView::PreparedMultiFileDiff {
  public:
	std::vector<PreparedPatch> patches;
	size_t addedLines{ 0 };
	size_t removedLines{ 0 };
};

static bool imagesHaveSameDimensions( const std::string& oldFilePath,
									  const std::string& newFilePath ) {
	int oldWidth = 0;
	int oldHeight = 0;
	int oldChannels = 0;
	int newWidth = 0;
	int newHeight = 0;
	int newChannels = 0;

	return Image::getInfo( oldFilePath, &oldWidth, &oldHeight, &oldChannels ) &&
		   Image::getInfo( newFilePath, &newWidth, &newHeight, &newChannels ) &&
		   oldWidth == newWidth && oldHeight == newHeight;
}

static bool setImageViewerImageSize( UIImageViewer* viewer ) {
	if ( !viewer || !viewer->getImage() || !viewer->getImage()->getDrawable() )
		return false;

	// Sprite logical dimensions are source pixels; getPixelsSize() includes UI density.
	auto imageSize( viewer->getImage()->getDrawable()->getSize() );
	auto viewerSize( viewer->getPixelsSize() );
	auto scale(
		viewerSize.x > 0 && viewerSize.y > 0 &&
				( imageSize.x > viewerSize.x || imageSize.y > viewerSize.y )
			? eemin( viewerSize.x / imageSize.getWidth(), viewerSize.y / imageSize.getHeight() )
			: 1.f );
	viewer->getImage()->setPixelsSize( eefloor( imageSize.x * scale ),
									   eefloor( imageSize.y * scale ) );
	viewer->getImage()->setScale( 1 );
	viewer->getImage()->setPixelsPosition( Vector2f::Zero );
	viewer->getImage()->setRotation( 0 );
	viewer->getImage()->setVisible( true );
	viewer->getImage()->center();
	return true;
}

static Sprite* setImageViewerImage( UIImageViewer* viewer, Image* image ) {
	if ( !viewer || !image || !image->getPixelsPtr() )
		return nullptr;

	auto texture = TextureFactory::instance()->loadFromPixels(
		image->getPixelsPtr(), image->getWidth(), image->getHeight(), image->getChannels() );
	if ( !texture )
		return nullptr;

	auto sprite = Sprite::New();
	sprite->createStatic( texture );
	Sprite* spritePtr = sprite.get();

	viewer->reset();
	viewer->getImage()->setDrawable( std::move( sprite ) );
	setImageViewerImageSize( viewer );
	return spritePtr;
}

class UIDiffView::MultiFileScrollView : public UIScrollView {
  public:
	explicit MultiFileScrollView( UIWidget* findArea = nullptr ) : mFindArea( findArea ) {}

	void load( PreparedMultiFileDiff& prepared, const std::string& repoPath, ViewMode mode,
			   bool interactiveFileHeaders );

	const std::vector<UIDiffView*>& getDiffViews() const { return mDiffViews; }

	void setViewMode( ViewMode mode );
	void setFilesCollapsed( bool collapsed );
	void showFindReplace();
	bool handleFindKey( const KeyEvent& event );

  protected:
	Uint32 onKeyDown( const KeyEvent& event ) override;
	void onChildCountChange( Node* child, const bool& removed ) override;
	void onSizeChange() override;

  private:
	class FindBar;

	std::vector<UIDiffView*> mDiffViews;
	UIWidget* mFindArea{ nullptr };
	FindBar* mFindBar{ nullptr };
	ViewMode mViewMode{ ViewMode::Unified };

	void setFindAreaHeight( Float height );
};

class UIDiffView::MultiFileScrollView::FindBar : public UIDocFindReplace {
  public:
	FindBar( MultiFileScrollView& view, UIWidget* parent ) :
		UIDocFindReplace( parent, {}, getDefaultKeybindings(), handleSearch ), mView( view ) {
		setReplaceDisabled( true );
		const auto updateArea = [this, parent]( const Event* ) {
			mView.setFindAreaHeight( isVisible() ? getSize().getHeight() : 0 );
			setPosition( eemax( 0.f, parent->getSize().getWidth() - getSize().getWidth() ),
						 getPosition().y );
		};
		on( Event::OnSizeChange, updateArea );
		on( Event::OnVisibleChange, updateArea );
	}

	void show( bool = false ) override {
		UIDocFindReplace::show();
		if ( mReady && mMatchIndex != NoMatch )
			editorAt( mMatchIndex )->setHighlightWord( mSearchState );
	}

	void hide() override {
		UIDocFindReplace::hide();
		if ( mMatchIndex != NoMatch ) {
			auto* editor = editorAt( mMatchIndex );
			editor->setHighlightWord( {} );
			if ( !diffAt( mMatchIndex )->isCollapsed() ) {
				editor->setFocus();
				return;
			}
		}
		mView.setFocus();
	}

	void clearMatch() {
		if ( mMatchIndex == NoMatch )
			return;
		auto* editor = editorAt( mMatchIndex );
		editor->setHighlightWord( {} );
		auto& doc = editor->getDocument();
		if ( doc.getSelection( true ) == mMatch )
			doc.setSelection( doc.getSelection().start() );
		mMatchIndex = NoMatch;
	}

	void restart() {
		if ( isVisible() && !mSearchState.text.empty() )
			runSearch( SearchAction::Restart, handleSearch );
	}

  private:
	static constexpr size_t NoMatch = static_cast<size_t>( -1 );
	MultiFileScrollView& mView;
	size_t mMatchIndex{ NoMatch };
	TextRange mMatch;

	static bool handleSearch( UIDocFindReplace& bar, const TextSearchParams& search,
							  SearchAction action ) {
		return static_cast<FindBar&>( bar ).find( search, action );
	}

	size_t editorsPerFile() const { return mView.mViewMode == ViewMode::Unified ? 1 : 2; }

	UIDiffView* diffAt( size_t index ) const { return mView.mDiffViews[index / editorsPerFile()]; }

	UICodeEditor* editorAt( size_t index ) const {
		auto* diff = diffAt( index );
		if ( editorsPerFile() == 1 )
			return diff->getEditor();
		return index % 2 == 0 ? diff->getLeftEditor() : diff->getRightEditor();
	}

	bool find( const TextSearchParams& search, SearchAction action ) {
		if ( action == SearchAction::Restart || search.text.empty() )
			clearMatch();
		const size_t count = mView.mDiffViews.size() * editorsPerFile();
		if ( search.text.empty() || count == 0 )
			return false;

		String unescaped;
		if ( search.escapeSequences )
			unescaped = String::unescape( search.text );
		const auto& text = search.escapeSequences ? unescaped : search.text;
		const bool forward = action != SearchAction::Previous;
		const bool hasMatch = mMatchIndex != NoMatch;
		size_t index = hasMatch ? mMatchIndex : ( forward ? 0 : count - 1 );
		// After wrapping, search the starting editor again from its other end.
		for ( size_t visited = 0; visited < count + hasMatch; ++visited ) {
			auto* diff = diffAt( index );
			if ( !diff->isImageDiff() ) {
				auto* editor = editorAt( index );
				TextPosition from;
				if ( visited == 0 && hasMatch ) {
					const auto selection =
						diff->isCollapsed() ? mMatch : editor->getDocument().getSelection( true );
					from = forward ? selection.end() : selection.start();
				}
				const auto found = findInEditor( *diff, *editor, search, text, from, forward );
				if ( found.isValid() ) {
					if ( index != mMatchIndex )
						clearMatch();
					mMatchIndex = index;
					mMatch = found;
					diff->setCollapsed( false );
					editor->getDocument().setSelection( forward ? found.reversed() : found );
					editor->setHighlightWord( search );
					reveal( *editor, forward ? found.end() : found.start() );
					return true;
				}
			}
			index = forward ? ( index + 1 ) % count : ( index == 0 ? count - 1 : index - 1 );
		}

		clearMatch();
		return false;
	}

	static TextRange findInEditor( const UIDiffView& diff, UICodeEditor& editor,
								   const TextSearchParams& search, const String& text,
								   TextPosition from, bool forward ) {
		const auto findInDoc = [&]( TextDocument& doc ) {
			const auto range = doc.getDocRange();
			if ( !from.isValid() )
				from = forward ? range.start() : range.end();
			return forward ? doc.find( text, from, search.caseSensitive, search.wholeWord,
									   search.type, range )
								 .result
						   : doc.findLast( text, from, search.caseSensitive, search.wholeWord,
										   search.type, range )
								 .result;
		};
		if ( !diff.isCollapsed() )
			return findInDoc( editor.getDocument() );

		// Collapsing empties the editors. Only expand this file if its displayed text matches.
		String contents;
		const auto& lines = diff.getDiffLines();
		for ( size_t i = 0; i < lines.size(); ++i ) {
			if ( diff.isViewLine( i ) )
				diff.appendEditorLine( contents, lines[i], &editor );
		}
		if ( contents.empty() )
			return {};
		TextDocument doc( false );
		doc.textInput( contents, false );
		return findInDoc( doc );
	}

	void reveal( UICodeEditor& editor, const TextPosition& pos ) {
		mView.getUISceneNode()->flushDirtyStyleAndLayout();
		editor.scrollTo( pos );
		auto* viewport = mView.getContainer();
		const Float height = viewport->getPixelsSize().getHeight();
		const Float maxScroll = mView.getScrollView()->getPixelsSize().getHeight() - height;
		if ( maxScroll <= 0 || height <= 0 )
			return;
		const auto match = editor.getScreenPosition( pos );
		const Float y = match.Top - viewport->getScreenPos().y;
		if ( y < 0 || y + match.getHeight() > height ) {
			auto* bar = mView.getVerticalScrollBar();
			const Float delta = y - ( height - match.getHeight() ) * 0.5f;
			bar->setValue( bar->getValue() + delta / maxScroll );
		}
	}
};

void UIDiffView::MultiFileScrollView::load( PreparedMultiFileDiff& prepared,
											const std::string& repoPath, ViewMode mode,
											bool interactiveFileHeaders ) {
	auto* uiSceneNode = SceneManager::instance()->getUISceneNode();
	const bool wasLoading = uiSceneNode && uiSceneNode->isLoading();
	if ( uiSceneNode )
		uiSceneNode->setIsLoading( true );

	mViewMode = mode;
	auto* content = UILinearLayout::NewVertical();
	content->setParent( this );
	content->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::WrapContent );
	mDiffViews.reserve( prepared.patches.size() );
	for ( auto& patch : prepared.patches ) {
		auto* diffView = UIDiffView::New();
		diffView->setViewMode( mode );
		diffView->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::WrapContent );
		diffView->setParent( content );
		diffView->setHeadersVisible( true );
		diffView->setViewModeToggleVisible( false );
		diffView->setCompleteViewToggleVisible( false );
		diffView->setInteractiveFileHeader( interactiveFileHeaders );
		diffView->loadPreparedPatch( std::move( patch ), "", "", repoPath );
		if ( diffView->isImageDiff() )
			diffView->setLayoutMarginBottom( 8 );
		for ( auto* editor :
			  { diffView->getEditor(), diffView->getLeftEditor(), diffView->getRightEditor() } ) {
			editor->setFindReplaceEnabled( false );
			editor->getDocument().setCommand( "find-replace", [this] { showFindReplace(); } );
		}
		mDiffViews.emplace_back( diffView );
	}

	if ( uiSceneNode ) {
		uiSceneNode->setIsLoading( wasLoading );
		if ( !wasLoading ) {
			// Invalidate the completed tree once to avoid scanning a growing dirty set for
			// each intermediate editor, scroll bar and toggle.
			uiSceneNode->invalidateStyle( this, true );
			uiSceneNode->invalidateStyleState( this, true, true );
		}
	}
}

void UIDiffView::MultiFileScrollView::setViewMode( ViewMode mode ) {
	const bool changed = mViewMode != mode;
	if ( changed && mFindBar )
		mFindBar->clearMatch();
	mViewMode = mode;
	for ( auto* diff : mDiffViews )
		diff->setViewMode( mode );
	if ( changed && mFindBar )
		mFindBar->restart();
}

void UIDiffView::MultiFileScrollView::setFilesCollapsed( bool collapsed ) {
	if ( mFindBar )
		mFindBar->clearMatch();
	for ( auto* diff : mDiffViews )
		diff->setCollapsed( collapsed );
}

void UIDiffView::MultiFileScrollView::showFindReplace() {
	if ( !mFindBar ) {
		auto context = getUISceneNode()->makeCurrent();
		if ( !mFindArea ) {
			// The bare scroll viewer owns a fixed row alongside its scrolling container.
			mFindArea = UIWidget::New();
			mFindArea->setFlags( UI_OWNS_CHILDREN_POSITION );
			mFindArea->setParent( this );
			mFindArea->setSize( getSize().getWidth(), 0 );
			mFindArea->setClipType( ClipType::BorderBox );
		}
		mFindBar = eeNew( FindBar, ( *this, mFindArea ) );
	}
	mFindBar->show();
}

void UIDiffView::MultiFileScrollView::setFindAreaHeight( Float height ) {
	const auto size = mFindArea->getSize();
	if ( size.getHeight() == height )
		return;
	mFindArea->setSize( size.getWidth(), height );
	if ( mFindArea->getParent() == this )
		setPaddingTop( getPadding().Top + height - size.getHeight() );
}

void UIDiffView::MultiFileScrollView::onChildCountChange( Node* child, const bool& removed ) {
	if ( child == mFindArea )
		UITouchDraggableWidget::onChildCountChange( child, removed );
	else
		UIScrollView::onChildCountChange( child, removed );
}

void UIDiffView::MultiFileScrollView::onSizeChange() {
	UIScrollView::onSizeChange();
	if ( mFindArea && mFindArea->getParent() == this )
		UISizeAxis::setWidth( mFindArea, getSize().getWidth() );
}

bool UIDiffView::MultiFileScrollView::handleFindKey( const KeyEvent& event ) {
	const KeyBindings::Shortcut shortcut( event.getKeyCode(), event.getMod() );
	if ( event.getKeyCode() == KEY_F &&
		 KeyBindings::sanitizeShortcut( shortcut ) ==
			 KeyBindings::sanitizeShortcut( { KEY_F, KeyMod::getDefaultModifier() } ) ) {
		showFindReplace();
		return true;
	}
	if ( mFindBar && mFindBar->isVisible() ) {
		const auto command = mFindBar->getKeyBindings().getCommandFromKeyBind( shortcut );
		if ( command == "repeat-find" || command == "find-prev" || command == "close-find-replace" )
			return mFindBar->execute( command );
	}
	return false;
}

Uint32 UIDiffView::MultiFileScrollView::onKeyDown( const KeyEvent& event ) {
	return handleFindKey( event ) ? 1 : UIScrollView::onKeyDown( event );
}

UIScrollView* UIDiffView::NewMultiFileDiffViewer( const std::string& patchText,
												  const std::string& repoPath, ViewMode viewMode,
												  bool interactiveFileHeaders ) {
	return NewMultiFileDiffViewer( prepareMultiFileDiff( patchText ), repoPath, viewMode,
								   interactiveFileHeaders );
}

UIScrollView*
UIDiffView::NewMultiFileDiffViewer( std::shared_ptr<PreparedMultiFileDiff> preparedDiff,
									const std::string& repoPath, ViewMode viewMode,
									bool interactiveFileHeaders ) {
	if ( !preparedDiff )
		return nullptr;

	auto* view = eeNew( MultiFileScrollView, () );
	view->load( *preparedDiff, repoPath, viewMode, interactiveFileHeaders );
	return view;
}

std::vector<UIDiffView*> UIDiffView::multiFileDiffViews( UIScrollView* multiDiff ) {
	return multiDiff ? multiDiff->findAllByType<UIDiffView>( UI_TYPE_DIFF_VIEW )
					 : std::vector<UIDiffView*>{};
}

void UIDiffView::setMultiFileViewMode( UIScrollView* multiDiff, ViewMode mode ) {
	if ( auto* view = dynamic_cast<MultiFileScrollView*>( multiDiff ) ) {
		view->setViewMode( mode );
		return;
	}
	for ( auto* diff : multiFileDiffViews( multiDiff ) )
		diff->setViewMode( mode );
}

void UIDiffView::setMultiFileCollapsed( UIScrollView* multiDiff, bool collapsed ) {
	if ( auto* view = dynamic_cast<MultiFileScrollView*>( multiDiff ) ) {
		view->setFilesCollapsed( collapsed );
		return;
	}
	for ( auto* diff : multiFileDiffViews( multiDiff ) )
		diff->setCollapsed( collapsed );
}

UIMultiDiffView* UIMultiDiffView::New( const std::string& patchText, const std::string& repoPath,
									   UIDiffView::ViewMode viewMode,
									   bool interactiveFileHeaders ) {
	return New( UIDiffView::prepareMultiFileDiff( patchText ), repoPath, viewMode,
				interactiveFileHeaders );
}

UIMultiDiffView*
UIMultiDiffView::New( std::shared_ptr<UIDiffView::PreparedMultiFileDiff> preparedDiff,
					  const std::string& repoPath, UIDiffView::ViewMode viewMode,
					  bool interactiveFileHeaders ) {
	if ( !preparedDiff )
		return nullptr;
	auto* view = eeNew( UIMultiDiffView, () );
	view->load( std::move( preparedDiff ), repoPath, viewMode, interactiveFileHeaders );
	return view;
}

UIMultiDiffView::UIMultiDiffView() : UILinearLayout( "multidiffview", UIOrientation::Vertical ) {
	beginAttributesTransaction();

	setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );

	mToolbar = UILinearLayout::NewHorizontal();
	mToolbar->setParent( this );
	mToolbar->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::WrapContent );
	mToolbar->setPadding( Rectf( 8, 4, 8, 4 ) );

	mFilesToggle = UIPushButton::New();
	mFilesToggle->setParent( mToolbar );
	mFilesToggle->addClass( "git_commit_btn" );
	mFilesToggle->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );
	mFilesToggle->onClick( [this]( const Event* ) { setCollapsed( !mCollapsed ); } );

	mModeToggle = UIPushButton::New();
	mModeToggle->setParent( mToolbar );
	mModeToggle->addClass( "git_commit_btn" );
	mModeToggle->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );
	mModeToggle->setLayoutMarginLeft( 4 );
	mModeToggle->setTextAsFallback( true );
	mModeToggle->onClick( [this]( const Event* ) {
		setViewMode( mViewMode == UIDiffView::ViewMode::Unified ? UIDiffView::ViewMode::SideBySide
																: UIDiffView::ViewMode::Unified );
	} );

	mFilesStatus = UITextView::New();
	mFilesStatus->setParent( mToolbar );
	mFilesStatus->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );
	mFilesStatus->setLayoutWeight( 1 );
	mFilesStatus->setLayoutMarginLeft( 8 );
	mFilesStatus->setGravity( UI_VALIGN_CENTER );
	mFilesStatus->setLayoutGravity( UI_VALIGN_CENTER );
	mFilesStatus->setUsingCustomStyling( true );

	auto* searchArea = UIWidget::New();
	searchArea->setFlags( UI_OWNS_CHILDREN_POSITION );
	searchArea->setParent( this );
	searchArea->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	searchArea->setClipType( ClipType::BorderBox );

	mScrollView = eeNew( UIDiffView::MultiFileScrollView, ( searchArea ) );
	mScrollView->setParent( this );
	mScrollView->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	mScrollView->setLayoutWeight( 1 );

	endAttributesTransaction();
}

void UIMultiDiffView::load( std::shared_ptr<UIDiffView::PreparedMultiFileDiff> preparedDiff,
							const std::string& repoPath, UIDiffView::ViewMode viewMode,
							bool interactiveFileHeaders ) {
	mViewMode = viewMode;
	mFileCount = preparedDiff->patches.size();
	mAddedLines = preparedDiff->addedLines;
	mRemovedLines = preparedDiff->removedLines;
	auto* scroll = static_cast<UIDiffView::MultiFileScrollView*>( mScrollView );
	scroll->load( *preparedDiff, repoPath, viewMode, interactiveFileHeaders );
	mDiffViews = scroll->getDiffViews();
	updateFilesToggle();
	updateModeToggle();
	updateStatus();
}

void UIMultiDiffView::setViewMode( UIDiffView::ViewMode mode ) {
	if ( mViewMode == mode )
		return;
	mViewMode = mode;
	UIDiffView::setMultiFileViewMode( mScrollView, mode );
	updateModeToggle();
}

void UIMultiDiffView::setCollapsed( bool collapsed ) {
	if ( mCollapsed == collapsed )
		return;
	mCollapsed = collapsed;
	UIDiffView::setMultiFileCollapsed( mScrollView, collapsed );
	updateFilesToggle();
}

void UIMultiDiffView::showFindReplace() {
	static_cast<UIDiffView::MultiFileScrollView*>( mScrollView )->showFindReplace();
}

Uint32 UIMultiDiffView::onKeyDown( const KeyEvent& event ) {
	return static_cast<UIDiffView::MultiFileScrollView*>( mScrollView )->handleFindKey( event )
			   ? 1
			   : UILinearLayout::onKeyDown( event );
}

void UIMultiDiffView::setToolbarVisible( bool visible ) {
	mToolbar->setVisible( visible );
}

bool UIMultiDiffView::isToolbarVisible() const {
	return mToolbar->isVisible();
}

void UIMultiDiffView::updateFilesToggle() {
	const String text = mCollapsed ? i18n( "git_expand_all_files", "Expand All Files" )
								   : i18n( "git_collapse_all_files", "Collapse All Files" );
	mFilesToggle->setTooltipText( text );
	if ( auto* scene = getUISceneNode() ) {
		if ( auto* icon = scene->findIcon( mCollapsed ? "expand-all" : "collapse-all" ) )
			mFilesToggle->setIcon( icon->createDrawable( PixelDensity::dpToPxI( 12 ) ) );
	}
	mFilesToggle->setText( mFilesToggle->hasIcon() ? String{} : text );
}

void UIMultiDiffView::updateModeToggle() {
	const bool unified = mViewMode == UIDiffView::ViewMode::Unified;
	mModeToggle->setText( unified ? i18n( "git_split_diff", "Split" )
								  : i18n( "git_unified_diff", "Unified" ) );
	mModeToggle->setTooltipText(
		unified ? i18n( "git_switch_to_split_diff", "Switch to split diff view" )
				: i18n( "git_switch_to_unified_diff", "Switch to unified diff view" ) );
	if ( auto* scene = getUISceneNode() ) {
		if ( auto* icon = scene->findIcon( unified ? "split-horizontal" : "layout" ) )
			mModeToggle->setIcon( icon->createDrawable( PixelDensity::dpToPxI( 12 ) ) );
	}
}

void UIMultiDiffView::updateStatus() {
	mFilesStatus->setText( String::format(
		i18n( "git_changed_files_summary", "Changed files (%zu)  +%zu -%zu" ).toUtf8(), mFileCount,
		mAddedLines, mRemovedLines ) );
	if ( auto* scene = getUISceneNode();
		 scene && scene->getRoot() && scene->getRoot()->getUIStyle() ) {
		auto* root = scene->getRoot();
		auto font = root->getUIStyle()->getVariable( "--font" );
		auto warning = root->getUIStyle()->getVariable( "--theme-warning" );
		auto success = root->getUIStyle()->getVariable( "--theme-success" );
		auto error = root->getUIStyle()->getVariable( "--theme-error" );
		std::vector<SyntaxPattern> patterns;
		patterns.emplace_back( SyntaxPattern( { ".*%((%d+)%)%s+(%+%d+)%s+(%-%d+)" },
											  { "normal", "warning", "keyword", "type" } ) );
		SyntaxDefinition definition( "multi_diff_files_status", {}, std::move( patterns ) );
		SyntaxColorScheme scheme(
			"multi_diff_files_status",
			{ { "normal"_sst,
				{ font.isEmpty() ? mFilesStatus->getFontColor()
								 : Color::fromString( font.getValue() ) } },
			  { "warning"_sst,
				{ warning.isEmpty() ? Color( 220, 170, 0 )
									: Color::fromString( warning.getValue() ) } },
			  { "keyword"_sst,
				{ success.isEmpty() ? Color( 0, 180, 60 )
									: Color::fromString( success.getValue() ) } },
			  { "type"_sst,
				{ error.isEmpty() ? Color( 220, 50, 70 )
								  : Color::fromString( error.getValue() ) } } },
			{} );
		SyntaxTokenizer::tokenizeText( definition, scheme, mFilesStatus->getTextCache() );
		mFilesStatus->invalidateDraw();
	}
}

void UIMultiDiffView::onThemeLoaded() {
	UILinearLayout::onThemeLoaded();
	updateFilesToggle();
	updateModeToggle();
	updateStatus();
}

class UIDiffEditorPlugin : public UICodeEditorPlugin {
  public:
	UIDiffEditorPlugin( UIDiffView* view ) : mView( view ) {}

	inline Color getBackgroundColor( UIDiffView::DiffLineType type, bool isHighlight = false ) {
		static constexpr auto NORMAL_ALPHA = 40;
		static constexpr auto HIGHLIGHT_ALPHA = 80;
		switch ( type ) {
			case UIDiffView::DiffLineType::Added:
				return Color( 0, 150, 32, isHighlight ? HIGHLIGHT_ALPHA : NORMAL_ALPHA );
			case UIDiffView::DiffLineType::Removed:
				return Color( 180, 0, 32, isHighlight ? HIGHLIGHT_ALPHA : NORMAL_ALPHA );
			case UIDiffView::DiffLineType::Header:
				return Color( 100, 100, 100, isHighlight ? HIGHLIGHT_ALPHA : NORMAL_ALPHA );
			case UIDiffView::DiffLineType::Common:
				break;
		}
		return Color::Transparent;
	}

	std::string getId() override { return "DiffEditorPlugin"; }

	std::string getTitle() override { return "DiffEditorPlugin"; }

	std::string getDescription() override { return "Highlights diff added/removed lines."; }

	bool isReady() const override { return true; }

	void onRegister( UICodeEditor* editor ) override {
		Float glyphWidth = editor->getGlyphWidth();
		Float totalChars =
			editor == mView->getEditor() ? mLineNumberDigits * 2 + 1 : mLineNumberDigits;
		mGutterWidth = glyphWidth * totalChars;
		mPluginTopSpace = PixelDensity::dpToPxI( 20 );
		editor->registerGutterSpace( this, mGutterWidth, 0 );

		if ( mView->areHeadersVisible() ) {
			editor->registerTopSpace( this, mPluginTopSpace, 0 );
		}

		if ( mView->isInteractiveFileHeader() ) {
			mHeaderIconWidth = 0;
			const int iconSize = PixelDensity::dpToPxI( 14 );
			if ( auto* icon = editor->getUISceneNode()->findIcon( "chevron-down" ) )
				mExpandedIcon = icon->createDrawable( iconSize );
			if ( auto* icon = editor->getUISceneNode()->findIcon( "chevron-right" ) )
				mCollapsedIcon = icon->createDrawable( iconSize );
			if ( mExpandedIcon )
				mHeaderIconWidth = mExpandedIcon->getPixelsSize().getWidth();
			if ( mCollapsedIcon )
				mHeaderIconWidth =
					std::max( mHeaderIconWidth, mCollapsedIcon->getPixelsSize().getWidth() );
		}
	}

	Float getPluginTopSpace() const { return mPluginTopSpace; }

	void onUnregister( UICodeEditor* editor ) override {
		editor->unregisterGutterSpace( this );
		editor->unregisterTopSpace( this );
	}

	void registerUpdate( UICodeEditor* editor ) {
		onUnregister( editor );
		onRegister( editor );
	}

	void setLineNumberDigits( UICodeEditor* editor, int digits ) {
		if ( mLineNumberDigits == digits )
			return;
		mLineNumberDigits = digits;
		registerUpdate( editor );
	}

	void drawTop( UICodeEditor* editor, const Vector2f& screenStart, const Sizef& size,
				  const Float& /*fontSize*/ ) override {
		Float width = editor->getTopAreaWidth();
		Primitives p;
		Color backColor( editor->getColorScheme().getEditorColor( SyntaxStyleTypes::Background ) );
		p.setColor( backColor );
		p.drawRectangle( Rectf( screenStart, Sizef( width, mPluginTopSpace ) ) );

		Color lineColor(
			editor->getColorScheme().getEditorColor( SyntaxStyleTypes::LineBreakColumn ) );
		p.setColor( lineColor );
		Float lineHeight = eefloor( PixelDensity::dpToPxI( 1 ) );
		p.drawRectangle( { { screenStart.x, screenStart.y + size.getHeight() - lineHeight },
						   Sizef( width, lineHeight ) } );

		Font* font = mView->getUISceneNode()->getUIThemeManager()->getDefaultFont();
		if ( !font || mView->getFileName().empty() )
			return;

		Float fontSize = editor->getUISceneNode()->getUIThemeManager()->getDefaultFontSize();
		Float textOffsetY =
			eefloor( ( size.getHeight() - font->getLineSpacing( fontSize ) ) * 0.5f );
		const Uint32 textHints = mView->getFileName().getTextHints() | mView->getDefaultTextHints();
		Color textColor( editor->getColorScheme().getEditorColor( SyntaxStyleTypes::Text ) );
		Color hintColor( editor->getColorScheme().getEditorColor( SyntaxStyleTypes::LineNumber2 ) );
		FontStyleConfig textConfig;
		textConfig.Font = font;
		textConfig.CharacterSize = fontSize;
		textConfig.FontColor = textColor;
		Float left = screenStart.x + eefloor( PixelDensity::dpToPx( 8 ) );
		const Float gap = eefloor( PixelDensity::dpToPx( 6 ) );

		if ( mView->isInteractiveFileHeader() ) {
			auto& icon = mView->isCollapsed() ? mCollapsedIcon : mExpandedIcon;
			if ( icon ) {
				icon->setColor( textColor );
				const Sizef iconSize = icon->getPixelsSize();
				icon->draw(
					{ left + eefloor( ( mHeaderIconWidth - iconSize.x ) * 0.5f ),
					  screenStart.y + eefloor( ( size.getHeight() - iconSize.y ) * 0.5f ) } );
			}
			left += mHeaderIconWidth + gap;
		}

		Vector2f pos( left, screenStart.y + textOffsetY );
		const String& fileName = mView->getFileDisplayName().empty() ? mView->getFileName()
																	 : mView->getFileDisplayName();
		Text::draw( fileName, pos, font, fontSize, textColor, 0, 0.f, Color::Black, Color::Black,
					{ 1, 1 }, 4, textHints );
		pos.x += Text::getTextWidth( fileName, textConfig, 4, textHints ) + gap;
		if ( !mView->getFileDisplayPath().empty() )
			Text::draw( mView->getFileDisplayPath(), pos, font, fontSize, hintColor, 0, 0.f,
						Color::Black, Color::Black, { 1, 1 }, 4, textHints );

		if ( mView->isInteractiveFileHeader() ) {
			const auto variableColor = [editor]( const char* variable, Color fallback ) {
				auto value =
					editor->getUISceneNode()->getRoot()->getUIStyle()->getVariable( variable );
				return value.isEmpty() ? fallback : Color::fromString( value.getValue() );
			};
			const Color addedColor = variableColor( "--theme-success", Color( 0, 180, 60 ) );
			const Color removedColor = variableColor( "--theme-error", Color( 220, 50, 70 ) );
			FontStyleConfig addedConfig( textConfig );
			addedConfig.FontColor = addedColor;
			FontStyleConfig removedConfig( textConfig );
			removedConfig.FontColor = removedColor;
			const Float removedWidth =
				Text::getTextWidth( mView->getRemovedLinesText(), removedConfig, 4, textHints );
			const Float addedWidth =
				Text::getTextWidth( mView->getAddedLinesText(), addedConfig, 4, textHints );
			Float right = screenStart.x + width - eefloor( PixelDensity::dpToPx( 8 ) );
			right -= removedWidth;
			Text::draw( mView->getRemovedLinesText(), { right, screenStart.y + textOffsetY }, font,
						fontSize, removedColor, 0, 0.f, Color::Black, Color::Black, { 1, 1 }, 4,
						textHints );
			right -= gap + addedWidth;
			Text::draw( mView->getAddedLinesText(), { right, screenStart.y + textOffsetY }, font,
						fontSize, addedColor, 0, 0.f, Color::Black, Color::Black, { 1, 1 }, 4,
						textHints );
		}
	}

	bool onMouseClick( UICodeEditor* editor, const Vector2i& position,
					   const Uint32& flags ) override {
		if ( !mView->isInteractiveFileHeader() || !( flags & EE_BUTTON_LMASK ) )
			return false;
		const Vector2f localPos( editor->convertToNodeSpace( position.asFloat() ) );
		if ( localPos.x >= 0 && localPos.x < editor->getTopAreaWidth() && localPos.y >= 0 &&
			 localPos.y < mPluginTopSpace ) {
			mView->setCollapsed( !mView->isCollapsed() );
			return true;
		}
		return false;
	}

	bool onMouseMove( UICodeEditor* editor, const Vector2i& position,
					  const Uint32& /*flags*/ ) override {
		if ( !mView->isInteractiveFileHeader() )
			return false;
		const Vector2f localPos( editor->convertToNodeSpace( position.asFloat() ) );
		if ( localPos.x >= 0 && localPos.x < editor->getTopAreaWidth() && localPos.y >= 0 &&
			 localPos.y < mPluginTopSpace )
			editor->getUISceneNode()->setCursor( Cursor::Hand );
		return false;
	}

	void drawBeforeLineText( UICodeEditor* editor, const Int64& index, Vector2f position,
							 const Float& /*fontSize*/, const Float& lineHeight ) override {
		const auto& viewLines = mView->getViewLines();
		if ( !mView || index < 0 || index >= (Int64)viewLines.size() )
			return;

		const auto& lines = mView->getDiffLines();
		const auto& line = lines[viewLines[index]];
		Color bgColor( getBackgroundColor( line.type ) );

		if ( bgColor == Color::Transparent )
			return;

		Primitives p;
		p.setColor( bgColor );
		p.drawRectangle(
			Rectf( Vector2f( editor->getScreenPos().x + mGutterWidth, position.y ),
				   Sizef( editor->getPixelsSize().getWidth() - mGutterWidth, lineHeight ) ) );

		if ( line.subLineChanges.empty() )
			return;

		p.setColor( getBackgroundColor( line.type, true ) );

		for ( const auto& range : line.subLineChanges ) {
			Vector2f startPos =
				editor->getTextPositionOffset( { index, range.start().column() }, lineHeight )
					.asFloat();

			Vector2f endPos =
				editor->getTextPositionOffset( { index, range.end().column() }, lineHeight )
					.asFloat();

			p.drawRectangle( Rectf( { position.x + startPos.x, position.y },
									{ endPos.x - startPos.x, lineHeight } ) );
		}
	}

	void drawAfterLineText( UICodeEditor* editor, const Int64& index, Vector2f position,
							const Float& /*fontSize*/, const Float& lineHeight ) override {
		const auto& viewLines = mView->getViewLines();
		if ( !mView || index < 0 || index >= (Int64)viewLines.size() )
			return;
		const auto& lines = mView->getDiffLines();
		const auto& line = lines[viewLines[index]];
		Primitives p;
		Vector2f startScroll = Vector2f{ editor->getScreenStart().x, position.y };
		Rectf rect( startScroll, Sizef( mGutterWidth, lineHeight ) );
		Color bgColor( editor->getLineNumberBackgroundColor() );
		if ( editor->getScroll().x != 0 ) {
			bgColor.blendAlpha( editor->getAlpha() );
			p.setColor( bgColor );
			p.drawRectangle( rect );
		}
		bgColor = getBackgroundColor( line.type );
		if ( bgColor == Color::Transparent )
			return;
		p.setColor( bgColor );
		p.drawRectangle( rect );
	}

	void drawGutter( UICodeEditor* editor, const Int64& index, const Vector2f& screenStart,
					 const Float& lineHeight, const Float& gutterWidth,
					 const Float& /*fontSize*/ ) override {
		const auto& viewLines = mView->getViewLines();
		if ( !mView || index < 0 || index >= (Int64)viewLines.size() )
			return;

		const auto& lines = mView->getDiffLines();
		const auto& line = lines[viewLines[index]];

		static constexpr auto bufSize = 64;
		String::StringBaseType buf[bufSize] = {};
		if ( mView->getViewMode() == UIDiffView::ViewMode::Unified ) {
			switch ( line.type ) {
				case UIDiffView::DiffLineType::Added:
					String::formatBuffer( buf, bufSize, "%*s %*lld", mLineNumberDigits, "",
										  mLineNumberDigits, (long long)line.newLineNum );
					break;
				case UIDiffView::DiffLineType::Removed:
					String::formatBuffer( buf, bufSize, "%*lld %*s", mLineNumberDigits,
										  (long long)line.oldLineNum, mLineNumberDigits, "" );
					break;
				case UIDiffView::DiffLineType::Header:
					String::formatBuffer( buf, bufSize, "%*lld %*lld", mLineNumberDigits,
										  (long long)line.oldLineNum, mLineNumberDigits,
										  (long long)line.newLineNum );
					break;
				case UIDiffView::DiffLineType::Common:
					String::formatBuffer( buf, bufSize, "%*lld %*s", mLineNumberDigits,
										  (long long)line.oldLineNum, mLineNumberDigits, "" );
					break;
			}
		} else {
			if ( editor == mView->getLeftEditor() ) {
				if ( line.oldLineNum > 0 )
					String::formatBuffer( buf, bufSize, "%*lld", mLineNumberDigits,
										  (long long)line.oldLineNum );
			} else {
				if ( line.newLineNum > 0 )
					String::formatBuffer( buf, bufSize, "%*lld", mLineNumberDigits,
										  (long long)line.newLineNum );
			}
		}

		String::View text{ buf };
		if ( text.empty() )
			return;

		FontStyleConfig config = editor->getFontStyleConfig();
		config.FontColor = editor->getColorScheme().getEditorColor( SyntaxStyleTypes::LineNumber );

		const Uint32 textHints = TextHints::AllAscii | editor->getDefaultTextHints();
		Float textWidth = Text::getTextWidth( text, config, 4, textHints );

		Vector2f pos( screenStart.x + std::floor( ( mGutterWidth - textWidth ) * 0.5f ),
					  screenStart.y + std::floor( ( lineHeight - config.Font->getLineSpacing(
																	 config.CharacterSize ) ) *
												  0.5f ) );

		Text::draw( text, pos, config, 4, textHints );
	}

  protected:
	UIDiffView* mView;
	int mLineNumberDigits{ 5 };
	Float mGutterWidth{ 0 };
	Float mPluginTopSpace{ 0 };
	Float mHeaderIconWidth{ 0 };
	DrawablePtr mExpandedIcon;
	DrawablePtr mCollapsedIcon;
};

UIDiffView* UIDiffView::New() {
	return eeNew( UIDiffView, () );
}

bool UIDiffView::isMultiFileDiff( const std::string& diff ) {
	size_t startPos = 0;
	if ( diff.substr( 0, 5 ) != "diff " ) {
		size_t firstDiff = diff.find( "\ndiff " );
		if ( firstDiff != std::string::npos ) {
			startPos = firstDiff + 1; // Skip the preamble and the newline
		}
	}

	size_t count = 0;
	while ( startPos < diff.size() && count < 2 ) {
		size_t nextPos = diff.find( "\ndiff ", startPos );
		if ( nextPos == std::string::npos ) {
			count++;
			break;
		}
		count++;
		startPos = nextPos + 1;
	}
	return count >= 2;
}

std::vector<std::string> UIDiffView::splitDiff( const std::string& multiFileDiff ) {
	std::vector<std::string> diffs;
	if ( multiFileDiff.empty() )
		return diffs;

	size_t startPos = 0;
	// Skip any preamble (e.g. commit message from git show)
	if ( multiFileDiff.substr( 0, 5 ) != "diff " ) {
		size_t firstDiff = multiFileDiff.find( "\ndiff " );
		if ( firstDiff != std::string::npos ) {
			startPos = firstDiff + 1; // Skip the preamble and the newline
		}
	}

	while ( startPos < multiFileDiff.size() ) {
		size_t nextPos = multiFileDiff.find( "\ndiff ", startPos );
		if ( nextPos == std::string::npos ) {
			diffs.push_back( multiFileDiff.substr( startPos ) );
			break;
		}
		diffs.push_back( multiFileDiff.substr( startPos, nextPos + 1 - startPos ) );
		startPos = nextPos + 1;
	}

	return diffs;
}

UIDiffView::UIDiffView() :
	UIWidget( "diffview" ),
	WidgetCommandExecuter( KeyBindings{ getUISceneNode()->getWindow()->getInput() } ) {
	setFlags( UI_AUTO_SIZE );
	createEditor( mEditor, mPlugin );
	createEditor( mLeftEditor, mLeftPlugin );
	createEditor( mRightEditor, mRightPlugin );

	mEditor->on( Event::OnFontChanged, [this]( auto ) { mPlugin->registerUpdate( mEditor ); } );
	mLeftEditor->on( Event::OnFontChanged, [this]( auto ) {
		mLeftPlugin->registerUpdate( mLeftEditor );
		if ( !getUISceneNode()->isReflowingPixelDensity() )
			mRightEditor->setFontSize( mLeftEditor->getFontSize() );
	} );
	mRightEditor->on( Event::OnFontChanged, [this]( auto ) {
		mRightPlugin->registerUpdate( mRightEditor );
		if ( !getUISceneNode()->isReflowingPixelDensity() )
			mLeftEditor->setFontSize( mRightEditor->getFontSize() );
	} );
	mRightEditor->getVScrollBar()->on( Event::OnSizeChange,
									   [this]( auto ) { updateModeButton(); } );

	for ( auto* editor : { mEditor, mLeftEditor, mRightEditor } ) {
		editor->on( Event::OnSizeChange, [this]( auto ) { onAutoSize(); } );

		editor->on( Event::OnShowFindReplace, [this]( auto ) { updateButtonsVisibility(); } );

		editor->on( Event::OnHideFindReplace, [this]( auto ) { updateButtonsVisibility(); } );
	}

	mLeftEditor->setVisible( false );
	mRightEditor->setVisible( false );
	mLeftEditor->setVerticalScrollBarEnabled( false );

	mLeftEditor->on( Event::OnScrollChange, [this]( const Event* ) {
		syncScroll( mLeftEditor, mRightEditor );

		mRightEditor->getVScrollBar()->setValue(
			mLeftEditor->getScroll().y / mLeftEditor->getMaxScroll().y, false );
	} );

	mRightEditor->on( Event::OnScrollChange,
					  [this]( const Event* ) { syncScroll( mRightEditor, mLeftEditor ); } );

	mLeftEditor->getVScrollBar()->on(
		Event::OnValueChange, [this]( const Event* ) { syncScroll( mLeftEditor, mRightEditor ); } );

	mRightEditor->getVScrollBar()->on(
		Event::OnValueChange, [this]( const Event* ) { syncScroll( mRightEditor, mLeftEditor ); } );

	mModeToggle = UISelectButton::New();
	mModeToggle->setParent( this );
	mModeToggle->onClick( [this]( const Event* ) {
		setViewMode( mViewMode == ViewMode::Unified ? ViewMode::SideBySide : ViewMode::Unified );
	} );

	mModeToggle->on( Event::OnSizeChange, [this]( auto ) { updateModeButton(); } );

	mCompleteViewToggle = UISelectButton::New();
	mCompleteViewToggle->setParent( this );
	mCompleteViewToggle->onClick(
		[this]( const Event* ) { setCompleteView( !mShowCompleteView ); } );

	mCompleteViewToggle->on( Event::OnSizeChange, [this]( auto ) { updateModeButton(); } );

	updateButtonsText();
}

UIDiffView::~UIDiffView() {
	if ( mEditor && mPlugin )
		mEditor->unregisterPlugin( mPlugin.get() );

	if ( mLeftEditor && mLeftPlugin )
		mLeftEditor->unregisterPlugin( mLeftPlugin.get() );

	if ( mRightEditor && mRightPlugin )
		mRightEditor->unregisterPlugin( mRightPlugin.get() );

	if ( mAutoDeleteOldTempImage )
		FileSystem::fileRemove( mImageDiffOldPath );
}

Uint32 UIDiffView::getType() const {
	return UI_TYPE_DIFF_VIEW;
}

bool UIDiffView::isType( const Uint32& type ) const {
	return UIDiffView::getType() == type ? true : UIWidget::isType( type );
}

void UIDiffView::createEditor( UICodeEditor*& editor,
							   std::unique_ptr<UIDiffEditorPlugin>& plugin ) {
	editor = UICodeEditor::New();
	editor->setParent( this );
	editor->setLocked( true );
	editor->setShowLineNumber( false );
	editor->setShowFoldingRegion( false );
	editor->setDisableScrollInvalidation( true );
	plugin = std::make_unique<UIDiffEditorPlugin>( this );
	editor->registerPlugin( plugin.get() );
}

UIImageViewer* UIDiffView::createImageViewer() {
	auto* imageViewer = UIImageViewer::New();
	imageViewer->setParent( this );
	// Image viewers are created lazily; keep the overlay buttons last for hit testing.
	mModeToggle->toFront();
	mCompleteViewToggle->toFront();
	imageViewer->setVisible( false );
	imageViewer->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	imageViewer->setDisplayOptions( UIImageViewer::DisplayDimensions );
	imageViewer->setUseNativeImageSize( true );
	imageViewer->setAutoFitOnSizeChange( true );
	imageViewer->on( Event::OnResourceLoaded, [this]( const Event* ) { onAutoSize(); } );
	return imageViewer;
}

void UIDiffView::resetImageViewers() {
	for ( auto* imageViewer : { mLeftImageViewer, mRightImageViewer, mDiffImageViewer } ) {
		if ( imageViewer ) {
			imageViewer->reset();
			imageViewer->setVisible( false );
		}
	}
	mSprite = nullptr;
}

void UIDiffView::resetToTextDiffView() {
	mIsImageDiff = false;
	mImageDiffOldPath.clear();
	mImageDiffNewPath.clear();
	resetImageViewers();
	mEditor->setVisible( mViewMode == ViewMode::Unified );
	mLeftEditor->setVisible( mViewMode == ViewMode::SideBySide );
	mRightEditor->setVisible( mViewMode == ViewMode::SideBySide );
}

void UIDiffView::setViewMode( ViewMode mode ) {
	if ( mViewMode == mode )
		return;

	mViewMode = mode;

	if ( mIsImageDiff ) {
		updateImageDiffView();
		onSizeChange();
		updateButtonsText();
		return;
	}

	mLeftPlugin->registerUpdate( mLeftEditor );
	mRightPlugin->registerUpdate( mRightEditor );

	if ( mViewMode == ViewMode::Unified ) {
		mEditor->setVisible( true );
		mLeftEditor->setVisible( false );
		mRightEditor->setVisible( false );
		onSizeChange();
		syncScroll( mRightEditor, mEditor, true );
	} else {
		mEditor->setVisible( false );
		mLeftEditor->setVisible( true );
		mRightEditor->setVisible( true );
		onSizeChange();
		syncScroll( mEditor, mRightEditor, true );
		syncScroll( mEditor, mLeftEditor, true );
	}

	updateButtonsText();
}

void UIDiffView::setViewModeToggleVisible( bool visible ) {
	mViewModeToggleVisible = visible;
	updateButtonsVisibility();
	updateModeButton();
}

void UIDiffView::setCompleteView( bool complete ) {
	if ( mShowCompleteView == complete )
		return;
	mShowCompleteView = complete;
	updateButtonsText();
	if ( mIsImageDiff ) {
		updateImageDiffView();
		onSizeChange();
		return;
	}
	updateEditorsText();
}

void UIDiffView::setCompleteViewToggleVisible( bool visible ) {
	mCompleteViewToggleVisible = visible;
	updateButtonsVisibility();
	updateModeButton();
}

void UIDiffView::setSubLineDiffAlgorithm( SubLineDiffAlgorithm algo ) {
	mSubLineDiffAlgorithm = algo;
}

void UIDiffView::syncScroll( UICodeEditor* source, UICodeEditor* target, bool emitEvent ) {
	target->setScrollY( source->getScroll().y, emitEvent );
	target->setScrollX( source->getScroll().x, emitEvent );
}

void UIDiffView::updateModeButton() {
	auto margin = PixelDensity::dpToPx( 4 );
	Float emptySpace =
		mPlugin->getPluginTopSpace() - std::max( mModeToggle->getPixelsSize().getHeight(),
												 mCompleteViewToggle->getPixelsSize().getHeight() );
	auto vmargin = mHeadersVisible ? emptySpace * 0.5f : margin;

	Float currentX = getPixelsSize().getWidth() - margin;
	Float vScrollWidth = mRightEditor->getVScrollBar()->getPixelsSize().getWidth();
	currentX -= vScrollWidth;

	if ( mViewModeToggleVisible && mModeToggle ) {
		currentX -= mModeToggle->getPixelsSize().getWidth();
		mModeToggle->setPixelsPosition( currentX, vmargin );
		currentX -= margin;
	}

	if ( mCompleteViewToggleVisible && mCompleteViewToggle ) {
		currentX -= mCompleteViewToggle->getPixelsSize().getWidth();
		mCompleteViewToggle->setPixelsPosition( currentX, vmargin );
	}
}

void UIDiffView::onSizePolicyChange() {
	if ( mHeightPolicy == SizePolicy::WrapContent ) {
		if ( mEditor )
			mEditor->setLayoutHeightPolicy( mHeightPolicy );
		if ( mLeftEditor )
			mLeftEditor->setLayoutHeightPolicy( mHeightPolicy );
		if ( mRightEditor )
			mRightEditor->setLayoutHeightPolicy( mHeightPolicy );

		onAutoSize();
	}
}

void UIDiffView::onAutoSize() {
	if ( mHeightPolicy != SizePolicy::WrapContent )
		return;

	if ( mEditor && mLeftEditor && !mIsImageDiff ) {
		resizePixelsHeight( std::ceil( mViewMode == ViewMode::Unified
										   ? mEditor->getPixelsSize().getHeight()
										   : mLeftEditor->getPixelsSize().getHeight() ) );
	}

	if ( mIsImageDiff ) {
		Float height = PixelDensity::dpToPx( 64 );
		for ( auto* viewer : { mLeftImageViewer, mRightImageViewer, mDiffImageViewer } ) {
			if ( viewer && viewer->isVisible() && viewer->getImage()->getDrawable() ) {
				height = std::max( height, viewer->getImage()->getDrawable()->getSize().y );
			}
		}

		height = std::ceil( height );
		if ( getMaxHeightEq().empty() )
			height = std::min( height, PixelDensity::dpToPx( DefaultImagePreviewMaxHeight ) );
		const auto previousSize = getPixelsSize();
		setPixelsSize( previousSize.x, height );
		if ( getPixelsSize().y != previousSize.y )
			notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
	}
}

void UIDiffView::updateImagesPosAndSize() {
	if ( !mIsImageDiff )
		return;

	const Sizef size( getPixelsSize() );

	const bool displayLeftImage = mLeftImageViewer && mLeftImageViewer->isVisible();

	if ( mLeftImageViewer ) {
		mLeftImageViewer->setPixelsPosition( 0, 0 );
		mLeftImageViewer->setPixelsSize( { size.getWidth() * 0.5f, size.getHeight() } );
	}

	if ( mRightImageViewer ) {
		mRightImageViewer->setPixelsSize(
			displayLeftImage ? Sizef{ size.getWidth() * 0.5f, size.getHeight() } : size );
		mRightImageViewer->setPixelsPosition(
			displayLeftImage ? std::floor( size.getWidth() * 0.5f ) : 0.f, 0.f );
	}

	if ( mDiffImageViewer ) {
		mDiffImageViewer->setPixelsPosition( 0, 0 );
		mDiffImageViewer->setPixelsSize( size );
	}

	onAutoSize();
	updateModeButton();
}

void UIDiffView::onSizeChange() {
	if ( mIsImageDiff ) {
		updateImagesPosAndSize();
		return;
	}

	if ( mViewMode == ViewMode::Unified ) {
		// An editor that wraps its content keeps the height it has, in its unit.
		if ( mHeightPolicy == SizePolicy::WrapContent )
			UISizeAxis::setPixelsWidth( mEditor, getPixelsSize().getWidth() );
		else
			mEditor->setPixelsSize( getPixelsSize() );
	} else {
		if ( mHeightPolicy == SizePolicy::WrapContent )
			UISizeAxis::setPixelsWidth( mLeftEditor,
										std::ceil( getPixelsSize().getWidth() * 0.5f ) );
		else
			mLeftEditor->setPixelsSize( std::ceil( getPixelsSize().getWidth() * 0.5f ),
										getPixelsSize().getHeight() );

		if ( mHeightPolicy == SizePolicy::WrapContent )
			UISizeAxis::setPixelsWidth( mRightEditor,
										std::floor( getPixelsSize().getWidth() * 0.5f ) );
		else
			mRightEditor->setPixelsSize( std::floor( getPixelsSize().getWidth() * 0.5f ),
										 getPixelsSize().getHeight() );

		mRightEditor->setPixelsPosition( std::floor( getPixelsSize().getWidth() * 0.5f ), 0.f );
	}

	onAutoSize();

	updateModeButton();
}

bool UIDiffView::isViewLine( size_t line ) const {
	if ( mShowCompleteView )
		return true;
	constexpr size_t context = 3;
	const size_t start = line > context ? line - context : 0;
	const size_t end = std::min( mLines.size() - 1, line + context );
	for ( size_t i = start; i <= end; ++i ) {
		const auto type = mLines[i].type;
		if ( type != DiffLineType::Common && type != DiffLineType::Header )
			return true;
	}
	return false;
}

void UIDiffView::appendEditorLine( String& text, const DiffLine& line,
								   const UICodeEditor* editor ) const {
	if ( !( line.type == DiffLineType::Added && editor == mLeftEditor ) &&
		 !( line.type == DiffLineType::Removed && editor == mRightEditor ) )
		text += line.text;
	text += '\n';
}

void UIDiffView::updateEditorsText() {
	String cleanText;
	String leftText;
	String rightText;
	mViewLines.clear();
	Int64 largestLineNum = 99999;

	for ( size_t i = 0; i < mLines.size(); ++i ) {
		const auto& line = mLines[i];
		largestLineNum = std::max( { largestLineNum, line.oldLineNum, line.newLineNum } );
		if ( mCollapsed || !isViewLine( i ) )
			continue;
		mViewLines.push_back( i );
		appendEditorLine( cleanText, line, mEditor );
		appendEditorLine( leftText, line, mLeftEditor );
		appendEditorLine( rightText, line, mRightEditor );
	}

	mEditor->getDocument().reset();
	mEditor->getDocument().textInput( cleanText );
	mLeftEditor->getDocument().reset();
	mLeftEditor->getDocument().textInput( leftText );
	mRightEditor->getDocument().reset();
	mRightEditor->getDocument().textInput( rightText );
	mEditor->getDocument().setSelection( TextPosition( 0, 0 ) );
	mLeftEditor->getDocument().setSelection( TextPosition( 0, 0 ) );
	mRightEditor->getDocument().setSelection( TextPosition( 0, 0 ) );

	if ( mSyntaxDef ) {
		mEditor->getDocument().setSyntaxDefinition( mSyntaxDef );
		mLeftEditor->getDocument().setSyntaxDefinition( mSyntaxDef );
		mRightEditor->getDocument().setSyntaxDefinition( mSyntaxDef );
	}

	const int lineNumberDigits = Math::countDigits( largestLineNum );
	mPlugin->setLineNumberDigits( mEditor, lineNumberDigits );
	mLeftPlugin->setLineNumberDigits( mLeftEditor, lineNumberDigits );
	mRightPlugin->setLineNumberDigits( mRightEditor, lineNumberDigits );
}

bool UIDiffView::loadImageDiffFromPaths( const std::string& oldFilePath,
										 const std::string& newFilePath ) {
	const bool hasOldImage = !oldFilePath.empty() && FileSystem::fileExists( oldFilePath ) &&
							 Image::isImage( oldFilePath );
	const bool hasNewImage = !newFilePath.empty() && FileSystem::fileExists( newFilePath ) &&
							 Image::isImage( newFilePath );
	if ( !hasOldImage && !hasNewImage )
		return false;

	resetImageViewers();
	mLines.clear();
	mViewLines.clear();
	mSyntaxDef.reset();
	mImageDiffOldPath = hasOldImage ? oldFilePath : "";
	mImageDiffNewPath = hasNewImage ? newFilePath : "";
	mIsImageDiff = true;

	mEditor->setVisible( false );
	mLeftEditor->setVisible( false );
	mRightEditor->setVisible( false );

	if ( !mImageDiffNewPath.empty() )
		mFileName = FileSystem::fileNameFromPath( mImageDiffNewPath );
	else
		mFileName = FileSystem::fileNameFromPath( mImageDiffOldPath );

	if ( !mImageDiffOldPath.empty() && !mImageDiffNewPath.empty() )
		mViewMode = ViewMode::SideBySide;
	else
		mViewMode = ViewMode::Unified;

	setCompleteViewToggleVisible( !mImageDiffOldPath.empty() && !mImageDiffNewPath.empty() );
	updateButtonsText();
	updateImageDiffView();
	onSizeChange();
	return true;
}

void UIDiffView::imageDisplayState( bool& displayDiffImage, bool& displayLeftImage ) {
	if ( !mIsImageDiff ) {
		displayDiffImage = displayLeftImage = false;
		return;
	}

	const bool showVisualDiff =
		!mShowCompleteView && !mImageDiffOldPath.empty() && !mImageDiffNewPath.empty();
	const bool sameDimension = imagesHaveSameDimensions( mImageDiffOldPath, mImageDiffNewPath );
	displayDiffImage = showVisualDiff && sameDimension && mViewMode == ViewMode::Unified;
	displayLeftImage =
		!displayDiffImage && !mImageDiffOldPath.empty() && mViewMode == ViewMode::SideBySide;
}

void UIDiffView::updateImageDiffView() {
	if ( !mIsImageDiff )
		return;

	bool displayDiffImage;
	bool displayLeftImage;
	imageDisplayState( displayDiffImage, displayLeftImage );

	mEditor->setVisible( false );
	mLeftEditor->setVisible( false );
	mRightEditor->setVisible( false );

	if ( mDiffImageViewer )
		mDiffImageViewer->setVisible( false );

	if ( displayLeftImage ) {
		if ( !mLeftImageViewer )
			mLeftImageViewer = createImageViewer();
		mLeftImageViewer->setVisible( true );
		if ( !mLeftImageViewer->hasImage() )
			mLeftImageViewer->loadImageAsync( mImageDiffOldPath, false, false );
	} else if ( mLeftImageViewer ) {
		mLeftImageViewer->reset();
		mLeftImageViewer->setVisible( false );
	}

	if ( displayDiffImage ) {
		if ( !mDiffImageViewer )
			mDiffImageViewer = createImageViewer();
		if ( nullptr == mSprite ) {
			Image oldImage( mImageDiffOldPath, 4 );
			Image newImage( mImageDiffNewPath, 4 );
			if ( oldImage.getPixelsPtr() && newImage.getPixelsPtr() ) {
				auto diff = oldImage.diff( newImage );
				if ( diff.diffImage )
					mSprite = setImageViewerImage( mDiffImageViewer, diff.diffImage );
			}
		}

		if ( mLeftImageViewer )
			mLeftImageViewer->setVisible( false );
		if ( mRightImageViewer )
			mRightImageViewer->setVisible( false );
		mDiffImageViewer->setVisible( true );
		return;
	}

	const std::string& displayPath =
		mImageDiffNewPath.empty() ? mImageDiffOldPath : mImageDiffNewPath;

	if ( !displayPath.empty() ) {
		if ( !mRightImageViewer )
			mRightImageViewer = createImageViewer();
		mRightImageViewer->setVisible( true );
		if ( !mRightImageViewer->hasImage() )
			mRightImageViewer->loadImageAsync( displayPath, false, false );
	} else if ( mRightImageViewer ) {
		mRightImageViewer->reset();
		mRightImageViewer->setVisible( false );
	}
}

static void computeSubLineDiffImpl( UIDiffView::DiffLine& oldLine, UIDiffView::DiffLine& newLine,
									UIDiffView::SubLineDiffAlgorithm algorithm ) {
	dtl::Diff<String::StringBaseType, String::View> diff( oldLine.text.view(),
														  newLine.text.view() );
	diff.compose();

	if ( algorithm == UIDiffView::SubLineDiffAlgorithm::SES ) {
		auto ses = diff.getSes().getSequence();
		Int64 oldIdx = 0;
		Int64 newIdx = 0;

		for ( const auto& pair : ses ) {
			switch ( pair.second.type ) {
				case dtl::SES_COMMON:
					oldIdx++;
					newIdx++;
					break;
				case dtl::SES_ADD:
					if ( !newLine.subLineChanges.empty() &&
						 newLine.subLineChanges.back().end().column() == newIdx ) {
						newLine.subLineChanges.back().setEnd( { 0, newIdx + 1 } );
					} else {
						newLine.subLineChanges.push_back( { { 0, newIdx }, { 0, newIdx + 1 } } );
					}
					newIdx++;
					break;
				case dtl::SES_DELETE:
					if ( !oldLine.subLineChanges.empty() &&
						 oldLine.subLineChanges.back().end().column() == oldIdx ) {
						oldLine.subLineChanges.back().setEnd( { 0, oldIdx + 1 } );
					} else {
						oldLine.subLineChanges.push_back( { { 0, oldIdx }, { 0, oldIdx + 1 } } );
					}
					oldIdx++;
					break;
			}
		}
	} else {
		auto lcs = diff.getLcsVec();
		Int64 oldIdx = 0;
		Int64 newIdx = 0;
		Int64 lcsIdx = 0;

		while ( oldIdx < (Int64)oldLine.text.size() || newIdx < (Int64)newLine.text.size() ) {
			if ( lcsIdx < (Int64)lcs.size() && oldIdx < (Int64)oldLine.text.size() &&
				 newIdx < (Int64)newLine.text.size() && oldLine.text[oldIdx] == lcs[lcsIdx] &&
				 newLine.text[newIdx] == lcs[lcsIdx] ) {
				oldIdx++;
				newIdx++;
				lcsIdx++;
			} else {
				if ( oldIdx < (Int64)oldLine.text.size() &&
					 ( lcsIdx == (Int64)lcs.size() || oldLine.text[oldIdx] != lcs[lcsIdx] ) ) {
					if ( !oldLine.subLineChanges.empty() &&
						 oldLine.subLineChanges.back().end().column() == oldIdx ) {
						oldLine.subLineChanges.back().setEnd( { 0, oldIdx + 1 } );
					} else {
						oldLine.subLineChanges.push_back( { { 0, oldIdx }, { 0, oldIdx + 1 } } );
					}
					oldIdx++;
				}
				if ( newIdx < (Int64)newLine.text.size() &&
					 ( lcsIdx == (Int64)lcs.size() || newLine.text[newIdx] != lcs[lcsIdx] ) ) {
					if ( !newLine.subLineChanges.empty() &&
						 newLine.subLineChanges.back().end().column() == newIdx ) {
						newLine.subLineChanges.back().setEnd( { 0, newIdx + 1 } );
					} else {
						newLine.subLineChanges.push_back( { { 0, newIdx }, { 0, newIdx + 1 } } );
					}
					newIdx++;
				}
			}
		}
	}
}

void UIDiffView::computeSubLineDiff( DiffLine& oldLine, DiffLine& newLine ) {
	computeSubLineDiffImpl( oldLine, newLine, mSubLineDiffAlgorithm );
}

static bool applySubLineDiff(
	std::vector<UIDiffView::DiffLine>& lines,
	std::function<void( UIDiffView::DiffLine&, UIDiffView::DiffLine& )> computeSubLineDiff,
	const std::shared_ptr<std::atomic_bool>& cancelled = {} ) {
	size_t i = 0;
	while ( i < lines.size() ) {
		if ( cancelled && cancelled->load( std::memory_order_relaxed ) )
			return false;
		if ( lines[i].type == UIDiffView::DiffLineType::Removed ) {
			size_t j = i;
			while ( j < lines.size() && lines[j].type == UIDiffView::DiffLineType::Removed )
				j++;
			size_t k = j;
			while ( k < lines.size() && lines[k].type == UIDiffView::DiffLineType::Added )
				k++;

			size_t numRemoved = j - i;
			size_t numAdded = k - j;
			size_t numToCompare = std::min( numRemoved, numAdded );
			for ( size_t m = 0; m < numToCompare; m++ ) {
				if ( cancelled && cancelled->load( std::memory_order_relaxed ) )
					return false;
				computeSubLineDiff( lines[i + m], lines[j + m] );
			}
			i = k;
		} else {
			i++;
		}
	}
	return true;
}

struct BinaryImagePatch {
	std::string oldPath;
	std::string newPath;
	std::string fileName;
	bool isBinary{ false };
};

static std::string stripDiffPathPrefix( std::string path ) {
	path = String::trim( path );
	if ( String::startsWith( path, "\"" ) && String::endsWith( path, "\"" ) && path.size() > 1 )
		path = path.substr( 1, path.size() - 2 );
	if ( String::startsWith( path, "a/" ) || String::startsWith( path, "b/" ) )
		path = path.substr( 2 );
	return path;
}

static bool isPatchNullFile( const std::string& path ) {
	return stripDiffPathPrefix( path ) == "/dev/null";
}

static bool isImagePath( const std::string& path ) {
	return !path.empty() && !isPatchNullFile( path ) && Image::isImageExtension( path );
}

static std::string resolveImagePatchPath( const std::string& patchPath,
										  const std::string& originalFilePath,
										  bool preferOriginalFile, const std::string& repoPath ) {
	if ( patchPath.empty() || isPatchNullFile( patchPath ) )
		return "";

	const std::string cleanPath( stripDiffPathPrefix( patchPath ) );

	if ( preferOriginalFile && !originalFilePath.empty() &&
		 Image::isImageExtension( originalFilePath ) &&
		 FileSystem::fileExists( originalFilePath ) ) {
		return originalFilePath;
	}

	if ( FileSystem::fileExists( patchPath ) )
		return patchPath;
	if ( FileSystem::fileExists( cleanPath ) )
		return cleanPath;

	if ( !repoPath.empty() ) {
		std::string fullPath = repoPath + cleanPath;
		if ( FileSystem::fileExists( fullPath ) )
			return fullPath;
	}

	if ( !originalFilePath.empty() ) {
		std::string basePath( FileSystem::fileRemoveFileName( originalFilePath ) );
		if ( !basePath.empty() ) {
			std::string path( basePath + cleanPath );
			if ( FileSystem::fileExists( path ) )
				return path;
			path = basePath + patchPath;
			if ( FileSystem::fileExists( path ) )
				return path;
		}
	}

	return "";
}

static BinaryImagePatch parseBinaryImagePatch( const std::vector<std::string>& lines,
											   const std::string& originalFilePath ) {
	BinaryImagePatch patch;

	for ( const auto& line : lines ) {
		if ( String::startsWith( line, "diff --git " ) ) {
			auto paths = String::split( line.substr( 11 ), ' ', true );
			if ( paths.size() >= 2 ) {
				patch.oldPath = paths[0];
				patch.newPath = paths[1];
			}
		} else if ( String::startsWith( line, "--- " ) ) {
			patch.oldPath = line.substr( 4 );
		} else if ( String::startsWith( line, "+++ " ) ) {
			patch.newPath = line.substr( 4 );
		} else if ( String::startsWith( line, "Binary files " ) ) {
			patch.isBinary = true;
			const size_t oldStart = sizeof( "Binary files " ) - 1;
			const size_t andPos = line.find( " and ", oldStart );
			const size_t differPos = line.rfind( " differ" );
			if ( andPos != std::string::npos && differPos != std::string::npos &&
				 andPos < differPos ) {
				patch.oldPath = line.substr( oldStart, andPos - oldStart );
				patch.newPath = line.substr( andPos + 5, differPos - andPos - 5 );
			}
		} else if ( line == "GIT binary patch" || String::startsWith( line, "literal " ) ) {
			patch.isBinary = true;
		}
	}

	if ( !patch.newPath.empty() && !isPatchNullFile( patch.newPath ) )
		patch.fileName = FileSystem::fileNameFromPath( stripDiffPathPrefix( patch.newPath ) );
	else if ( !patch.oldPath.empty() && !isPatchNullFile( patch.oldPath ) )
		patch.fileName = FileSystem::fileNameFromPath( stripDiffPathPrefix( patch.oldPath ) );
	else if ( !originalFilePath.empty() )
		patch.fileName = FileSystem::fileNameFromPath( originalFilePath );

	if ( !patch.isBinary && ( isImagePath( patch.oldPath ) || isImagePath( patch.newPath ) ) ) {
		for ( const auto& line : lines ) {
			if ( String::startsWith( line, "Binary " ) || line == "GIT binary patch" ) {
				patch.isBinary = true;
				break;
			}
		}
	}

	if ( patch.isBinary && !isImagePath( patch.oldPath ) && !isImagePath( patch.newPath ) &&
		 !Image::isImageExtension( originalFilePath ) ) {
		patch.isBinary = false;
	}

	return patch;
}

UIDiffView::PreparedPatch
UIDiffView::preparePatch( const std::string& patchText, const std::string& originalFilePath,
						  SubLineDiffAlgorithm algorithm,
						  const std::shared_ptr<std::atomic_bool>& cancelled ) {
	PreparedPatch prepared;
	auto lines = String::split( patchText, '\n', true );
	if ( cancelled && cancelled->load( std::memory_order_relaxed ) )
		return prepared;

	std::string fileText;
	std::vector<std::string> fileLines;
	if ( !originalFilePath.empty() && FileSystem::fileExists( originalFilePath ) ) {
		FileSystem::fileGet( originalFilePath, fileText );
		fileLines = String::split( fileText, '\n', true );
		prepared.hasCompleteFile = true;
	}

	Int64 oldLineNum = 0;
	Int64 newLineNum = 0;
	Int64 expectedOldLineNum = 1;
	Int64 expectedNewLineNum = 1;
	std::string filename;

	auto imagePatch = parseBinaryImagePatch( lines, originalFilePath );
	prepared.isBinaryImage = imagePatch.isBinary;
	prepared.binaryOldPath = std::move( imagePatch.oldPath );
	prepared.binaryNewPath = std::move( imagePatch.newPath );
	prepared.binaryFileName = std::move( imagePatch.fileName );
	prepared.lines.reserve( lines.size() + fileLines.size() );

	for ( size_t lineIdx = 0; lineIdx < lines.size(); ++lineIdx ) {
		if ( ( lineIdx & 0xFF ) == 0 && cancelled && cancelled->load( std::memory_order_relaxed ) )
			return PreparedPatch{};
		const auto& line = lines[lineIdx];
		if ( String::startsWith( line, "diff " ) || String::startsWith( line, "index " ) ||
			 String::startsWith( line, "--- " ) || String::startsWith( line, "+++ " ) ) {
			if ( String::startsWith( line, "+++ " ) ) {
				filename = line.substr( 4 );
				if ( String::startsWith( filename, "b/" ) )
					filename = filename.substr( 2 );
				filename = String::trim( filename );
			}
			continue;
		}

		if ( String::startsWith( line, "@@ " ) ) {
			size_t minusPos = line.find( "-" );
			size_t plusPos = line.find( "+" );
			if ( minusPos != std::string::npos && plusPos != std::string::npos ) {
				auto parseLineNumber = [&line]( size_t start, size_t end, Int64& lineNumber ) {
					if ( end == std::string::npos || end <= start )
						return false;
					Int64 parsedLineNumber;
					if ( !String::fromString( parsedLineNumber, std::string_view{ line }.substr(
																	start, end - start ) ) )
						return false;
					lineNumber = parsedLineNumber - 1;
					return true;
				};
				size_t commaPos = line.find( ",", minusPos );
				size_t spacePos = line.find( " ", minusPos );
				if ( commaPos != std::string::npos && commaPos < spacePos ) {
					parseLineNumber( minusPos + 1, commaPos, oldLineNum );
				} else if ( spacePos != std::string::npos ) {
					parseLineNumber( minusPos + 1, spacePos, oldLineNum );
				}

				commaPos = line.find( ",", plusPos );
				spacePos = line.find( " ", plusPos );
				if ( commaPos != std::string::npos && commaPos < spacePos ) {
					parseLineNumber( plusPos + 1, commaPos, newLineNum );
				} else if ( spacePos != std::string::npos ) {
					parseLineNumber( plusPos + 1, spacePos, newLineNum );
				}

				if ( prepared.hasCompleteFile ) {
					while ( expectedNewLineNum < newLineNum + 1 &&
							expectedNewLineNum <= (Int64)fileLines.size() ) {
						DiffLine dline;
						dline.type = DiffLineType::Common;
						dline.text = fileLines[expectedNewLineNum - 1];
						dline.oldLineNum = expectedOldLineNum++;
						dline.newLineNum = expectedNewLineNum++;
						prepared.lines.push_back( std::move( dline ) );
					}
				}
				expectedOldLineNum = oldLineNum + 1;
				expectedNewLineNum = newLineNum + 1;
			}
			continue;
		}

		DiffLine dline;
		dline.text = line;

		if ( String::startsWith( line, "+" ) ) {
			dline.type = DiffLineType::Added;
			dline.text = line.substr( 1 );
			dline.newLineNum = ++newLineNum;
			expectedNewLineNum = newLineNum + 1;
		} else if ( String::startsWith( line, "-" ) ) {
			dline.type = DiffLineType::Removed;
			dline.text = line.substr( 1 );
			dline.oldLineNum = ++oldLineNum;
			expectedOldLineNum = oldLineNum + 1;
		} else if ( String::startsWith( line, " " ) ) {
			dline.type = DiffLineType::Common;
			dline.text = line.substr( 1 );
			dline.oldLineNum = ++oldLineNum;
			dline.newLineNum = ++newLineNum;
			expectedOldLineNum = oldLineNum + 1;
			expectedNewLineNum = newLineNum + 1;
		} else {
			dline.type = DiffLineType::Common;
			dline.oldLineNum = ++oldLineNum;
			dline.newLineNum = ++newLineNum;
			expectedOldLineNum = oldLineNum + 1;
			expectedNewLineNum = newLineNum + 1;
		}

		prepared.lines.push_back( std::move( dline ) );
	}

	if ( prepared.hasCompleteFile ) {
		while ( expectedNewLineNum <= (Int64)fileLines.size() ) {
			if ( ( expectedNewLineNum & 0xFF ) == 0 && cancelled &&
				 cancelled->load( std::memory_order_relaxed ) )
				return PreparedPatch{};
			DiffLine dline;
			dline.type = DiffLineType::Common;
			dline.text = fileLines[expectedNewLineNum - 1];
			dline.oldLineNum = expectedOldLineNum++;
			dline.newLineNum = expectedNewLineNum++;
			prepared.lines.push_back( std::move( dline ) );
		}
	}

	if ( !applySubLineDiff(
			 prepared.lines,
			 [algorithm]( DiffLine& oldLine, DiffLine& newLine ) {
				 computeSubLineDiffImpl( oldLine, newLine, algorithm );
			 },
			 cancelled ) )
		return PreparedPatch{};

	prepared.filename = std::move( filename );
	return prepared;
}

std::shared_ptr<UIDiffView::PreparedMultiFileDiff>
UIDiffView::prepareMultiFileDiff( const std::string& patchText,
								  const std::shared_ptr<std::atomic_bool>& cancelled ) {
	if ( cancelled && cancelled->load( std::memory_order_relaxed ) )
		return {};

	auto diffs = splitDiff( patchText );
	auto prepared = std::make_shared<PreparedMultiFileDiff>();
	prepared->patches.reserve( diffs.size() );
	for ( const auto& diff : diffs ) {
		if ( cancelled && cancelled->load( std::memory_order_relaxed ) )
			return {};
		auto patch = preparePatch( diff, "", SubLineDiffAlgorithm::LCS, cancelled );
		for ( const auto& line : patch.lines ) {
			prepared->addedLines += line.type == DiffLineType::Added;
			prepared->removedLines += line.type == DiffLineType::Removed;
		}
		prepared->patches.emplace_back( std::move( patch ) );
	}

	if ( cancelled && cancelled->load( std::memory_order_relaxed ) )
		return {};
	return prepared;
}

void UIDiffView::loadPreparedPatch( PreparedPatch&& patch, const std::string& originalFilePath,
									const std::string& oldFilePath, const std::string& repoPath ) {
	resetToTextDiffView();
	mLines.clear();

	if ( patch.isBinaryImage ) {
		std::string oldImagePath( oldFilePath );
		if ( oldImagePath.empty() ) {
			oldImagePath =
				resolveImagePatchPath( patch.binaryOldPath, originalFilePath, false, repoPath );
		}
		std::string newImagePath(
			resolveImagePatchPath( patch.binaryNewPath, originalFilePath, true, repoPath ) );
		if ( oldImagePath == newImagePath )
			oldImagePath.clear();

		if ( loadImageDiffFromPaths( oldImagePath, newImagePath ) ) {
			if ( !patch.binaryFileName.empty() )
				mFileName = String::fromUtf8( patch.binaryFileName );
			updateFileHeaderInfo();
			return;
		}
	}

	mLines = std::move( patch.lines );
	setCompleteViewToggleVisible( patch.hasCompleteFile );

	if ( !patch.filename.empty() ) {
		auto def = SyntaxDefinitionManager::instance()->getByExtension( patch.filename );
		mSyntaxDef =
			SyntaxDefinitionManager::instance()->getLanguageDefinition( def.getLanguageIndex() );
		mFileName = String::fromUtf8( patch.filename );
	}
	updateFileHeaderInfo();

	updateEditorsText();
	updateButtonsText();
	onSizeChange();
}

void UIDiffView::loadFromPatch( const std::string& patchText, const std::string& originalFilePath,
								const std::string& oldFilePath, const std::string& repoPath ) {
	loadPreparedPatch( preparePatch( patchText, originalFilePath, mSubLineDiffAlgorithm, {} ),
					   originalFilePath, oldFilePath, repoPath );
}

void UIDiffView::loadFromStrings( const std::string& oldText, const std::string& newText,
								  const std::string& originalFilePath ) {
	resetToTextDiffView();
	mLines.clear();

	std::vector<std::string> leftLines = String::split( oldText, '\n', true );
	std::vector<std::string> rightLines = String::split( newText, '\n', true );

	dtl::Diff<std::string> diff( leftLines, rightLines );
	diff.compose();
	auto ranges = diff.getSes().getSequence();

	size_t leftIndex = 0;
	size_t rightIndex = 0;

	for ( auto& pair : ranges ) {
		DiffLine dline;
		dline.text = pair.first;
		switch ( pair.second.type ) {
			case dtl::SES_COMMON:
				dline.type = DiffLineType::Common;
				dline.oldLineNum = ++leftIndex;
				dline.newLineNum = ++rightIndex;
				break;
			case dtl::SES_ADD:
				dline.type = DiffLineType::Added;
				dline.newLineNum = ++rightIndex;
				break;
			case dtl::SES_DELETE:
				dline.type = DiffLineType::Removed;
				dline.oldLineNum = ++leftIndex;
				break;
		}
		mLines.push_back( dline );
	}

	applySubLineDiff( mLines, [this]( DiffLine& oldLine, DiffLine& newLine ) {
		computeSubLineDiff( oldLine, newLine );
	} );

	if ( !originalFilePath.empty() ) {
		auto def = SyntaxDefinitionManager::instance()->getByExtension( originalFilePath );
		mSyntaxDef =
			SyntaxDefinitionManager::instance()->getLanguageDefinition( def.getLanguageIndex() );
		mFileName = FileSystem::fileNameFromPath( originalFilePath );
	}
	updateFileHeaderInfo();

	updateEditorsText();
	updateButtonsText();
	onSizeChange();
}

void UIDiffView::loadFromFile( const std::string& oldFilePath, const std::string& newFilePath ) {
	if ( ( oldFilePath.empty() || Image::isImageExtension( oldFilePath ) ) &&
		 ( newFilePath.empty() || Image::isImageExtension( newFilePath ) ) &&
		 loadImageDiffFromPaths( oldFilePath, newFilePath ) ) {
		return;
	}

	resetToTextDiffView();
	std::string oldText, newText;
	FileSystem::fileGet( oldFilePath, oldText );
	FileSystem::fileGet( newFilePath, newText );

	auto def = SyntaxDefinitionManager::instance()->getByExtension( newFilePath );
	mSyntaxDef =
		SyntaxDefinitionManager::instance()->getLanguageDefinition( def.getLanguageIndex() );
	mEditor->getDocument().setSyntaxDefinition( def );
	mLeftEditor->getDocument().setSyntaxDefinition( def );
	mRightEditor->getDocument().setSyntaxDefinition( def );
	mFileName = FileSystem::fileNameFromPath( newFilePath );

	loadFromStrings( oldText, newText );
}

void UIDiffView::updateButtonsVisibility() {
	bool findReplaceVisible{ false };
	for ( const auto* editor : { mEditor, mLeftEditor, mRightEditor } ) {
		const auto* findReplace = editor->getFindReplace();
		if ( editor->isVisible() && findReplace && findReplace->isVisible() ) {
			findReplaceVisible = true;
			break;
		}
	}
	mModeToggle->setVisible( mViewModeToggleVisible && !findReplaceVisible );
	mCompleteViewToggle->setVisible( mCompleteViewToggleVisible && !findReplaceVisible &&
									 !mIsImageDiff );
}

void UIDiffView::updateButtonsText() {
	mModeToggle->setText( i18n( "diffview_side_by_side", "Side by Side" ) );
	mModeToggle->setSelected( mViewMode != ViewMode::Unified );
	mCompleteViewToggle->setText( i18n( "diffview_compact", "Compact" ) );
	mCompleteViewToggle->setSelected( !mShowCompleteView );
	updateButtonsVisibility();
}

void UIDiffView::setSyntaxColorScheme( const SyntaxColorScheme& colorScheme ) {
	mEditor->setColorScheme( colorScheme );
	mLeftEditor->setColorScheme( colorScheme );
	mRightEditor->setColorScheme( colorScheme );
}

void UIDiffView::setCollapsed( bool collapsed ) {
	if ( mCollapsed == collapsed )
		return;
	mCollapsed = collapsed;
	updateEditorsText();
	onSizeChange();
}

void UIDiffView::setHeadersVisible( bool visible ) {
	if ( visible == mHeadersVisible )
		return;
	mHeadersVisible = visible;
	mPlugin->registerUpdate( mEditor );
	mLeftPlugin->registerUpdate( mLeftEditor );
	mRightPlugin->registerUpdate( mRightEditor );
	updateModeButton();
}

void UIDiffView::setInteractiveFileHeader( bool enabled ) {
	if ( enabled == mInteractiveFileHeader )
		return;
	mInteractiveFileHeader = enabled;
	mPlugin->registerUpdate( mEditor );
	mLeftPlugin->registerUpdate( mLeftEditor );
	mRightPlugin->registerUpdate( mRightEditor );
	mEditor->invalidateDraw();
	mLeftEditor->invalidateDraw();
	mRightEditor->invalidateDraw();
}

void UIDiffView::updateFileHeaderInfo() {
	const std::string fileName( mFileName.toUtf8() );
	mFileDisplayName = String::fromUtf8( FileSystem::fileNameFromPath( fileName ) );
	mFileDisplayPath = String::fromUtf8( FileSystem::fileRemoveFileName( fileName ) );

	std::size_t added = 0;
	std::size_t removed = 0;
	for ( const auto& line : mLines ) {
		added += line.type == DiffLineType::Added;
		removed += line.type == DiffLineType::Removed;
	}
	mAddedLinesText = String::format( "+ %zu", added );
	mRemovedLinesText = String::format( "- %zu", removed );
}

Uint32 UIDiffView::onKeyDown( const KeyEvent& event ) {
	auto editor = mViewMode == ViewMode::Unified ? mEditor : mRightEditor;

	const auto moveLinesOffset = [editor]( int numLines ) {
		Int64 curLine = static_cast<Int64>( editor->getVisibleLineRange().first );
		Int64 line = curLine + numLines;
		editor->scrollToVisibleIndex(
			std::clamp( line, (Int64)0, (Int64)editor->getTotalVisibleLines() ), false, true );
	};

	if ( !event.getSanitizedMod() ) {
		if ( event.getKeyCode() == KEY_PAGEDOWN ) {
			moveLinesOffset( editor->getViewPortLineCount().y );
		} else if ( event.getKeyCode() == KEY_PAGEUP ) {
			moveLinesOffset( -editor->getViewPortLineCount().y );
		} else if ( event.getKeyCode() == KEY_DOWN ) {
			moveLinesOffset( 1 );
		} else if ( event.getKeyCode() == KEY_UP ) {
			moveLinesOffset( -1 );
		} else if ( event.getKeyCode() == KEY_HOME ) {
			editor->scrollToVisibleIndex( 0, false, true );
		} else if ( event.getKeyCode() == KEY_END ) {
			editor->scrollToVisibleIndex( (Int64)editor->getTotalVisibleLines(), false, true );
		}
	}

	return UIWidget::onKeyDown( event );
}

}}} // namespace EE::UI::Tools
