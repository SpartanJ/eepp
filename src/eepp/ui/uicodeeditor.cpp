#include "eepp/ui/uistyle.hpp"
#include "primaryselection.hpp"
#include <algorithm>
#include <cmath>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/resourcescope.hpp>
#include <eepp/scene/actions/close.hpp>
#include <eepp/scene/actions/scale.hpp>
#include <eepp/scene/actions/sequence.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/luapattern.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/tools/uicolorpicker.hpp>
#include <eepp/ui/tools/uidocfindreplace.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uieventdispatcher.hpp>
#include <eepp/ui/uiicon.hpp>
#include <eepp/ui/uiloader.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

using namespace EE::UI::Tools;

namespace EE { namespace UI {

UICodeEditor* UICodeEditor::New() {
	return eeNew( UICodeEditor, ( true, true ) );
}

UICodeEditor* UICodeEditor::NewWithTag( const std::string& tag,
										const bool& autoRegisterBaseCommands,
										const bool& autoRegisterBaseKeybindings ) {
	return eeNew( UICodeEditor, ( tag, autoRegisterBaseCommands, autoRegisterBaseKeybindings ) );
}

UICodeEditor* UICodeEditor::NewOpt( const bool& autoRegisterBaseCommands,
									const bool& autoRegisterBaseKeybindings ) {
	return eeNew( UICodeEditor, ( autoRegisterBaseCommands, autoRegisterBaseKeybindings ) );
}

static KeyBindings::ShortcutMap createDefaultCodeEditorKeybindings() {
	return {
		{ { KEY_BACKSPACE, KeyMod::getDefaultModifier() }, "delete-to-previous-word" },
		{ { KEY_BACKSPACE, KEYMOD_SHIFT }, "delete-to-previous-char" },
		{ { KEY_BACKSPACE, 0 }, "delete-to-previous-char" },
		{ { KEY_DELETE, KeyMod::getDefaultModifier() }, "delete-to-next-word" },
		{ { KEY_DELETE, KEYMOD_SHIFT }, "delete-current-line" },
		{ { KEY_DELETE, 0 }, "delete-to-next-char" },
		{ { KEY_KP_ENTER, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "new-line-above" },
		{ { KEY_RETURN, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "new-line-above" },
		{ { KEY_KP_ENTER, KeyMod::getDefaultModifier() }, "new-line" },
		{ { KEY_RETURN, KeyMod::getDefaultModifier() }, "new-line" },
		{ { KEY_KP_ENTER, KEYMOD_SHIFT }, "new-line" },
		{ { KEY_RETURN, KEYMOD_SHIFT }, "new-line" },
		{ { KEY_KP_ENTER, 0 }, "new-line" },
		{ { KEY_RETURN, 0 }, "new-line" },
		{ { KEY_UP, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "move-lines-up" },
		{ { KEY_UP, KeyMod::getDefaultModifier() }, "move-scroll-up" },
		{ { KEY_PAGEUP, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "jump-lines-up" },
		{ { KEY_UP, KEYMOD_SHIFT }, "select-to-previous-line" },
		{ { KEY_UP, 0 }, "move-to-previous-line" },
		{ { KEY_DOWN, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "move-lines-down" },
		{ { KEY_DOWN, KeyMod::getDefaultModifier() }, "move-scroll-down" },
		{ { KEY_PAGEDOWN, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "jump-lines-down" },
		{ { KEY_DOWN, KEYMOD_SHIFT }, "select-to-next-line" },
		{ { KEY_DOWN, 0 }, "move-to-next-line" },
		{ { KEY_LEFT, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-to-previous-word" },
		{ { KEY_LEFT, KeyMod::getDefaultModifier() }, "move-to-previous-word" },
		{ { KEY_LEFT, KEYMOD_SHIFT }, "select-to-previous-char" },
		{ { KEY_LEFT, 0 }, "move-to-previous-char" },
		{ { KEY_RIGHT, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-to-next-word" },
		{ { KEY_RIGHT, KeyMod::getDefaultModifier() }, "move-to-next-word" },
		{ { KEY_RIGHT, KEYMOD_SHIFT }, "select-to-next-char" },
		{ { KEY_RIGHT, 0 }, "move-to-next-char" },
		{ { KEY_Z, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "redo" },
		{ { KEY_HOME, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-to-start-of-doc" },
		{ { KEY_HOME, KEYMOD_SHIFT }, "select-to-start-of-content" },
		{ { KEY_HOME, KeyMod::getDefaultModifier() }, "move-to-start-of-doc" },
		{ { KEY_HOME, 0 }, "move-to-start-of-content" },
		{ { KEY_END, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-to-end-of-doc" },
		{ { KEY_END, KEYMOD_SHIFT }, "select-to-end-of-line" },
		{ { KEY_END, KeyMod::getDefaultModifier() }, "move-to-end-of-doc" },
		{ { KEY_END, 0 }, "move-to-end-of-line" },
		{ { KEY_PAGEUP, KeyMod::getDefaultModifier() }, "move-to-previous-page" },
		{ { KEY_PAGEUP, KEYMOD_SHIFT }, "select-to-previous-page" },
		{ { KEY_PAGEUP, 0 }, "move-to-previous-page" },
		{ { KEY_PAGEDOWN, KeyMod::getDefaultModifier() }, "move-to-next-page" },
		{ { KEY_PAGEDOWN, KEYMOD_SHIFT }, "select-to-next-page" },
		{ { KEY_PAGEDOWN, 0 }, "move-to-next-page" },
		{ { KEY_Y, KeyMod::getDefaultModifier() }, "redo" },
		{ { KEY_Z, KeyMod::getDefaultModifier() }, "undo" },
		{ { KEY_TAB, KEYMOD_SHIFT }, "unindent" },
		{ { KEY_TAB, 0 }, "indent" },
		{ { KEY_C, KeyMod::getDefaultModifier() }, "copy" },
		{ { KEY_X, KeyMod::getDefaultModifier() }, "cut" },
		{ { KEY_V, KeyMod::getDefaultModifier() }, "paste" },
		{ { KEY_INSERT, KEYMOD_SHIFT }, "paste" },
		{ { KEY_A, KeyMod::getDefaultModifier() }, "select-all" },
		{ { KEY_PLUS, KeyMod::getDefaultModifier() }, "font-size-grow" },
		{ { KEY_KP_PLUS, KeyMod::getDefaultModifier() }, "font-size-grow" },
		{ { KEY_MINUS, KeyMod::getDefaultModifier() }, "font-size-shrink" },
		{ { KEY_KP_MINUS, KeyMod::getDefaultModifier() }, "font-size-shrink" },
		{ { KEY_0, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "font-size-reset" },
		{ { KEY_KP_DIVIDE, KeyMod::getDefaultModifier() }, "toggle-line-comments" },
		{ { KEY_KP_DIVIDE, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "toggle-block-comments" },
		{ { KEY_UP, KEYMOD_CTRL | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "selection-to-upper" },
		{ { KEY_DOWN, KEYMOD_CTRL | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "selection-to-lower" },
		{ { KEY_F, KeyMod::getDefaultModifier() }, "find-replace" },
		{ { KEY_D, KeyMod::getDefaultModifier() }, "select-word" },
		{ { KEY_D, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-all-words" },
		{ { KEY_UP, KeyMod::getDefaultSecondaryModifier() }, "add-cursor-above" },
		{ { KEY_DOWN, KeyMod::getDefaultSecondaryModifier() }, "add-cursor-below" },
		{ { KEY_ESCAPE }, "reset-cursor" },
		{ { KEY_U, KeyMod::getDefaultModifier() }, "cursor-undo" },
		{ { KEY_A, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-all-matches" },
		{ { KEY_APPLICATION }, "open-context-menu" },
	};
}

std::shared_ptr<const KeyBindings> UICodeEditor::getDefaultKeybindings() {
	struct Cache {
		Mutex mutex;
		Uint32 defaultModifier{ 0 };
		Uint32 secondaryModifier{ 0 };
		std::shared_ptr<const KeyBindings> bindings;
	};
	static Cache cache;

	const Uint32 defaultModifier = KeyMod::getDefaultModifier();
	const Uint32 secondaryModifier = KeyMod::getDefaultSecondaryModifier();
	Lock lock( cache.mutex );
	if ( !cache.bindings || cache.defaultModifier != defaultModifier ||
		 cache.secondaryModifier != secondaryModifier ) {
		auto bindings = std::make_shared<KeyBindings>( nullptr );
		bindings->addKeybinds( createDefaultCodeEditorKeybindings() );
		cache.bindings = std::move( bindings );
		cache.defaultModifier = defaultModifier;
		cache.secondaryModifier = secondaryModifier;
	}
	return cache.bindings;
}

const MouseBindings::ShortcutMap UICodeEditor::getDefaultMousebindings() {
	return { { { MouseAction::Down, EE_BUTTON_LMASK, KeyMod::getDefaultModifier() },
			   "add-cursor-at-mouse-position" },
			 { { MouseAction::Down, EE_BUTTON_LMASK,
				 KEYMOD_SHIFT | KeyMod::getDefaultSecondaryModifier() },
			   "add-cursors-from-current-to-mouse-position" } };
}

UICodeEditor::UICodeEditor( const std::string& elementTag, const bool& autoRegisterBaseCommands,
							const bool& autoRegisterBaseKeybindings ) :
	UITouchDraggableWidget( elementTag ),
	mFont( getUISceneNode()->getResourceScope()->findFont( "monospace" ).get() ),
	mDoc( std::make_shared<TextDocument>() ),
	mAsyncLifetime( this, this ),
	mAutoRegisterBaseCommands( autoRegisterBaseCommands ),
	mDocView( mDoc, mFontStyleConfig,
			  { .textHints = TextHints::NoKerning, .tabStops = mTabStops } ),
	mBlinkTime( Seconds( 0.5f ) ),
	mFoldsRefreshTime( Seconds( 2.f ) ),
	mTabWidth( 4 ),
	mMouseWheelScroll( 50 ),
	mFontSize( mFontStyleConfig.getFontCharacterSize() ),
	mLineNumberPaddingLeft( PixelDensity::dpToPx( 6 ) ),
	mLineNumberPaddingRight( PixelDensity::dpToPx( 6 ) ),
	mFoldRegionWidth( PixelDensity::dpToPx( DefaultFoldRegionWidthDp ) ),
	mPreviewColor( Color::Transparent ),
	mKeyBindings( getInput() ),
	mFindLongestLineWidthUpdateFrequency( Seconds( 1 ) ) {
	mWidthPolicy = SizePolicy::Fixed;
	mHeightPolicy = SizePolicy::Fixed;
	mFlags |= UI_TAB_FOCUSABLE | UI_TAB_STOP | UI_OWNS_CHILDREN_POSITION | UI_SCROLLABLE;
	setTextSelection( true );
	setColorScheme( SyntaxColorScheme::getDefaultDark() );
	refreshTag();
	mDocView.setOnVisibleLineCountChange( [this] {
		onAutoSize();
		sendCommonEvent( Event::OnVisibleLinesCountChange );
	} );
	mDocView.setOnFoldUnfoldCb(
		[this]( auto, auto ) { sendCommonEvent( Event::OnFoldUnfoldRange ); } );
	mVScrollBar = UIScrollBar::NewVertical();
	mVScrollBar->setParent( this );
	mVScrollBar->on( Event::OnSizeChange, [this]( const Event* ) { updateScrollBar(); } );
	mVScrollBar->on( Event::OnValueChange, [this]( const Event* ) {
		setScrollY( mVScrollBar->getValue() * getMaxScroll().y, false );
	} );

	mHScrollBar = UIScrollBar::NewHorizontal();
	mHScrollBar->setParent( this );
	mHScrollBar->on( Event::OnSizeChange, [this]( const Event* ) { updateScrollBar(); } );
	mHScrollBar->on( Event::OnValueChange, [this]( const Event* ) {
		setScrollX( mHScrollBar->getValue() * getMaxScroll().x, false );
	} );

	mFontStyleConfig.Font = mFont;

	auto* themeManager = getUISceneNode()->getUIThemeManager();
	// Match UITextView's scene-local default and whole-pixel character size.
	setBaseFontSize( static_cast<Uint32>( themeManager->getDefaultFontSize() ) );
	mMenuIconSize = getCharacterSize();

	setClipType( ClipType::ContentBox );
	mDoc->registerClient( this );
	subscribeScheduledUpdate();

	if ( mAutoRegisterBaseCommands )
		registerCommands();
	if ( autoRegisterBaseKeybindings )
		registerKeybindings();
}

UICodeEditor::UICodeEditor( const bool& autoRegisterBaseCommands,
							const bool& autoRegisterBaseKeybindings ) :
	UICodeEditor( "codeeditor", autoRegisterBaseCommands, autoRegisterBaseKeybindings ) {}

static bool hasStableScrollAnchor( const UICodeEditor* editor ) {
	if ( !editor || !editor->hasDocument() || editor->getDocument().isLoading() )
		return false;
	const auto& view = editor->getDocumentView();
	return !view.isPendingReconstruction() && view.getVisibleLinesCount() > 0;
}

struct EditorScrollAnchor {
	TextPosition position;
	Float fraction;
};

static std::optional<EditorScrollAnchor> captureScrollAnchor( const UICodeEditor* editor ) {
	// Hidden wrapped editors may not have a width or a visible-line cache yet.
	if ( !hasStableScrollAnchor( editor ) )
		return std::nullopt;
	const Float lineHeight = editor->getLineHeight();
	if ( lineHeight <= 0.f )
		return std::nullopt;
	const Float top = editor->getScroll().y / lineHeight;
	const Float topLine = std::floor( top );
	return EditorScrollAnchor{
		editor->getDocumentView().getVisibleIndexPosition(
			static_cast<Doc::VisibleIndex>( static_cast<Int64>( topLine ) ) ),
		top - topLine };
}

static void restoreScrollAnchor( UICodeEditor* editor, const EditorScrollAnchor& anchor,
								 Float horizontal ) {
	// Font and layout changes can invalidate a previously available view.
	if ( !hasStableScrollAnchor( editor ) )
		return;
	const auto& view = editor->getDocumentView();
	const auto range = view.getVisibleLineRange( anchor.position );
	if ( range.visibleIndex != Doc::VisibleIndex::invalid ) {
		const Float height = editor->getLineHeight();
		editor->setScroll(
			{ horizontal, static_cast<Float>( view.getLineYOffset( range.visibleIndex, height ) ) +
							  anchor.fraction * height },
			false );
	}
}

void UICodeEditor::onBeforePixelDensityReflow( UIDensityReflow& reflow ) {
	UITouchDraggableWidget::onBeforePixelDensityReflow( reflow );
	const auto anchor = captureScrollAnchor( this );
	if ( !anchor )
		return;
	reflow.restoreAfterLayout(
		[this, anchor = *anchor, horizontal = getScroll().x]( const UIDensityReflow& reflow ) {
			restoreScrollAnchor( this, anchor,
								 horizontal * reflow.getNewDensity() / reflow.getOldDensity() );
		} );
}

void UICodeEditor::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UITouchDraggableWidget::onPixelDensityChange( oldDensity, newDensity );
	mLineNumberPaddingLeft *= newDensity / oldDensity;
	mLineNumberPaddingRight *= newDensity / oldDensity;
	mFoldRegionWidth = PixelDensity::dpToPx( DefaultFoldRegionWidthDp );
	const Float baseSize = resolveFontSize( mFontSizeSource, newDensity, mFontSize );
	if ( getFontSize() == mFontSize ) {
		setBaseFontSize( baseSize );
	} else {
		const Float zoomedSize = getFontSize() * ( newDensity / oldDensity );
		mFontSize = baseSize;
		setInternalFontSize( zoomedSize );
	}
}

UICodeEditor::~UICodeEditor() {
	PrimarySelection::cancel( this );
	mAsyncLifetime.invalidate();

	if ( getUISceneNode()->hasThreadPool() ) {
		Uint64 tag = reinterpret_cast<Uint64>( this );
		getUISceneNode()->getThreadPool()->removeWithTag( tag );
	}

	if ( mCurrentMenu ) {
		mCurrentMenu->clearEventListener();
		mCurrentMenu = nullptr;
	}

	for ( auto& plugin : mPlugins )
		plugin->onUnregister( this );

	// Remember to stop all the async find jobs
	mDoc->stopActiveFindAll();

	mDocView.setDocument( nullptr );
	std::size_t clientsOfTypeCount = mDoc->clientOfTypeCount( TextDocument::Client::Type::Core );
	long useCount = mDoc.use_count();

	if ( clientsOfTypeCount == 1 || useCount == 1 ) {
		getUISceneNode()->removeActionsByTag( mTagFoldRange );

		DocEvent event( this, mDoc.get(), Event::OnDocumentClosed );
		sendEvent( &event );
		mDoc->unregisterClient( this );

		if ( useCount == 1 )
			mDoc.reset();
	} else {
		mDoc->unregisterClient( this );
	}
}

Uint32 UICodeEditor::getType() const {
	return UI_TYPE_CODEEDITOR;
}

bool UICodeEditor::isType( const Uint32& type ) const {
	return type == UICodeEditor::getType() || UITouchDraggableWidget::isType( type );
}

void UICodeEditor::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );
	setThemeSkin( Theme, "codeeditor" );
}

void UICodeEditor::draw() {
	if ( !mVisible || mAlpha == 0 )
		return;

	UIWidget::draw();

	if ( mFont == NULL )
		return;

	if ( mDisplayLoaderIfDocumentLoading && mDoc->isLoading() ) {
		UILoader* loader = getLoader();
		loader->setParent( this );
		loader->setVisible( true );
		loader->setEnabled( false );
		loader->setPixelsSize( getPixelsSize() );
	} else if ( mLoader != nullptr && !mDoc->isLoading() && mLoader->isVisible() ) {
		mLoader->setVisible( false );
	}

	if ( mDoc->isLoading() || mSize.getWidth() == 0 )
		return;

	bool needsClipping = mPaddingPx != Rectf::Zero;
	if ( isClipped() && needsClipping ) {
		clipSmartEnable( mScreenPos.x + mPaddingPx.Left, mScreenPos.y + mPaddingPx.Top,
						 editorWidth(), editorHeight() );
	}

	if ( mDirtyEditor )
		updateEditor();

	if ( mDocView.isPendingReconstruction() )
		mDocView.invalidateCache();

	Color col;
	auto lineRange = getDocumentLineRange();
	auto visibleLineRange = getVisibleLineRange();
	Float charSize = getCharacterSize();
	Float lineHeight = getLineHeight();
	int lineNumberDigits = getLineNumberDigits();
	Vector2f screenStart( getScreenStart() );
	Vector2f startScroll( getScreenScroll() );
	Vector2f start( startScroll + mScroll );
	Primitives primitives;
	TextPosition cursor( mDoc->getSelection().start() );

	for ( auto& plugin : mPlugins )
		plugin->preDraw( this, startScroll, lineHeight, cursor );

	if ( !mLocked && mHighlightCurrentLine ) {
		for ( const auto& sel : mDoc->getSelections() ) {
			if ( mDocView.isFolded( sel.start().line(), true ) )
				continue;
			primitives.setColor( Color( mCurrentLineBackgroundColor ).blendAlpha( mAlpha ) );
			Float height = 1;
			if ( mDocView.isWrappedLine( sel.start().line() ) )
				height = mDocView.getVisibleLineInfo( sel.start().line() ).visualLines.size();
			primitives.drawRectangle(
				Rectf( Vector2f( startScroll.x + mScroll.x,
								 startScroll.y +
									 mDocView.getLineYOffset( sel.start().line(), lineHeight ) ),
					   Sizef( mSize.getWidth(), lineHeight * height ) ) );
		}
	}

	if ( mLineBreakingColumn || !mColumnRulers.empty() ) {
		primitives.setColor( Color( mLineBreakColumnColor ).blendAlpha( mAlpha ) );
		const auto drawRuler = [&]( Uint32 column ) {
			const Float x = startScroll.x + getGlyphWidth() * column;
			if ( x >= start.x && x < screenStart.x + editorWidth() ) {
				// Keep rulers on whole pixels regardless of GPU line smoothing.
				primitives.drawRectangle( Rectf( { x, start.y }, { 1.f, editorHeight() } ).round() );
			}
		};
		if ( mLineBreakingColumn )
			drawRuler( mLineBreakingColumn );
		for ( const auto column : mColumnRulers ) {
			if ( column != mLineBreakingColumn )
				drawRuler( column );
		}
	}

	if ( mHighlightMatchingBracket ) {
		drawMatchingBrackets( startScroll, lineHeight );
	}

	if ( mHighlightTextRange.isValid() && mHighlightTextRange.hasSelection() ) {
		drawTextRange( mHighlightTextRange, lineRange, startScroll, lineHeight,
					   mColorScheme.getEditorSyntaxStyle( "selection_region"_sst ).color,
					   visibleLineRange );
	}

	if ( mHighlightSelectionMatch && mDoc->hasSelection() && mDoc->getSelection().inSameLine() ) {
		drawSelectionMatch( lineRange, startScroll, lineHeight, visibleLineRange );
	}

	if ( mDoc->hasSelection() ) {
		auto selections = mDoc->getSelectionsSorted();
		for ( const auto& sel : selections ) {
			drawTextRange( sel, lineRange, startScroll, lineHeight,
						   mFontStyleConfig.getFontSelectionBackColor(), visibleLineRange );
		}
	}

	if ( !mHighlightWord.isEmpty() ) {
		Lock l( mHighlightWordCacheMutex );
		drawWordRanges( mHighlightWordCache, lineRange, startScroll, lineHeight, true,
						visibleLineRange );
	}

	if ( mShowIndentationGuides ) {
		drawIndentationGuides( lineRange, startScroll, lineHeight );
	}

	if ( mShowLineEndings ) {
		drawLineEndings( lineRange, startScroll, lineHeight );
	}

	const bool canCull = !isMeOrParentTreeScaledOrRotated();
	const auto maxScreenY = isClipped()
								? eemin( getUISceneNode()->getPixelsSize().getHeight(),
										 mScreenPos.y + mSize.getHeight() ) +
									  lineHeight
								: getUISceneNode()->getPixelsSize().getHeight() + lineHeight;

	for ( auto i = lineRange.first; i <= lineRange.second; i++ ) {
		if ( !mDocView.isLineVisible( i ) )
			continue;

		Vector2f curScroll(
			{ startScroll.x,
			  static_cast<Float>( startScroll.y + mDocView.getLineYOffset( i, lineHeight ) ) } );

		if ( canCull ) {
			if ( curScroll.y < -lineHeight && !mDocView.isWrappedLine( i ) )
				continue;

			if ( curScroll.y > maxScreenY )
				break;
		}

		for ( auto& plugin : mPlugins )
			plugin->drawBeforeLineText( this, i, curScroll, charSize, lineHeight );

		drawLineText( i, curScroll, charSize, lineHeight, visibleLineRange );

		for ( auto& plugin : mPlugins )
			plugin->drawAfterLineText( this, i, curScroll, charSize, lineHeight );
	}

	if ( mPluginsGutterSpace > 0 ) {
		Float curGutterPos = 0;
		for ( auto& plugin : mPluginGutterSpaces ) {
			for ( auto gi = lineRange.first; gi <= lineRange.second; gi++ ) {
				if ( !mDocView.isLineVisible( gi ) )
					continue;

				plugin.plugin->drawGutter(
					this, gi,
					{ screenStart.x + curGutterPos,
					  static_cast<Float>( startScroll.y +
										  mDocView.getLineYOffset( gi, lineHeight ) ) },
					lineHeight, plugin.space, charSize );
			}
			curGutterPos += plugin.space;
		}
	}

	if ( hasFocus() && getUISceneNode()->getWindow()->getIME().isEditing() ) {
		auto offset = getTextPositionOffset( cursor, lineHeight, false, false,
											 Text::LigatureCaretMode::ClosestGlyph );
		Vector2f cursorPos( startScroll.x + offset.x, startScroll.y + offset.y );
		FontStyleConfig config( mFontStyleConfig );
		config.FontColor = mFontStyleConfig.getFontSelectedColor();
		getUISceneNode()->getWindow()->getIME().draw( cursorPos, getFontHeight(), config,
													  Color( mCaretColor ).blendAlpha( mAlpha ) );
	} else {
		for ( const auto& sel : mDoc->getSelections() )
			drawCursor( startScroll, lineHeight, sel.start() );
	}

	if ( mShowLineNumber || mShowFoldingRegion ) {
		drawLineNumbers( lineRange, startScroll,
						 { screenStart.x + mPluginsGutterSpace, screenStart.y }, lineHeight,
						 getLineNumberWidth(), lineNumberDigits, charSize );
	}

	if ( mColorPreview && mPreviewColorRange.isValid() && isMouseOver() && !mMinimapHover ) {
		drawColorPreview( startScroll, lineHeight, visibleLineRange );
	}

	if ( mMinimapEnabled )
		drawMinimap( screenStart, lineRange, visibleLineRange );

	if ( mPluginsTopSpace > 0 ) {
		Float curTopPos = 0.f;
		for ( auto& plugin : mPluginTopSpaces ) {
			plugin.plugin->drawTop( this, { screenStart.x, screenStart.y + curTopPos },
									{ mSize.getWidth(), plugin.space }, charSize );
			curTopPos += plugin.space;
		}
	}

	if ( mLocked && mDisplayLockedIcon )
		drawLockedIcon( start );

	for ( auto& plugin : mPlugins )
		plugin->postDraw( this, startScroll, lineHeight, cursor );

	if ( isClipped() && needsClipping )
		clipSmartDisable();
}

void UICodeEditor::scheduledUpdate( const Time& time ) {
	UITouchDraggableWidget::scheduledUpdate( time );
	runDeferredDocumentNotifications();

	if ( mDisableCursorBlinkingAfterAMinuteOfInactivity &&
		 mLastActivity.getElapsedTime() > Seconds( 60 ) ) {
		if ( !mCursorVisible ) {
			mCursorVisible = true;
			invalidateDraw();
		}
	} else if ( hasFocus() && getUISceneNode()->getWindow()->hasFocus() ) {
		if ( mBlinkTime != Time::Zero && mBlinkTimer.getElapsedTime() > mBlinkTime ) {
			mCursorVisible = !mCursorVisible;
			mBlinkTimer.restart();
			invalidateDraw();
		}
	}

	if ( mMouseDown || mMouseDownMinimap ) {
		if ( !( getInput()->getPressTrigger() & EE_BUTTON_LMASK ) ) {
			stopMinimapDragging( getInput()->getMousePos().asFloat() );
			mMouseDown = false;
			mMouseDownMinimap = false;
			getInput()->captureMouse( false );
		} else if ( !isMouseOverMeOrChildren() || mMinimapDragging ) {
			onMouseMove( getUISceneNode()->getEventDispatcher()->getMousePos(),
						 getUISceneNode()->getEventDispatcher()->getPressTrigger() );
		}
	}

	if ( !mVisible )
		return;

	if ( mDoc && !mDoc->isLoading() && !mDoc->isEmpty() &&
		 !mDoc->getSyntaxDefinition().getPatterns().empty() &&
		 mDoc->getHighlighter()->updateDirty( getVisibleLinesCount() ) ) {
		invalidateDraw();
	}

	if ( mDoc && !mDoc->isLoading() && needsHorizontalLength() && isVisible() &&
		 mLongestLineWidthDirty &&
		 mLongestLineWidthLastUpdate.getElapsedTime() > mFindLongestLineWidthUpdateFrequency ) {
		updateLongestLineWidth();
	}

	for ( auto& plugin : mPlugins )
		plugin->update( this );
}

void UICodeEditor::updateLongestLineWidth() {
	if ( needsHorizontalLength() && mDoc && !mDoc->isLoading() && !mDoc->isRunningTransaction() ) {
		Float maxWidth = mLongestLineWidth;
		findLongestLine();
		mLongestLineWidthLastUpdate.restart();
		mLongestLineWidthDirty = false;
		if ( maxWidth != mLongestLineWidth )
			updateScrollBar();
	}
}

void UICodeEditor::reset() {
	mDoc->reset();
	mDoc->getHighlighter()->reset();
	invalidateDraw();
}

TextDocument::LoadStatus UICodeEditor::loadFromFile( const std::string& path ) {
	auto ret = mDoc->loadFromFile( path );
	if ( ret == TextDocument::LoadStatus::Loaded ) {
		onDocumentLoaded();
	}
	return ret;
}

bool UICodeEditor::loadAsyncFromFile(
	const std::string& path, std::shared_ptr<ThreadPool> pool,
	std::function<void( std::shared_ptr<TextDocument>, bool )> onLoaded ) {
	bool wasLocked = isLocked();
	if ( !wasLocked )
		setLocked( true );
	const auto lifetime = mAsyncLifetime.weakHandle();
	auto document = mDoc;
	bool ret = mDoc->loadAsyncFromFile(
		path, pool, [lifetime, document, onLoaded, wasLocked]( TextDocument*, bool success ) {
			lifetime.run( [lifetime, onLoaded, wasLocked, document,
						   success]( UICodeEditor* editor ) {
				if ( editor->mDoc != document ) {
					if ( onLoaded )
						onLoaded( document, success );
					return;
				}
				if ( !wasLocked )
					editor->setLocked( false );
				if ( success ) {
					if ( editor->mMinimapEnabled && editor->getUISceneNode()->hasThreadPool() ) {
						editor->mDoc->getHighlighter()->tokenizeAsync(
							editor->getUISceneNode()->getThreadPool(), [lifetime] {
								lifetime.run(
									[]( UICodeEditor* editor ) { editor->invalidateDraw(); } );
							} );
					}
					if ( editor->mDocView.isWrapEnabled() )
						editor->mDocView.setPendingReconstruction( true );
					editor->onDocumentLoaded();
				}
				if ( onLoaded )
					onLoaded( editor->mDoc, success );
			} );
		} );
	if ( !ret && !wasLocked )
		setLocked( false );
	return ret;
}

TextDocument::LoadStatus UICodeEditor::loadFromURL( const std::string& url,
													const Http::Request::FieldTable& headers ) {
	auto ret = mDoc->loadFromURL( url, headers );
	if ( ret == TextDocument::LoadStatus::Loaded ) {
		onDocumentLoaded();
	}
	return ret;
}

bool UICodeEditor::loadAsyncFromURL(
	const std::string& url, const Http::Request::FieldTable& headers,
	std::function<void( std::shared_ptr<TextDocument>, bool )> onLoaded ) {
	bool wasLocked = isLocked();
	if ( !wasLocked )
		setLocked( true );
	const auto lifetime = mAsyncLifetime.weakHandle();
	auto document = mDoc;
	bool ret = mDoc->loadAsyncFromURL(
		url, headers,
		[lifetime, document, onLoaded, wasLocked]( TextDocument*, bool success ) {
			lifetime.run(
				[lifetime, document, success, onLoaded, wasLocked]( UICodeEditor* editor ) {
					if ( editor->mDoc != document ) {
						if ( onLoaded )
							onLoaded( document, success );
						return;
					}
					if ( editor->mMinimapEnabled && editor->getUISceneNode()->hasThreadPool() )
						editor->mDoc->getHighlighter()->tokenizeAsync(
							editor->getUISceneNode()->getThreadPool(), [lifetime] {
								lifetime.run(
									[]( UICodeEditor* editor ) { editor->invalidateDraw(); } );
							} );
					if ( !wasLocked )
						editor->setLocked( false );
					editor->onDocumentLoaded();
					if ( onLoaded )
						onLoaded( editor->mDoc, success );
				} );
		},
		[lifetime]( const Http&, const Http::Request&, const Http::Response&,
					const Http::Request::Status& status, size_t /*totalBytes*/,
					size_t /*currentBytes*/ ) {
			if ( status == Http::Request::ContentReceived ) {
				lifetime.run( []( UICodeEditor* editor ) { editor->invalidateDraw(); } );
			}
			return true;
		} );
	if ( !ret && !wasLocked )
		setLocked( false );
	return ret;
}

bool UICodeEditor::save() {
	return mDoc->save();
}

bool UICodeEditor::save( const std::string& path ) {
	return mDoc->save( path );
}

bool UICodeEditor::save( IOStreamFile& stream ) {
	return mDoc->save( stream );
}

Font* UICodeEditor::getFont() const {
	return mFont;
}

const UIFontStyleConfig& UICodeEditor::getFontStyleConfig() const {
	return mFontStyleConfig;
}

UICodeEditor* UICodeEditor::setFont( Font* font ) {
	if ( mFont != font ) {
		mFont = font;
		mFontStyleConfig.Font = mFont;
		setBaseFontSize( mFontSize );
		invalidateDraw();
		invalidateEditor();
		onFontChanged();
	}
	return this;
}

void UICodeEditor::onFontChanged() {
	mLinesWidthCache.clear();
	updateGlyphWidth();
	mDocView.setFontStyle( mFontStyleConfig );
	invalidateDraw();
	sendCommonEvent( Event::OnFontChanged );
}

void UICodeEditor::onFontStyleChanged() {
	mLinesWidthCache.clear();
	updateGlyphWidth();
	mDocView.setFontStyle( mFontStyleConfig );
	invalidateDraw();
}

void UICodeEditor::onDocumentLoaded( TextDocument* ) {
	if ( mInvalidateOnLoaded ) {
		ensureMainThread( [this] { onDocumentLoaded(); } );
		mInvalidateOnLoaded = false;
	}
}

void UICodeEditor::invalidateLineWrapMaxWidth( bool force ) {
	switch ( mLineWrapType ) {
		case LineWrapType::Viewport: {
			// The same pixel offset can point to a different document line after rewrapping.
			const auto anchor = !force && mDocView.isWrapEnabled() && mScroll.y > 0.f
									? captureScrollAnchor( this )
									: std::nullopt;
			mDocView.setMaxWidth( getViewportWidth(), force );
			if ( anchor )
				restoreScrollAnchor( this, *anchor, mScroll.x );
			break;
		}
		case LineWrapType::LineBreakingColumn:
			mDocView.setMaxWidth( getGlyphWidth() * mLineBreakingColumn, force );
			break;
	}
}

void UICodeEditor::onDocumentReloaded( TextDocument* ) {
	DocEvent event( this, mDoc.get(), Event::OnDocumentReloaded );
	sendEvent( &event );
	notifyAccessibilityWholeTextChanged();
	invalidateDraw();
	invalidateLongestLineWidth();
	invalidateLineWrapMaxWidth( true );
	refreshTag();
	findRegionsDelayed();
}

void UICodeEditor::onDocumentLoaded() {
	DocEvent event( this, mDoc.get(), Event::OnDocumentLoaded );
	sendEvent( &event );
	notifyAccessibilityWholeTextChanged();
	invalidateEditor();
	invalidateDraw();
	invalidateLongestLineWidth();
	invalidateLineWrapMaxWidth( true );
	refreshTag();
	findRegionsDelayed();
}

/** Document notifications can arrive on a worker (TextDocument::loadAsyncFromFile() resets the
 * document there): handle them on the main thread, one pending request per kind. */
bool UICodeEditor::deferDocumentNotification( DeferredDocumentNotification notification ) {
	if ( EE::Window::Engine::isMainThread() )
		return false;
	// Only atomics here: the node's scene and actions belong to the main thread. Nothing is
	// queued in a scene either (it could be destroyed with the queue, or keep it after the
	// editor is): the editor's own scheduled update, which moves with it and ends with it,
	// delivers the notification. The latest one wins, and the handler reads the document's
	// state when it runs.
	const Uint64 pending = mDocGeneration.load( std::memory_order_acquire ) + 1;
	if ( mDeferredDocumentNotifications[notification].exchange(
			 pending, std::memory_order_acq_rel ) != pending )
		EE::Window::Input::tryWakeUpEventLoop();
	return true;
}

void UICodeEditor::runDeferredDocumentNotifications() {
	for ( Uint32 notification = DeferredDocumentReset; notification <= DeferredSelectionChange;
		  ++notification ) {
		const Uint64 pending =
			mDeferredDocumentNotifications[notification].exchange( 0, std::memory_order_acq_rel );
		// Recorded for a document the editor no longer shows: dropped. Read for each one: a
		// listener of the previous notification may have switched documents.
		if ( pending != mDocGeneration.load( std::memory_order_acquire ) + 1 )
			continue;
		switch ( notification ) {
			case DeferredDocumentReset:
				onDocumentReset( mDoc.get() );
				break;
			case DeferredCursorChange:
				onDocumentCursorChange( mDoc->getSelection().start() );
				break;
			case DeferredSelectionChange:
				onDocumentSelectionChange( mDoc->getSelection() );
				break;
		}
	}
}

void UICodeEditor::onDocumentReset( TextDocument* ) {
	if ( deferDocumentNotification( DeferredDocumentReset ) )
		return;
	DocEvent event( this, mDoc.get(), Event::OnDocumentReset );
	sendEvent( &event );
	notifyAccessibilityWholeTextChanged();
	mDocView.clear();
	mLinesWidthCache.clear();
	mColorBoxesCache.clear();
	invalidateEditor();
	invalidateDraw();
	invalidateLongestLineWidth();
	invalidateLineWrapMaxWidth( true );
	refreshTag();
	findRegionsDelayed();
}

void UICodeEditor::onDocumentChanged( URI oldDocURI ) {
	if ( mFindReplace )
		mFindReplace->setDoc( mDoc );
	notifyAccessibilityWholeTextChanged();
	DocChangedEvent event( this, mDoc.get(), Event::OnDocumentChanged, oldDocURI );
	sendEvent( &event );
}

void UICodeEditor::onFoldRegionsUpdated( size_t oldCount, size_t newCount ) {
	if ( oldCount == 0 && newCount > 0 ) {
		runOnMainThread( [this] {
			invalidateLineWrapMaxWidth( false );
			invalidateLongestLineWidth();
		} );
	}
	runOnMainThread( [this] { mDocView.onFoldRegionsUpdated(); } );
}

Uint32 UICodeEditor::onMessage( const NodeMessage* msg ) {
	if ( msg->getMsg() == NodeMessage::MouseDown ) {
		return 1;
	} else if ( msg->getMsg() == NodeMessage::MouseUp && ( msg->getFlags() & EE_BUTTON_RMASK ) ) {
		// The editor handles its own context menu in onMouseUp().
		return 1;
	} else if ( msg->getMsg() == NodeMessage::Focus ) {
		if ( msg->getSender() == mVScrollBar || msg->getSender() == mHScrollBar ||
			 mVScrollBar->isParentOf( msg->getSender() ) ||
			 mHScrollBar->isParentOf( msg->getSender() ) ) {
			setFocus();
		}
	}
	return UITouchDraggableWidget::onMessage( msg );
}

bool UICodeEditor::supportsScrollController() const {
	return true;
}

Vector2f UICodeEditor::getScrollControllerPosition() const {
	return mScroll;
}

Vector2f UICodeEditor::getScrollControllerMaxPosition() const {
	return getMaxScroll();
}

void UICodeEditor::setScrollControllerPosition( const Vector2f& position ) {
	setScroll( position );
}

void UICodeEditor::disableEditorFeatures( bool useDefaultStyle ) {
	mShowLineNumber = false;
	mShowWhitespaces = false;
	mShowFoldingRegion = false;
	mHighlightCurrentLine = false;
	mHighlightMatchingBracket = false;
	mHighlightSelectionMatch = false;
	mEnableColorPickerOnSelection = false;
	mEnableInlineColorBoxes = false;
	mMinimapEnabled = false;
	mFindReplaceEnabled = false;
	mLineBreakingColumn = 0;
	mUseDefaultStyle = useDefaultStyle;
}

Float UICodeEditor::getViewportWidth( bool forceVScroll, bool includeMinimap ) const {
	Float vScrollWidth =
		mVScrollBar->isVisible() || forceVScroll ? mVScrollBar->getPixelsSize().getWidth() : 0.f;
	if ( mMinimapEnabled && !includeMinimap )
		vScrollWidth += getMinimapWidth();
	Float viewWidth = eefloor( mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right -
							   getGutterWidth() - vScrollWidth );
	return eemax( 0.f, viewWidth );
}

Rectf UICodeEditor::drawInlineAnnotation( Text& text, const String::View& message,
										  const Rectf& bounds, const Color& color ) {
	const Float available = bounds.getWidth();
	if ( available < PixelDensity::dpToPx( 24.f ) || message.empty() )
		return {};
	text.setString( message.substr( 0, message.find( '\n' ) ) );
	Float width = text.getTextWidth();
	if ( width > available ) {
		const String ellipsis( U"…" );
		const Float ellipsisWidth = Text::getTextWidth( ellipsis, text.getFontStyleConfig() );
		if ( ellipsisWidth > available )
			return {};
		const auto prefix = Text::findLastCharPosWithinLength(
			text.getString(), available - ellipsisWidth, text.getFontStyleConfig() );
		String shortened( text.getString().view().substr( 0, prefix ) );
		shortened += ellipsis;
		text.setString( shortened );
		width = text.getTextWidth();
		if ( width > available )
			return {};
	}
	const Vector2f pos{ bounds.Right - width, bounds.Top };
	const Rectf box( pos, { width, bounds.getHeight() } );
	const Color background = Color( color, 50 ).blendAlpha( getAlpha() );
	Primitives p;
	p.drawRectangle( box, Color::Transparent, Color::Transparent, background, background );
	text.setColor( Color( color, 180 ).blendAlpha( getAlpha() ) );
	text.draw( pos.x, pos.y );
	return box;
}

Float UICodeEditor::getTopAreaWidth() const {
	Float vScrollWidth = mVScrollBar->isVisible() ? mVScrollBar->getPixelsSize().getWidth() : 0.f;
	if ( mMinimapEnabled )
		vScrollWidth += getMinimapWidth();
	Float viewWidth = eefloor( mSize.getWidth() - vScrollWidth );
	return eemax( 0.f, viewWidth );
}

bool UICodeEditor::getShowIndentationGuides() const {
	return mShowIndentationGuides;
}

void UICodeEditor::setShowIndentationGuides( bool showIndentationGuides ) {
	if ( showIndentationGuides != mShowIndentationGuides ) {
		mShowIndentationGuides = showIndentationGuides;
		invalidateDraw();
	}
}

bool UICodeEditor::setInternalFontSize( const Float& size ) {
	Float initialSize = mFontStyleConfig.CharacterSize;
	if ( NULL != mFontStyleConfig.Font && mFontStyleConfig.CharacterSize != size ) {
		mFontStyleConfig.CharacterSize = size;
		if ( !mFontStyleConfig.Font->isScalable() ) {
			Float realSize = mFontStyleConfig.Font->getFontHeight( mFontStyleConfig.CharacterSize );
			if ( realSize != mFontStyleConfig.CharacterSize )
				mFontStyleConfig.CharacterSize = realSize;
		}
	}
	if ( initialSize != mFontStyleConfig.CharacterSize ) {
		onFontChanged();
		return true;
	}
	return false;
}

bool UICodeEditor::setFontSize( const Float& size ) {
	mFontSizeSource = explicitFontSize( size );
	return setBaseFontSize( size );
}

bool UICodeEditor::setBaseFontSize( const Float& size ) {
	const bool changed = setInternalFontSize( size );
	if ( mFontStyleConfig.Font )
		mFontSize = mFontStyleConfig.CharacterSize;
	return changed;
}

const Float& UICodeEditor::getFontSize() const {
	return mFontStyleConfig.getFontCharacterSize();
}

UICodeEditor* UICodeEditor::setFontColor( const Color& color ) {
	if ( mFontStyleConfig.getFontColor() != color ) {
		mFontStyleConfig.FontColor = color;
		invalidateDraw();
		onFontStyleChanged();
	}
	return this;
}

const Color& UICodeEditor::getFontColor() const {
	return mFontStyleConfig.getFontColor();
}

const Color& UICodeEditor::getFontSelectedColor() const {
	return mFontStyleConfig.getFontSelectedColor();
}

UICodeEditor* UICodeEditor::setFontSelectedColor( const Color& color ) {
	if ( mFontStyleConfig.getFontSelectedColor() != color ) {
		mFontStyleConfig.FontSelectedColor = color;
		invalidateDraw();
		onFontStyleChanged();
	}
	return this;
}

UICodeEditor* UICodeEditor::setFontSelectionBackColor( const Color& color ) {
	if ( mFontStyleConfig.getFontSelectionBackColor() != color ) {
		mFontStyleConfig.FontSelectionBackColor = color;
		invalidateDraw();
		onFontStyleChanged();
	}
	return this;
}

const Color& UICodeEditor::getFontSelectionBackColor() const {
	return mFontStyleConfig.getFontSelectionBackColor();
}

const Uint32& UICodeEditor::getTabWidth() const {
	return mTabWidth;
}

UICodeEditor* UICodeEditor::setTabWidth( const Uint32& tabWidth ) {
	if ( mTabWidth != tabWidth ) {
		mTabWidth = tabWidth;
		auto config = mDocView.getConfig();
		config.tabWidth = tabWidth;
		mDocView.setConfig( config );
	}
	return this;
}

const Float& UICodeEditor::getMouseWheelScroll() const {
	return mMouseWheelScroll;
}

void UICodeEditor::setMouseWheelScroll( const Float& mouseWheelScroll ) {
	mMouseWheelScroll = mouseWheelScroll;
}

void UICodeEditor::setLineNumberPaddingLeft( const Float& dpLeft ) {
	Float pxLeft = PixelDensity::dpToPx( dpLeft );
	if ( pxLeft != mLineNumberPaddingLeft ) {
		mLineNumberPaddingLeft = pxLeft;
		invalidateDraw();
	}
}

void UICodeEditor::setLineNumberPaddingRight( const Float& dpRight ) {
	Float pxRight = PixelDensity::dpToPx( dpRight );
	if ( pxRight != mLineNumberPaddingRight ) {
		mLineNumberPaddingRight = pxRight;
		invalidateDraw();
	}
}

void UICodeEditor::setLineNumberPadding( const Float& dpPaddingLeft, const Float& dpPaddingRight ) {
	setLineNumberPaddingLeft( dpPaddingLeft );
	setLineNumberPaddingRight( dpPaddingRight );
}

const Float& UICodeEditor::getLineNumberPaddingLeft() const {
	return mLineNumberPaddingLeft;
}

const Float& UICodeEditor::getLineNumberPaddingRight() const {
	return mLineNumberPaddingRight;
}

size_t UICodeEditor::getLineNumberDigits() const {
	return eemax<size_t>( 2UL, Math::countDigits( (Int64)mDoc->linesCount() ) );
}

Float UICodeEditor::getLineNumberWidth() const {
	return mShowLineNumber ? eeceil( getLineNumberDigits() * getGlyphWidth() +
									 getLineNumberPaddingLeft() + getLineNumberPaddingRight() )
						   : 0.f;
}

Float UICodeEditor::getInternalGutterWidth() const {
	return getLineNumberWidth() +
		   ( mShowFoldingRegion && mDoc->getFoldRangeService().canFold() ? mFoldRegionWidth : 0.f );
}

Float UICodeEditor::getGutterWidth() const {
	return getInternalGutterWidth() + mPluginsGutterSpace;
}

const bool& UICodeEditor::getShowLineNumber() const {
	return mShowLineNumber;
}

void UICodeEditor::setShowLineNumber( const bool& showLineNumber ) {
	if ( mShowLineNumber != showLineNumber ) {
		mShowLineNumber = showLineNumber;
		invalidateDraw();
	}
}

const Color& UICodeEditor::getLineNumberBackgroundColor() const {
	return mLineNumberBackgroundColor;
}

void UICodeEditor::setLineNumberBackgroundColor( const Color& lineNumberBackgroundColor ) {
	if ( mLineNumberBackgroundColor != lineNumberBackgroundColor ) {
		mLineNumberBackgroundColor = lineNumberBackgroundColor;
		invalidateDraw();
	};
}

const Color& UICodeEditor::getCurrentLineBackgroundColor() const {
	return mCurrentLineBackgroundColor;
}

void UICodeEditor::setCurrentLineBackgroundColor( const Color& currentLineBackgroundColor ) {
	mCurrentLineBackgroundColor = currentLineBackgroundColor;
}

const Color& UICodeEditor::getCaretColor() const {
	return mCaretColor;
}

void UICodeEditor::setCaretColor( const Color& caretColor ) {
	if ( mCaretColor != caretColor ) {
		mCaretColor = caretColor;
		invalidateDraw();
	}
}

const Color& UICodeEditor::getWhitespaceColor() const {
	return mWhitespaceColor;
}

void UICodeEditor::setWhitespaceColor( const Color& color ) {
	if ( mWhitespaceColor != color ) {
		mWhitespaceColor = color;
		invalidateDraw();
	}
}

const SyntaxColorScheme& UICodeEditor::getColorScheme() const {
	return mColorScheme;
}

void UICodeEditor::updateColorScheme() {
	setBackgroundColor( mColorScheme.getEditorColor( "background"_sst ) );
	setFontColor( mColorScheme.getEditorColor( "text"_sst ) );
	mFontStyleConfig.setFontSelectionBackColor( mColorScheme.getEditorColor( "selection"_sst ) );
	mLineNumberFontColor = mColorScheme.getEditorColor( "line_number"_sst );
	mLineNumberActiveFontColor = mColorScheme.getEditorColor( "line_number2"_sst );
	mLineNumberBackgroundColor = mColorScheme.getEditorColor( "gutter_background"_sst );
	mCurrentLineBackgroundColor = mColorScheme.getEditorColor( "line_highlight"_sst );
	mCaretColor = mColorScheme.getEditorColor( "caret"_sst );
	mWhitespaceColor = mColorScheme.getEditorColor( "whitespace"_sst );
	mLineBreakColumnColor = mColorScheme.getEditorColor( "line_break_column"_sst );
	mMatchingBracketColor = mColorScheme.getEditorColor( "matching_bracket"_sst );
	mSelectionMatchColor = mColorScheme.getEditorColor( "matching_selection"_sst );
	mMinimapBackgroundColor = mColorScheme.getEditorColor( "minimap_background"_sst );
	mMinimapVisibleAreaColor = mColorScheme.getEditorColor( "minimap_visible_area"_sst );
	mMinimapCurrentLineColor = mColorScheme.getEditorColor( "minimap_current_line"_sst );
	mMinimapHoverColor = mColorScheme.getEditorColor( "minimap_hover"_sst );
	mMinimapHighlightColor = mColorScheme.getEditorColor( "minimap_highlight"_sst );
	mMinimapSelectionColor = mColorScheme.getEditorColor( "minimap_selection"_sst );
}

void UICodeEditor::setColorScheme( const SyntaxColorScheme& colorScheme ) {
	mColorScheme = colorScheme;
	updateColorScheme();
	invalidateDraw();
}

bool UICodeEditor::hasDocument() const {
	return mDoc.get() != nullptr;
}

std::shared_ptr<Doc::TextDocument> UICodeEditor::getDocumentRef() const {
	return mDoc;
}

const TextDocument& UICodeEditor::getDocument() const {
	return *mDoc.get();
}

TextDocument& UICodeEditor::getDocument() {
	return *mDoc.get();
}

void UICodeEditor::setDocument( std::shared_ptr<TextDocument> doc ) {
	if ( mDoc.get() != doc.get() ) {
		PrimarySelection::cancel( this );
		URI oldDocURI = mDoc->getURI();
		std::size_t clientsOfTypeCount =
			mDoc->clientOfTypeCount( TextDocument::Client::Type::Core );
		long useCount = mDoc.use_count();
		mDoc->unregisterClient( this );
		mDocView.setDocument( nullptr );
		if ( clientsOfTypeCount == 1 || useCount == 1 )
			onDocumentClosed( mDoc.get() );
		mDoc = doc;
		mDocGeneration.fetch_add( 1, std::memory_order_acq_rel );
		if ( mAutoRegisterBaseCommands )
			registerCommands();
		mDoc->registerClient( this );
		mDocView.setDocument( doc );
		onDocumentChanged( oldDocURI );
		if ( mDoc->isLoading() ) {
			mInvalidateOnLoaded = true;
		} else {
			invalidateEditor();
			invalidateLongestLineWidth();
			invalidateDraw();
			mDocView.setDocument( mDoc );
		}
	}
}

bool UICodeEditor::isDirty() const {
	return mDoc->isDirty();
}

void UICodeEditor::invalidateEditor( bool dirtyScroll ) {
	mDirtyEditor = true;
	mDirtyScroll = mDirtyScroll || dirtyScroll;
}

void UICodeEditor::invalidateLongestLineWidth() {
	mLongestLineWidthDirty = true;
	mLongestLineWidthLastUpdate.restart();
}

void UICodeEditor::setLineWrapMode( LineWrapMode mode ) {
	auto prevMode = mDocView.getConfig().mode;
	mDocView.setLineWrapMode( mode );
	if ( prevMode != mode ) {
		scrollToCursor();

		mLongestLineWidth = 0;
		invalidateLongestLineWidth();
	}
}

LineWrapType UICodeEditor::getLineWrapType() const {
	return mLineWrapType;
}

void UICodeEditor::setLineWrapType( LineWrapType lineWrapType ) {
	if ( mLineWrapType != lineWrapType ) {
		mLineWrapType = lineWrapType;
		scrollToCursor();
		invalidateLineWrapMaxWidth( true );
	}
}

void UICodeEditor::setLineWrapKeepIndentation( bool keep ) {
	auto config = mDocView.getConfig();
	config.keepIndentation = keep;
	mDocView.setConfig( config );
}

bool UICodeEditor::isFocusAlwaysVisible() const {
	return true;
}

Uint32 UICodeEditor::onFocus( NodeFocusReason reason ) {
	if ( !mLocked ) {
		mLastExecuteEventId = getInput()->getEventsSentId();
		resetCursor();
		getUISceneNode()->getWindow()->startTextInput();
		mDoc->setActiveClient( this );
		updateIMELocation();
	}
	for ( auto& plugin : mPlugins )
		plugin->onFocus( this );
	mLastActivity.restart();
	return UIWidget::onFocus( reason );
}

Uint32 UICodeEditor::onFocusLoss() {
	PrimarySelection::flush( this );
	if ( mMouseDown )
		getInput()->captureMouse( false );
	stopMinimapDragging( getInput()->getMousePos().asFloat() );
	mMouseDown = false;
	mCursorVisible = false;
	getSceneNode()->getWindow()->stopTextInput();
	getUISceneNode()->setCursor( Cursor::Arrow );
	if ( mDoc->getActiveClient() == this )
		mDoc->setActiveClient( nullptr );
	for ( auto& plugin : mPlugins )
		plugin->onFocusLoss( this );
	mLastActivity.restart();
	return UIWidget::onFocusLoss();
}

Uint32 UICodeEditor::onTextInput( const TextInputEvent& event ) {
	mLastActivity.restart();

	if ( mLocked || NULL == mFont )
		return 0;
	Input* input = getInput();

	if ( !event.isValid( input ) )
		return 0;

	if ( mLastExecuteEventId == getInput()->getEventsSentId() &&
		 !TextDocument::isTextDocumentCommand( mLastCmdHash ) )
		return 0;

	mDoc->textInput( event.getText() );

	checkAutoCloseXMLTag( event.getText() );

	sendEvent( &event );

	for ( auto& plugin : mPlugins )
		if ( plugin->onTextInput( this, event ) )
			return 1;

	return 1;
}

void UICodeEditor::updateIMELocation() {
	if ( !hasFocus() || mDoc->isLoading() || mDoc->getActiveClient() != this ||
		 !Engine::isMainThread() || mDocView.isFolded( mDoc->getSelection( true ).start().line() ) )
		return;
	Rectf r( getScreenPosition( mDoc->getSelection( true ).start() ) );
	getUISceneNode()->getWindow()->getIME().setLocation( r.asInt() );
}

void UICodeEditor::drawLockedIcon( const Vector2f start ) {
	if ( mFileLockIcon == nullptr && !mFileLockIconName.empty() )
		mFileLockIcon = getUISceneNode()->findIcon( mFileLockIconName );
	if ( mFileLockIcon == nullptr )
		return;

	Drawable* fileLockIcon = mFileLockIcon->getSource( PixelDensity::dpToPxI( 16 ) ).get();
	if ( fileLockIcon == nullptr )
		return;

	Float w = fileLockIcon->getPixelsSize().getWidth();
	Float posX =
		mMinimapEnabled
			? getMinimapRect( getScreenStart() ).Left - w
			: ( start.x + mSize.getWidth() -
				( mVScrollBar->isVisible() ? mVScrollBar->getPixelsSize().getWidth() : 0 ) ) -
				  mPadding.Right - w;
	Color col( fileLockIcon->getColor() );
	fileLockIcon->setColor( Color( mFontStyleConfig.getFontColor() ).blendAlpha( mAlpha ) );
	Float margin = PixelDensity::dpToPxI( 4 );
	fileLockIcon->draw( { posX - margin, start.y + margin } );
	fileLockIcon->setColor( col );
}

size_t UICodeEditor::getTotalVisibleLines() const {
	return mDocView.getVisibleLinesCount();
}

Uint32 UICodeEditor::onTextEditing( const TextEditingEvent& event ) {
	mLastActivity.restart();
	mDoc->imeTextEditing( event.getText() );
	updateIMELocation();
	invalidateDraw();
	UIWidget::onTextEditing( event );
	return 1;
}

void UICodeEditor::setCodeEditorFlags( std::string flags, bool enable ) {
	String::toLowerInPlace( flags );
	String::readBySeparator(
		std::string_view{ flags },
		[this, enable]( std::string_view flag ) {
			if ( "linenumber" == flag ) {
				mShowLineNumber = enable;
			} else if ( "foldingregion" == flag ) {
				mShowFoldingRegion = enable;
			} else if ( "whitespaces" == flag ) {
				mShowWhitespaces = enable;
			} else if ( "lineendings" == flag ) {
				mShowLineEndings = enable;
			} else if ( "highlightcurrentline" == flag ) {
				mHighlightCurrentLine = enable;
			} else if ( "highlightmatchingbracket" == flag ) {
				mHighlightMatchingBracket = enable;
			} else if ( "highlightselectionmatch" == flag ) {
				mHighlightSelectionMatch = enable;
			} else if ( "colorpickeronselection" == flag ) {
				mEnableColorPickerOnSelection = enable;
			} else if ( "verticalscrollbar" == flag ) {
				setVerticalScrollBarEnabled( enable );
			} else if ( "horizontalscrollbar" == flag ) {
				setHorizontalScrollBarEnabled( enable );
			} else if ( "colorpreview" == flag ) {
				mColorPreview = enable;
			} else if ( "interactivelinks" == flag ) {
				mInteractiveLinks = enable;
			} else if ( "displayloader" == flag ) {
				mDisplayLoaderIfDocumentLoading = enable;
			} else if ( "defaultcontextmenu" == flag ) {
				mCreateDefaultContextMenuOptions = enable;
			} else if ( "minimap" == flag ) {
				mMinimapEnabled = enable;
			} else if ( "autoclosexmltags" == flag ) {
				mAutoCloseXMLTags = enable;
			} else if ( "findreplace" == flag ) {
				mFindReplaceEnabled = enable;
			} else if ( "showindentationguides" == flag ) {
				mShowIndentationGuides = enable;
			} else if ( "linesrelativeposition" == flag ) {
				mShowLinesRelativePosition = enable;
			} else if ( "lockedicon" == flag ) {
				mDisplayLockedIcon = enable;
			} else if ( "foldsalwaysvisible" == flag ) {
				mFoldsAlwaysVisible = enable;
			} else if ( "foldsvisible" == flag ) {
				mFoldsVisible = enable;
			} else if ( "defaultstyle" == flag ) {
				mUseDefaultStyle = enable;
			} else if ( !enable && "editorfeatures" == flag ) {
				disableEditorFeatures();
			}
		},
		'|' );
}

std::string UICodeEditor::getCodeEditorFlags( bool enabled ) const {
	std::string flags;
	if ( mShowLineNumber == enabled )
		flags += "linenumber|";
	if ( mShowFoldingRegion == enabled )
		flags += "foldingregion|";
	if ( mShowWhitespaces == enabled )
		flags += "whitespaces|";
	if ( mShowLineEndings == enabled )
		flags += "lineendings|";
	if ( mHighlightCurrentLine == enabled )
		flags += "highlightcurrentline|";
	if ( mHighlightMatchingBracket == enabled )
		flags += "highlightmatchingbracket|";
	if ( mHighlightSelectionMatch == enabled )
		flags += "highlightselectionmatch|";
	if ( mEnableColorPickerOnSelection == enabled )
		flags += "colorpickeronselection|";
	if ( mEnableInlineColorBoxes == enabled )
		flags += "inlinecolorboxes|";
	if ( getVerticalScrollBarEnabled() == enabled )
		flags += "verticalscrollbar|";
	if ( mColorPreview == enabled )
		flags += "colorpreview|";
	if ( mInteractiveLinks == enabled )
		flags += "interactivelinks|";
	if ( mDisplayLoaderIfDocumentLoading == enabled )
		flags += "displayloader|";
	if ( mCreateDefaultContextMenuOptions == enabled )
		flags += "defaultcontextmenu|";
	if ( mMinimapEnabled == enabled )
		flags += "minimap|";
	if ( mAutoCloseXMLTags == enabled )
		flags += "autoclosexmltags|";
	if ( mFindReplaceEnabled == enabled )
		flags += "findreplace|";
	if ( mShowIndentationGuides == enabled )
		flags += "showindentationguides|";
	if ( mShowLinesRelativePosition == enabled )
		flags += "linesrelativeposition|";
	if ( mDisplayLockedIcon == enabled )
		flags += "lockedicon|";
	if ( mFoldsAlwaysVisible == enabled )
		flags += "foldsalwaysvisible|";
	if ( mFoldsVisible == enabled )
		flags += "foldsvisible|";
	if ( mUseDefaultStyle == enabled )
		flags += "defaultstyle|";

	if ( !flags.empty() )
		flags.pop_back();
	return flags;
}

Uint32 UICodeEditor::onKeyDown( const KeyEvent& event ) {
	if ( getUISceneNode()->getWindow()->getIME().isEditing() )
		return 0;

	mLastActivity.restart();

	if ( NULL == mFont || mUISceneNode->getUIEventDispatcher()->justGainedFocus() )
		return 0;

	for ( auto& plugin : mPlugins )
		if ( plugin->onKeyDown( this, event ) )
			return 1;

	std::string cmd = mKeyBindings.getCommandFromKeyBind( { event.getKeyCode(), event.getMod() } );
	if ( !cmd.empty() ) {
		// Allow copy selection on locked mode
		if ( !mLocked || mUnlockedCmd.find( cmd ) != mUnlockedCmd.end() ) {
			mDoc->execute( cmd, this );
			mLastCmdHash = String::hash( cmd );
			mLastExecuteEventId = getInput()->getEventsSentId();
			return 1;
		}
	}

	return 0;
}

Uint32 UICodeEditor::onKeyUp( const KeyEvent& event ) {
	mLastActivity.restart();
	for ( auto& plugin : mPlugins )
		if ( plugin->onKeyUp( this, event ) )
			return 1;
	if ( mHandShown && !getInput()->isKeyModPressed() )
		resetLinkOver( getInput()->getMousePos() );
	return UIWidget::onKeyUp( event );
}

TextPosition UICodeEditor::resolveScreenPosition( const Vector2f& position, bool clamp ) const {
	Vector2f localPos( convertToNodeSpace( position ) );
	localPos -= getScreenScroll() - getScreenPos();
	auto visibleLineIndex = static_cast<VisibleIndex>( eefloor( localPos.y / getLineHeight() ) );
	if ( clamp ) {
		visibleLineIndex =
			eeclamp<VisibleIndex>( visibleLineIndex, (VisibleIndex)0,
								   static_cast<VisibleIndex>( getTotalVisibleLines() - 1 ) );
	}
	return TextPosition( mDocView.getVisibleIndexPosition( visibleLineIndex ).line(),
						 getColFromXOffset( visibleLineIndex, localPos.x ) );
}

Rectf UICodeEditor::getVisibleScrollArea() const {
	return { mScroll, getViewportDimensions() };
}

Sizef UICodeEditor::getViewportDimensions() const {
	Float h = editorHeight() - getPluginsTopSpace();
	return { getViewportWidth(), h };
}

Rectf UICodeEditor::getScreenPosition( const TextPosition& position ) const {
	Float lineHeight = getLineHeight();
	Vector2f startScroll( getScreenScroll() );
	auto offset = getTextPositionOffsetSanitized( position, lineHeight );
	return { { static_cast<Float>( startScroll.x + offset.x ),
			   static_cast<Float>( startScroll.y + offset.y ) },
			 { getGlyphWidth(), lineHeight } };
}

const Float& UICodeEditor::getPluginsTopSpace() const {
	return mPluginsTopSpace;
}

Vector2f UICodeEditor::getViewPortLineCount() const {
	return Vector2f(
		eefloor( getViewportWidth() / getGlyphWidth() ),
		eefloor( ( editorHeight() - getPluginsTopSpace() -
				   ( mHScrollBar->isVisible() ? mHScrollBar->getPixelsSize().getHeight() : 0.f ) ) /
				 getLineHeight() ) );
}

Sizef UICodeEditor::getMaxScroll() const {
	Vector2f vplc( getViewPortLineCount() );
	return Sizef( eemax( 0.f, mLongestLineWidth - getViewportWidth() ),
				  vplc.y > getTotalVisibleLines() - 1
					  ? 0.f
					  : eefloor( getTotalVisibleLines() - getViewPortLineCount().y ) *
							getLineHeight() );
}

UIMenuItem* UICodeEditor::menuAdd( UIPopUpMenu* menu, const String& translateString,
								   const std::string& icon, const std::string& cmd ) {
	UIMenuItem* menuItem =
		menu->add( translateString, findIcon( icon ), mKeyBindings.getCommandKeybindString( cmd ) );
	menuItem->setId( cmd );
	return menuItem;
}

void UICodeEditor::createDefaultContextMenuOptions( UIPopUpMenu* menu ) {
	if ( !mCreateDefaultContextMenuOptions )
		return;

	if ( mInteractiveLinks && !checkMouseOverLink( getInput()->getMousePos(), false ).empty() ) {
		menuAdd( menu, i18n( "uicodeeditor_open_url", "Open URL" ), "window", "open-hover-url" );
		menu->addSeparator();
	}

	if ( !mLocked ) {
		menuAdd( menu, i18n( "uicodeeditor_undo", "Undo" ), "undo", "undo" )
			->setEnabled( mDoc->hasUndo() );
		menuAdd( menu, i18n( "uicodeeditor_redo", "Redo" ), "redo", "redo" )
			->setEnabled( mDoc->hasRedo() );
		menu->addSeparator();

		menuAdd( menu, i18n( "uicodeeditor_cut", "Cut" ), "cut", "cut" )
			->setEnabled( mDoc->hasSelection() );
	}

	menuAdd( menu, i18n( "uicodeeditor_copy", "Copy" ), "copy", "copy" )
		->setEnabled( mDoc->hasSelection() );

	if ( !mLocked ) {
		menuAdd( menu, i18n( "uicodeeditor_paste", "Paste" ), "paste", "paste" );
		menuAdd( menu, i18n( "uicodeeditor_delete", "Delete" ), "delete-text",
				 "delete-to-next-char" );
	}

	menu->addSeparator();
	menuAdd( menu, i18n( "uicodeeditor_select_all", "Select All" ), "select-all", "select-all" );

	if ( mDoc->hasFilepath() ) {
		menu->addSeparator();

		menuAdd( menu,
				 i18n( "uicodeeditor_open_containing_folder_in_fm",
					   "Open Containing Folder in File Manager" ),
				 "folder-open", "open-containing-folder" );

		menuAdd( menu,
				 i18n( "uicodeeditor_copy_containing_folder_path", "Copy Containing Folder Path" ),
				 "copy", "copy-containing-folder-path" );

		menuAdd( menu, i18n( "uicodeeditor_copy_file_path", "Copy File Path" ), "copy",
				 "copy-file-path" );

		menuAdd( menu,
				 i18n( "uicodeeditor_copy_file_path_and_position", "Copy File Path and Position" ),
				 "copy", "copy-file-path-and-position" );
	}
}

bool UICodeEditor::createContextMenu() {
	Rectf pos( getScreenPosition( mDoc->getSelection().start() ) );
	return onCreateContextMenu( pos.getPosition().asInt(), 0 );
}

bool UICodeEditor::onCreateContextMenu( const Vector2i& position, const Uint32& flags ) {
	// The close of the menu is deferred, and a menu can be requested while another one is open.
	if ( mCurrentMenu ) {
		mCurrentMenu->dismiss();
		mCurrentMenu = nullptr;
	}

	UIPopUpMenu* menu = UIPopUpMenu::New();
	menu->addClass( "uicodeeditor_menu" );

	createDefaultContextMenuOptions( menu );

	ContextMenuEvent event( this, menu, Event::OnCreateContextMenu, position, flags );
	sendEvent( &event );

	for ( auto& plugin : mPlugins )
		if ( plugin->onCreateContextMenu( this, menu, position, flags ) )
			return false;

	if ( menu->getCount() == 0 ) {
		menu->close();
		return false;
	}

	menu->setCloseOnHide( true );
	menu->setCloseSubMenusOnClose( true );

	UICodeEditor* editor = this;
	const auto registerMenu = [editor, this]( UIMenu* menu ) {
		menu->on( Event::OnItemClicked, [this, menu, editor]( const Event* event ) {
			if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) ||
				 event->getNode()->isType( UI_TYPE_MENUSUBMENU ) ) {
				return;
			}
			UIMenuItem* item = event->getNode()->asType<UIMenuItem>();
			std::string txt( item->getId() );
			mDoc->execute( txt, editor );
			menu->hide();
		} );
	};
	registerMenu( menu );
	auto subMenus = menu->findAllByType<UIMenuSubMenu>( UI_TYPE_MENUSUBMENU );
	for ( auto* subMenu : subMenus )
		registerMenu( subMenu->getSubMenu() );

	Vector2f pos( position.asFloat() );
	runOnMainThread( [this, menu, pos]() {
		Vector2f npos( pos );
		menu->nodeToWorldTranslation( npos );
		UIMenu::findBestMenuPos( npos, menu );
		menu->setPixelsPosition( npos );
		menu->show();
		mCurrentMenu = menu;
	} );
	menu->on( Event::OnMenuHide, [this, menu]( const Event* ) {
		// A menu hidden because the focus moved to another widget must not take it back.
		if ( !isClosing() && menu->hasFocusWithin() )
			setFocus();
	} );
	mMenuCloseConnection =
		menu->connect( Event::OnClose, [this]( const Event* ) { mCurrentMenu = nullptr; } );
	return true;
}

Int64 UICodeEditor::calculateMinimapClickedLine( const Vector2i& position ) {
	auto visibleLineRange = getVisibleLineRange();
	Vector2f start( getScreenStart() );
	Float lineSpacing = getMinimapLineSpacing();
	Rectf rect( getMinimapRect( start ) );
	Int64 visibleLinesCount = ( static_cast<Int64>( visibleLineRange.second ) -
								static_cast<Int64>( visibleLineRange.first ) );
	VisibleIndex visibleLinesStart = visibleLineRange.first;
	Float scrollerHeight = visibleLinesCount * lineSpacing;
	auto visualLineCount = getTotalVisibleLines();
	Int64 maxMinmapLines = eefloor( rect.getHeight() / lineSpacing );
	Int64 minimapStartLine = 0;
	if ( isMinimapFileTooLarge() ) {
		Float scrollPos = static_cast<Float>( visibleIndexOffset( visibleLinesStart, -1 ) ) /
						  (Float)( visualLineCount - visibleLinesCount - 1 );
		scrollPos = eeclamp( scrollPos, 0.f, 1.f );
		Float scrollPosPixels = scrollPos * ( rect.getHeight() - scrollerHeight );
		minimapStartLine =
			static_cast<Int64>( visibleLinesStart ) - eefloor( scrollPosPixels / lineSpacing );
		minimapStartLine =
			eemax( (Int64)0, eemin( minimapStartLine, (Int64)visualLineCount - maxMinmapLines ) );
	}
	Float dy = position.y - rect.Top;
	Int64 ret = minimapStartLine + eefloor( dy / lineSpacing );
	return eeclamp( ret, (Int64)0, (Int64)visualLineCount );
}

bool UICodeEditor::tryExecuteMouseBinding( const MouseBindings::Shortcut& shortcut ) {
	std::string cmd( mMouseBindings.getCommandFromMousebind( shortcut ) );
	if ( !cmd.empty() ) {
		mDoc->execute( cmd, this );
		return true;
	}
	return false;
}

Uint32 UICodeEditor::onMouseDown( const Vector2i& position, const Uint32& flags ) {
	mLastActivity.restart();
	for ( auto& plugin : mPlugins )
		if ( plugin->onMouseDown( this, position, flags ) )
			return UIWidget::onMouseDown( position, flags );

	if ( mMinimapEnabled ) {
		updateMipmapHover( position.asFloat() );

		Rectf rect( getMinimapRect( getScreenStart() ) );
		if ( ( flags & EE_BUTTON_LMASK ) && !getEventDispatcher()->isNodeDragging() &&
			 getEventDispatcher()->getMouseDownNode() == this && !mMinimapDragging &&
			 rect.contains( position.asFloat() ) ) {
			if ( mMouseDown )
				return 1;
			if ( !mMinimapHover && !mMouseDown ) {
				mMinimapScrollOffset = 0;
				scrollToVisibleIndex( calculateMinimapClickedLine( position ), false, true );
			} else {
				mMinimapScrollOffset = calculateMinimapClickedLine( position ) -
									   static_cast<Int64>( getVisibleLineRange().first );
			}
			mMouseDown = true;
			mMouseDownMinimap = true;
			mMinimapDragging = true;
			getEventDispatcher()->setNodeDragging( this );
			mVScrollBar->setEnabled( false );
			getUISceneNode()->setCursor( Cursor::Arrow );
			return 1;
		} else if ( mMinimapDragging ) {
			if ( ( flags & EE_BUTTON_LMASK ) && mMouseDown &&
				 rect.contains( position.asFloat() ) ) {
				scrollToVisibleIndex(
					calculateMinimapClickedLine( position ) - mMinimapScrollOffset, false, true );
				getUISceneNode()->setCursor( Cursor::Arrow );
			}
			return 1;
		}
	}

	MouseBindings::Shortcut shortcut{ MouseAction::Down, flags,
									  getInput()->getSanitizedModState() };

	if ( ( flags & ( EE_BUTTON_LMASK | EE_BUTTON_RMASK ) ) && isTextSelectionEnabled() &&
		 !getEventDispatcher()->isNodeDragging() && NULL != mFont && !mMouseDown &&
		 getEventDispatcher()->getMouseDownNode() == this ) {
		mMouseDown = true;
		Input* input = getInput();
		input->captureMouse( true );
		setFocus( NodeFocusReason::Click );

		auto textScreenPos( resolveScreenPosition( position.asFloat() ) );
		Vector2f localPos( convertToNodeSpace( position.asFloat() ) );
		if ( localPos.y < mPluginsTopSpace )
			return UIWidget::onMouseDown( position, flags );

		const auto resetSelectionTo = [this]( const TextPosition& pos ) {
			mDoc->resetSelection();
			mDoc->setSelection( pos );
		};

		bool downOverGutter = localPos.x < mPaddingPx.Left + getGutterWidth();

		if ( flags & EE_BUTTON_LMASK ) {
			if ( localPos.x > mPaddingPx.Left + getLineNumberWidth() && downOverGutter ) {
				toggleFoldUnfold( textScreenPos.line() );
			} else if ( !downOverGutter && input->isModState( KEYMOD_SHIFT ) ) {
				mDoc->selectTo( textScreenPos );
			} else if ( !downOverGutter &&
						mLastDoubleClick.getElapsedTime() < Milliseconds( 300.f ) ) {
				mDoc->selectLine();
			} else {
				if ( !downOverGutter && tryExecuteMouseBinding( shortcut ) )
					return UIWidget::onMouseDown( position, flags );

				if ( !downOverGutter || mAllowSelectingTextFromGutter )
					resetSelectionTo( textScreenPos );
				if ( downOverGutter && mAllowSelectingTextFromGutter )
					mDoc->selectLine();
			}
		} else if ( !downOverGutter && tryExecuteMouseBinding( shortcut ) ) {
			return UIWidget::onMouseDown( position, flags );
		} else if ( !mDoc->hasSelection() ) {
			resetSelectionTo( textScreenPos );
		}
	} else if ( !( flags & ( EE_BUTTON_LMASK | EE_BUTTON_RMASK ) ) ) {
		tryExecuteMouseBinding( shortcut );
	}
	return UIWidget::onMouseDown( position, flags );
}

void UICodeEditor::addCursorAtMousePosition() {
	auto position = getInput()->getMousePos();
	if ( checkMouseOverLink( position ).empty() ) {
		auto pos( resolveScreenPosition( position.asFloat() ) );
		if ( !mDoc->selectionExists( pos ) )
			mDoc->addSelection( { pos, pos } );
	}
}

void UICodeEditor::addCursorsFromCurrentToMousePosition() {
	auto position = getInput()->getMousePos();
	auto textScreenPos( resolveScreenPosition( position.asFloat() ) );
	TextRange range( mDoc->getSelection().start(), textScreenPos );
	range = mDoc->sanitizeRange( range );
	TextRange nrange = range.normalized();
	TextRanges ranges;
	ranges.reserve( nrange.end().line() - nrange.start().line() + 1 );
	for ( Int64 i = nrange.start().line(); i <= nrange.end().line(); ++i ) {
		TextPosition pos{ i, range.start().column() };
		ranges.push_back( TextRange{ pos, pos } );
	}
	mDoc->addSelections( std::move( ranges ) );
}

bool UICodeEditor::fold( Int64 docLineIdx ) {
	if ( mDoc->getFoldRangeService().isFoldingRegionInLine( docLineIdx ) ) {
		/* if ( !mDocView.isFolded( docLineIdx ) ) */ {
			sendCommonEvent( Event::OnBeforeFoldUnfoldRange );
			mDocView.foldRegion( docLineIdx );
			return true;
		}
	}
	return false;
}

bool UICodeEditor::unfold( Int64 docLineIdx ) {
	if ( mDoc->getFoldRangeService().isFoldingRegionInLine( docLineIdx ) ) {
		/* if ( mDocView.isFolded( docLineIdx ) ) */ {
			sendCommonEvent( Event::OnBeforeFoldUnfoldRange );
			mDocView.unfoldRegion( docLineIdx );
			return true;
		}
	}
	return false;
}

bool UICodeEditor::toggleFoldUnfold( Int64 docLineIdx ) {
	if ( mDoc->getFoldRangeService().isFoldingRegionInLine( docLineIdx ) ) {
		sendCommonEvent( Event::OnBeforeFoldUnfoldRange );
		if ( mDocView.isFolded( docLineIdx ) ) {
			mDocView.unfoldRegion( docLineIdx );
		} else {
			mDocView.foldRegion( docLineIdx );
		}
		return true;
	}
	return false;
}

void UICodeEditor::foldAll() {
	sendCommonEvent( Event::OnBeforeFoldUnfoldRange );
	mDocView.foldAll();
}

void UICodeEditor::unfoldAll() {
	sendCommonEvent( Event::OnBeforeFoldUnfoldRange );
	mDocView.unfoldAll();
}

void UICodeEditor::fold() {
	auto sels = getDocument().getSelections();
	for ( const auto& sel : sels )
		fold( sel.start().line() );
}

void UICodeEditor::unfold() {
	auto sels = getDocument().getSelections();
	for ( const auto& sel : sels )
		unfold( sel.start().line() );
}

void UICodeEditor::toggleFoldUnfold() {
	auto sels = getDocument().getSelections();
	for ( const auto& sel : sels )
		toggleFoldUnfold( sel.start().line() );
}

void UICodeEditor::updateMipmapHover( const Vector2f& position ) {
	Rectf rect( getMinimapRect( getScreenStart() ) );
	if ( !rect.contains( position ) && !mMinimapHover )
		return;

	Float lineSpacing = getMinimapLineSpacing();
	auto visibleLineRange = getVisibleLineRange();
	Int64 visibleLinesCount = static_cast<Int64>( visibleLineRange.second ) -
							  static_cast<Int64>( visibleLineRange.first );
	VisibleIndex visibleLinesStart = visibleLineRange.first;
	Float scrollerHeight = visibleLinesCount * lineSpacing;
	Int64 lineCount = getTotalVisibleLines();
	Float visibleY = rect.Top + static_cast<Float>( visibleLinesStart ) * lineSpacing;

	if ( isMinimapFileTooLarge() && visibleLinesCount ) {
		Float scrollPos = static_cast<Float>( visibleIndexOffset( visibleLinesStart, -1 ) ) /
						  (Float)( lineCount - visibleLinesCount - 1 );
		scrollPos = eeclamp( scrollPos, 0.f, 1.f );
		Float scrollPosPixels = scrollPos * ( rect.getHeight() - scrollerHeight );
		visibleY = rect.Top + scrollPosPixels;
		Float t = ( lineCount - static_cast<Int64>( visibleLinesStart ) ) / visibleLinesCount;
		if ( t <= 1 )
			visibleY += scrollerHeight * ( 1.f - t );
	}

	Rectf rectHover( { { rect.Left, visibleY }, Sizef( rect.getWidth(), scrollerHeight ) } );
	bool prevState = mMinimapHover;
	mMinimapHover = rectHover.contains( position.asFloat() );

	if ( mMinimapHover != prevState )
		invalidateDraw();
}

Uint32 UICodeEditor::onMouseMove( const Vector2i& position, const Uint32& flags ) {
	mLastActivity.restart();
	for ( auto& plugin : mPlugins )
		if ( plugin->onMouseMove( this, position, flags ) )
			return UIWidget::onMouseMove( position, flags );

	bool minimapHover = false;
	if ( mMinimapEnabled ) {
		updateMipmapHover( position.asFloat() );
		if ( mMinimapDragging && ( flags & EE_BUTTON_LMASK ) ) {
			scrollToVisibleIndex( calculateMinimapClickedLine( position ) - mMinimapScrollOffset,
								  false, true );
			getUISceneNode()->setCursor( Cursor::Arrow );
			return 1;
		}
		minimapHover = getMinimapRect( getScreenStart() ).contains( position.asFloat() );
		if ( mMouseDownMinimap && ( flags & EE_BUTTON_LMASK ) && minimapHover )
			return 1;
	}

	Vector2f localPos( convertToNodeSpace( position.asFloat() ) );
	bool downOverGutter = localPos.x < mPaddingPx.Left + getGutterWidth();

	if ( !mMouseDownMinimap && isTextSelectionEnabled() &&
		 !getUISceneNode()->getEventDispatcher()->isNodeDragging() && NULL != mFont && mMouseDown &&
		 ( !downOverGutter || mAllowSelectingTextFromGutter ) ) {
		TextRange selection = mDoc->getSelection();
		selection.setStart( resolveScreenPosition( position.asFloat() ) );
		mDoc->setSelection( selection );
	}

	if ( mMouseDownMinimap )
		return 1;

	if ( minimapHover ) {
		getUISceneNode()->setCursor( Cursor::Arrow );
	} else {
		checkMouseOverColor( position );

		checkMouseOverLink( position );

		if ( localPos.y >= mPluginsTopSpace )
			updateMouseCursor( position.asFloat() );
	}

	if ( mShowFoldingRegion && !mFoldsAlwaysVisible ) {
		bool oldFoldVisible = mFoldsVisible;
		mFoldsVisible = localPos.x <= mPaddingPx.Left + getGutterWidth();
		if ( oldFoldVisible != mFoldsVisible )
			invalidateDraw();
	}

	return UIWidget::onMouseMove( position, flags );
}

Uint32 UICodeEditor::onMouseUp( const Vector2i& position, const Uint32& flags ) {
	mLastActivity.restart();
	for ( auto& plugin : mPlugins )
		if ( plugin->onMouseUp( this, position, flags ) )
			return UIWidget::onMouseUp( position, flags );

	if ( NULL == mFont )
		return UIWidget::onMouseUp( position, flags );

	bool minimapHover =
		mMinimapEnabled && getMinimapRect( getScreenStart() ).contains( position.asFloat() );

	Input* input = getInput();

	MouseBindings::Shortcut shortcut{ MouseAction::Up, flags, getInput()->getSanitizedModState() };

	if ( flags & EE_BUTTON_LMASK ) {
		stopMinimapDragging( position.asFloat() );
		if ( mMouseDown ) {
			mMouseDown = false;
			mMouseDownMinimap = false;
			input->captureMouse( false );
		}

		tryExecuteMouseBinding( shortcut );
		PrimarySelection::flush( this );
	} else if ( flags & EE_BUTTON_WDMASK ) {
		if ( getInput()->isKeyModPressed() ) {
			mDoc->execute( "font-size-shrink" );
		}
	} else if ( flags & EE_BUTTON_WUMASK ) {
		if ( getInput()->isKeyModPressed() ) {
			mDoc->execute( "font-size-grow" );
		}
	} else if ( !minimapHover && ( flags & EE_BUTTON_RMASK ) ) {
		Vector2f localPos( convertToNodeSpace( position.asFloat() ) );
		if ( localPos.x >= mPaddingPx.Left + getGutterWidth() && localPos.y >= mPluginsTopSpace )
			onCreateContextMenu( position, flags );
	} else if ( tryExecuteMouseBinding( shortcut ) )
		return UIWidget::onMouseUp( position, flags );

	return UIWidget::onMouseUp( position, flags );
}

Uint32 UICodeEditor::onMouseWheel( const Vector2f& offset, bool flipped ) {
	const Vector2i position =
		getEventDispatcher() ? getEventDispatcher()->getMousePos() : Vector2i::Zero;
	for ( auto& plugin : mPlugins )
		if ( plugin->onMouseWheel( this, position, offset, flipped ) )
			return 1;

	Input* input = getInput();
	if ( input->isKeyModPressed() )
		return 1;

	Vector2f delta;
	Float durationScale = 1.f;
	if ( input->isModState( KEYMOD_SHIFT ) && offset.y != 0.f ) {
		const Float factor = getWheelScrollFactor( offset.y );
		delta.x = -factor * mMouseWheelScroll;
		durationScale = std::abs( factor );
	} else {
		if ( offset.y != 0.f ) {
			const Float factor = getWheelScrollFactor( offset.y );
			delta.y = -factor * mMouseWheelScroll;
			durationScale = std::abs( factor );
		} else if ( offset.x != 0.f ) {
			const Float factor = getWheelScrollFactor( offset.x );
			delta.x = factor * mMouseWheelScroll;
			durationScale = std::abs( factor );
		}
	}
	return scrollBy( delta, durationScale ) ? 1 : 0;
}

Uint32 UICodeEditor::onMouseClick( const Vector2i& position, const Uint32& flags ) {
	mLastActivity.restart();
	for ( auto& plugin : mPlugins )
		if ( plugin->onMouseClick( this, position, flags ) )
			return UIWidget::onMouseClick( position, flags );

	if ( mMinimapEnabled ) {
		Rectf rect( getMinimapRect( getScreenStart() ) );
		if ( ( flags & EE_BUTTON_LMASK ) && rect.contains( position.asFloat() ) )
			return 1;
	}

	MouseBindings::Shortcut shortcut{ MouseAction::Click, flags,
									  getInput()->getSanitizedModState() };

	if ( tryExecuteMouseBinding( shortcut ) )
		return 1;

	if ( ( flags & EE_BUTTON_LMASK ) && getInput()->isKeyModPressed() ) {
		String link( checkMouseOverLink( position ) );
		if ( !link.empty() ) {
			Engine::instance()->openURI( link.toUtf8() );
			resetLinkOver( position );
		}
	} else if ( ( flags & EE_BUTTON_MMASK ) && isMouseOverMeOrChildren() && mFont ) {
		pastePrimarySelection( &position );
	}
	return 1;
}

Uint32 UICodeEditor::onMouseDoubleClick( const Vector2i& position, const Uint32& flags ) {
	mLastActivity.restart();
	for ( auto& plugin : mPlugins )
		if ( plugin->onMouseDoubleClick( this, position, flags ) )
			return UIWidget::onMouseDoubleClick( position, flags );

	if ( NULL == mFont )
		return 1;

	if ( mMinimapEnabled ) {
		Rectf rect( getMinimapRect( getScreenStart() ) );
		if ( ( flags & EE_BUTTON_LMASK ) && rect.contains( position.asFloat() ) )
			return 1;
	}

	MouseBindings::Shortcut shortcut{ MouseAction::DoubleClick, flags,
									  getInput()->getSanitizedModState() };

	if ( tryExecuteMouseBinding( shortcut ) )
		return 1;

	Vector2f localPos( convertToNodeSpace( position.asFloat() ) );
	if ( isTextSelectionEnabled() && ( flags & EE_BUTTON_LMASK ) &&
		 localPos.x >= mPaddingPx.Left + getGutterWidth() && localPos.y >= mPluginsTopSpace ) {
		mDoc->selectWord( false );
		mLastDoubleClick.restart();
		checkColorPickerAction();
	}
	return 1;
}

Uint32 UICodeEditor::onMouseOver( const Vector2i& position, const Uint32& flags ) {
	mLastActivity.restart();
	for ( auto& plugin : mPlugins )
		if ( plugin->onMouseOver( this, position, flags ) )
			return UIWidget::onMouseOver( position, flags );
	if ( getEventDispatcher()->getMouseOverNode() == this )
		updateMouseCursor( position.asFloat() );
	return UIWidget::onMouseOver( position, flags );
}

Uint32 UICodeEditor::onMouseLeave( const Vector2i& position, const Uint32& flags ) {
	mLastActivity.restart();
	if ( mMinimapHover ) {
		mMinimapHover = false;
		invalidateDraw();
	}
	if ( mFoldsVisible ) {
		invalidateDraw();
		mFoldsVisible = false;
	}
	for ( auto& plugin : mPlugins )
		if ( plugin->onMouseLeave( this, position, flags ) )
			return UIWidget::onMouseLeave( position, flags );
	getUISceneNode()->setCursor( Cursor::Arrow );
	return UIWidget::onMouseLeave( position, flags );
}

void UICodeEditor::checkColorPickerAction() {
	if ( !mEnableColorPickerOnSelection )
		return;
	String text( mDoc->getSelectedText() );
	TextRange range( mDoc->getSelection( true ) );
	if ( range.start().line() != range.end().line() )
		return;
	const String& line = mDoc->line( range.end().line() ).getText();
	bool isHash = range.start().column() > 0 &&
				  mDoc->line( range.start().line() ).getText()[range.start().column() - 1] == '#' &&
				  ( text.size() == 6 || text.size() == 8 ) && String::isHexNotation( text );
	bool isRgba = !isHash && text == "rgba" && range.end().column() < (Int64)line.size() - 1 &&
				  line[range.end().column()] == '(';
	bool isRgb = !isHash && !isRgba && text == "rgb" &&
				 range.end().column() < (Int64)line.size() - 1 && line[range.end().column()] == '(';
	if ( isHash || isRgb || isRgba ) {
		UIColorPicker* colorPicker = NULL;
		if ( isHash ) {
			colorPicker = UIColorPicker::NewModal( this, [this]( Color color ) {
				mDoc->replaceSelection( color.toHexString( false ) );
			} );
			colorPicker->setColor( Color( '#' + text ) );
		} else if ( isRgba || isRgb ) {
			TextPosition position =
				mDoc->getMatchingBracket( { range.start().line(), range.end().column() }, '(', ')',
										  TextDocument::MatchDirection::Forward );
			if ( position.isValid() ) {
				mDoc->setSelection( { position.line(), position.column() + 1 }, range.start() );
				colorPicker = UIColorPicker::NewModal( this, [this, isRgba]( Color color ) {
					mDoc->replaceSelection( isRgba || color.a != 255 ? color.toRgbaString()
																	 : color.toRgbString() );
				} );
				colorPicker->setColor( Color::fromString( mDoc->getSelectedText().toUtf8() ) );
			}
		}
		if ( colorPicker )
			colorPicker->getUIWindow()->on( Event::OnWindowClose, [this]( const Event* ) {
				if ( !SceneManager::instance()->isShuttingDown() )
					setFocus();
			} );
	}
}

Vector2f UICodeEditor::getRelativeScreenPosition( const TextPosition& pos ) {
	Vector2f startScroll( getScreenScroll() - getScreenPos() );
	auto offset = getTextPositionOffset( pos );
	return { static_cast<Float>( startScroll.x + offset.x ),
			 static_cast<Float>( startScroll.y + offset.y + getLineOffset() ) };
}

bool UICodeEditor::getShowLinesRelativePosition() const {
	return mShowLinesRelativePosition;
}

void UICodeEditor::showLinesRelativePosition( bool showLinesRelativePosition ) {
	mShowLinesRelativePosition = showLinesRelativePosition;
}

UIScrollBar* UICodeEditor::getVScrollBar() const {
	return mVScrollBar;
}

UIScrollBar* UICodeEditor::getHScrollBar() const {
	return mHScrollBar;
}

void UICodeEditor::drawCursor( const Vector2f& startScroll, const Float& lineHeight,
							   const TextPosition& cursor ) {
	if ( mCursorVisible && !mLocked && isTextSelectionEnabled() &&
		 !mDocView.isFolded( cursor.line(), true ) ) {
		auto offset = getTextPositionOffset( cursor, lineHeight, false, false,
											 Text::LigatureCaretMode::ClosestGlyph );
		Vector2f cursorPos( startScroll.x + offset.x, startScroll.y + offset.y + getLineOffset() );
		const Float thickness = PixelDensity::dpToPx( 2 );
		Float width = thickness;
		Float height = getFontHeight();
		Color color = Color( mCaretColor ).blendAlpha( mAlpha );
		if ( mCursorShape != CursorShape::Bar ) {
			width = eemax( width, getGlyphWidth() );
			// Tabs use one cell. For shaped text, prefer the next visual caret stop
			// when it is nearby and on this row, not across a bidi run or wrap.
			if ( !isMonospaceLine( cursor.line() ) && mDoc->getChar( cursor ) != '\t' ) {
				const auto next = mDoc->nextChar( cursor );
				if ( next.line() == cursor.line() && next != cursor ) {
					const auto end = getTextPositionOffset( next, lineHeight, true, false,
																Text::LigatureCaretMode::ClosestGlyph );
					const Float advance = end.x - offset.x;
					if ( end.y == offset.y && std::abs( advance ) >= 1.f &&
						 std::abs( advance ) <= width * 2.f ) {
						cursorPos.x += eemin( 0.f, advance );
						width = std::abs( advance );
					}
				}
			}
			if ( mCursorShape == CursorShape::Underline ) {
				const Float underlineHeight = eemin( thickness, height );
				cursorPos.y += height - underlineHeight;
				height = underlineHeight;
			} else {
				// The block is painted over the text, so keep the glyph readable.
				color.a /= 2;
			}
		}
		Primitives primitives;
		primitives.setColor( color );
		primitives.drawRectangle( Rectf( cursorPos, Sizef( width, height ) ) );
	}
}

void UICodeEditor::onSizeChange() {
	onAutoSize();
	invalidateEditor( false );
	invalidateLineWrapMaxWidth( false );
	if ( !mDocView.isWrapEnabled() || mLineWrapType == LineWrapType::LineBreakingColumn )
		invalidateLongestLineWidth();
	UIWidget::onSizeChange();
}

void UICodeEditor::onPaddingChange() {
	invalidateEditor( false );
	invalidateLineWrapMaxWidth( false );
	if ( !mDocView.isWrapEnabled() || mLineWrapType == LineWrapType::LineBreakingColumn )
		invalidateLongestLineWidth();
	UIWidget::onPaddingChange();
}

std::pair<size_t, Float> UICodeEditor::findLongestLineInRange( const TextRange& range ) {
	std::pair<size_t, Float> curRange{ mLongestLineIndex, mLongestLineWidth };
	if ( needsHorizontalLength() ) {
		Float longestLineWidth = 0;
		for ( Int64 lineIndex = range.start().line(); lineIndex <= range.end().line();
			  lineIndex++ ) {
			Float lineWidth = getLineWidth( lineIndex );
			if ( lineWidth > longestLineWidth ) {
				curRange.first = lineIndex;
				curRange.second = lineWidth;
				longestLineWidth = lineWidth;
			}
		}
	}
	return curRange;
}

void UICodeEditor::findLongestLine() {
	if ( needsHorizontalLength() ) {
		auto range = findLongestLineInRange( mDoc->getDocRange() );
		mLongestLineIndex = range.first;
		mLongestLineWidth = range.second;
	}
}

Float UICodeEditor::getLineWidth( const Int64& docLine ) {
	if ( docLine >= (Int64)mDoc->linesCount() || !mDocView.isLineVisible( docLine ) )
		return 0;

	bool isMonospaceLine = this->isMonospaceLine( docLine );

	if ( mDocView.isWrappedLine( docLine ) ) {
		auto vline = mDocView.getVisibleLineInfo( docLine );
		const auto& line = mDoc->line( docLine ).getText();
		Float width = 0;

		if ( !isMonospaceLine ) {
			auto found = mLinesWidthCache.find( docLine );
			if ( found != mLinesWidthCache.end() &&
				 mDoc->getLineHash( docLine ) == found->second.first )
				return found->second.second;
		}

		for ( size_t i = 0; i < vline.visualLines.size(); i++ ) {
			auto pos = vline.visualLines[i].column();
			auto len =
				i + 1 < vline.visualLines.size() ? vline.visualLines[i + 1].column() : line.size();
			auto vlineStr = line.view().substr( pos, len - pos );
			auto curWidth =
				getTextWidth( vlineStr, isMonospaceLine, {},
							  mDoc->line( docLine ).getTextHints() | getWidgetTextDrawHints() );
			width = eemax( width, curWidth );
		}

		if ( !isMonospaceLine ) {
			mLinesWidthCache[docLine] = { line.getHash(), width };
		}

		return width;
	}

	if ( !isMonospaceLine ) {
		auto& line = mDoc->line( docLine );
		auto found = mLinesWidthCache.find( docLine );
		if ( found != mLinesWidthCache.end() && line.getHash() == found->second.first )
			return found->second.second;
		Float width = getTextWidth( line.getText(), {}, mTabStops ? 0 : std::optional<Float>{},
									line.getTextHints() | getWidgetTextDrawHints() );
		mLinesWidthCache[docLine] = { line.getHash(), width };
		return width;
	}

	return getTextWidth( mDoc->line( docLine ).getText(), isMonospaceLine,
						 mTabStops ? 0 : std::optional<Float>{},
						 mDoc->line( docLine ).getTextHints() | getWidgetTextDrawHints() );
}

void UICodeEditor::updateScrollBar() {
	if ( mUpdatingScrollBar )
		return;
	mUpdatingScrollBar = true;

	Int64 notVisibleLineCount = (Int64)getTotalVisibleLines() - (Int64)getViewPortLineCount().y;

	mHScrollBar->setEnabled( false );
	mHScrollBar->setVisible( false );

	mVScrollBar->setPixelsHeight( editorHeight() );

	if ( mHorizontalScrollBarEnabled ) {
		mHScrollBar->setPixelsPosition( mPaddingPx.Left,
										mSize.getHeight() - mPaddingPx.Bottom -
											mHScrollBar->getPixelsSize().getHeight() );
		mHScrollBar->setPixelsWidth( editorWidth() -
									 ( mVerticalScrollBarEnabled && notVisibleLineCount > 0
										   ? mVScrollBar->getPixelsSize().getWidth()
										   : 0 ) );
		Float viewPortWidth = getViewportWidth();
		mHScrollBar->setPageStep( viewPortWidth / mLongestLineWidth );
		mHScrollBar->setClickStep( 0.2f );
		bool showHScroll =
			mLongestLineWidth > viewPortWidth &&
			( !mDocView.isWrapEnabled() || mLineWrapType == LineWrapType::LineBreakingColumn );
		bool wasVisible = mHScrollBar->isVisible();
		mHScrollBar->setEnabled( showHScroll );
		mHScrollBar->setVisible( showHScroll );

		if ( wasVisible != showHScroll ) {
			// Must be updated because the horizontal scrollbar affects the visible lines count
			notVisibleLineCount = (Int64)getTotalVisibleLines() - (Int64)getViewPortLineCount().y;
		}
	}

	mVScrollBar->setPixelsPosition( mSize.getWidth() - mVScrollBar->getPixelsSize().getWidth(),
									mPaddingPx.Top );
	mVScrollBar->setPageStep( getViewPortLineCount().y / (float)mDocView.getVisibleLinesCount() );
	mVScrollBar->setClickStep( 0.2f );
	bool wasVScrollVisible = mVScrollBar->isVisible();
	bool showVScroll = mVerticalScrollBarEnabled && notVisibleLineCount > 0;
	mVScrollBar->setEnabled( showVScroll );
	mVScrollBar->setVisible( showVScroll );

	if ( wasVScrollVisible != showVScroll &&
		 ( mDocView.isWrapEnabled() || mLineWrapType == LineWrapType::LineBreakingColumn ) ) {
		invalidateLineWrapMaxWidth( false );
	}

	setScrollY( mScroll.y );
	syncScrollBarValues();
	mUpdatingScrollBar = false;

	onAutoSize();
}

void UICodeEditor::goToLine( const TextPosition& position, bool centered, bool forceExactPosition,
							 bool scrollX ) {
	mDoc->setSelection( position );
	scrollTo( mDoc->getSelection().start(), centered, forceExactPosition, scrollX );
}

bool UICodeEditor::getAutoCloseBrackets() const {
	return mDoc->getAutoCloseBrackets();
}

void UICodeEditor::setAutoCloseBrackets( bool autoCloseBrackets ) {
	mDoc->setAutoCloseBrackets( autoCloseBrackets );
}

bool UICodeEditor::getInteractiveLinks() const {
	return mInteractiveLinks;
}

void UICodeEditor::setInteractiveLinks( bool newInteractiveLinks ) {
	mInteractiveLinks = newInteractiveLinks;
}

UILoader* UICodeEditor::getLoader() {
	if ( nullptr == mLoader )
		mLoader = UILoader::New();
	return mLoader;
}

bool UICodeEditor::getDisplayLoaderIfDocumentLoading() const {
	return mDisplayLoaderIfDocumentLoading;
}

void UICodeEditor::setDisplayLoaderIfDocumentLoading( bool newDisplayLoaderIfDocumentLoading ) {
	mDisplayLoaderIfDocumentLoading = newDisplayLoaderIfDocumentLoading;
	if ( !mDisplayLoaderIfDocumentLoading && mLoader != nullptr && mLoader->isVisible() ) {
		mLoader->setVisible( false );
		mLoader->close();
		mLoader = nullptr;
	}
}

size_t UICodeEditor::getMenuIconSize() const {
	return mMenuIconSize;
}

void UICodeEditor::setMenuIconSize( size_t menuIconSize ) {
	mMenuIconSize = menuIconSize;
}

bool UICodeEditor::getCreateDefaultContextMenuOptions() const {
	return mCreateDefaultContextMenuOptions;
}

void UICodeEditor::setCreateDefaultContextMenuOptions( bool createDefaultContextMenuOptions ) {
	mCreateDefaultContextMenuOptions = createDefaultContextMenuOptions;
}

void UICodeEditor::openContainingFolder() {
	Engine::instance()->openURI( mDoc->getFileInfo().getDirectoryPath() );
}

void UICodeEditor::copyContainingFolderPath() {
	getUISceneNode()->getWindow()->getClipboard()->setText(
		mDoc->getFileInfo().getDirectoryPath() );
}

void UICodeEditor::copyFilePath( bool copyPosition ) {
	auto clipboard = getUISceneNode()->getWindow()->getClipboard();
	if ( copyPosition )
		clipboard->setText( mDoc->getFilePath() + mDoc->getSelection().start().toPositionString() );
	else
		clipboard->setText( mDoc->getFilePath() );
}

void UICodeEditor::scrollToCursor( bool centered ) {
	scrollTo( mDoc->getSelection().start(), centered );
}

void UICodeEditor::updateEditor() {
	mDoc->setPageSize( getViewPortLineCount().y );
	if ( !mDisableScrollInvalidation && mDirtyScroll && mDoc->getActiveClient() == this )
		scrollTo( mDoc->getSelection().start() );

	updateScrollBar();
	mDirtyEditor = false;
	mDirtyScroll = false;
}

void UICodeEditor::onDocumentTextChanged( const DocumentContentChange& change ) {
	invalidateDraw();
	mDocView.updateCache( change.range.start().line(), change.range.start().line(), 0 );

	if ( !change.text.empty() && !mDocView.isWrapEnabled() ) {
		static constexpr Int64 MAX_SYNCHRONOUS_LONGEST_LINE_SCAN = 64;
		static constexpr std::size_t MAX_SYNCHRONOUS_LONGEST_LINE_LENGTH = 4096;
		bool largeChange = change.text.size() > MAX_SYNCHRONOUS_LONGEST_LINE_LENGTH ||
						   change.range.end().line() - change.range.start().line() + 1 >
							   MAX_SYNCHRONOUS_LONGEST_LINE_SCAN;
		if ( !largeChange ) {
			for ( Int64 line = change.range.start().line(); line <= change.range.end().line();
				  ++line ) {
				if ( mDoc->getLineLength( line ) > MAX_SYNCHRONOUS_LONGEST_LINE_LENGTH ) {
					largeChange = true;
					break;
				}
			}
		}
		if ( !largeChange ) {
			Int64 insertedLines = 1;
			for ( auto chr : change.text ) {
				if ( chr == '\n' && ++insertedLines > MAX_SYNCHRONOUS_LONGEST_LINE_SCAN ) {
					largeChange = true;
					break;
				}
			}
		}
		if ( !largeChange ) {
			auto range = findLongestLineInRange( change.range );
			if ( range.second > mLongestLineWidth ) {
				mLongestLineIndex = range.first;
				mLongestLineWidth = range.second;
			}
		} else {
			// Unbounded synchronous measurement makes large pastes and document loads block on
			// too many lines or one extremely long line, including in editors that are currently
			// hidden. Reuse the existing debounced full-document update; visible editors will
			// measure once after the change.
			invalidateLongestLineWidth();
		}
	} else {
		invalidateLongestLineWidth();
	}

	findRegionsDelayed();
	checkMatchingBrackets();
	sendCommonEvent( Event::OnTextChanged );
	notifyAccessibilityTextChanged( &change );
	notifyAccessibilityEvent( AccessibilityEvent::ValueChanged );
}

void UICodeEditor::onDocumentCursorChange( const Doc::TextPosition& ) {
	if ( deferDocumentNotification( DeferredCursorChange ) )
		return;
	resetCursor();
	checkMatchingBrackets();
	invalidateEditor();
	updateIMELocation();
	invalidateDraw();
	onCursorPosChange();
}

void UICodeEditor::onDocumentInterestingCursorChange( const TextPosition& ) {
	sendCommonEvent( Event::OnCursorPosChangeInteresting );
	invalidateDraw();
}

void UICodeEditor::onDocumentSelectionChange( const Doc::TextRange& ) {
	if ( deferDocumentNotification( DeferredSelectionChange ) )
		return;
	// Publish from the view handling input, including its context menu. Read all cursors
	// after debouncing so a selection notification never has to scan the cursor list.
	const auto& selections = mDoc->getSelections();
	if ( ( hasFocus() || ( mCurrentMenu && mCurrentMenu->hasFocusWithin() ) ) &&
		 isTextSelectionEnabled() && !mDoc->isLoading() &&
		 ( selections.size() > 1 ||
		   ( !selections.empty() && selections.front().hasSelection() ) ) ) {
		PrimarySelection::schedule( *this, *this, []( const UICodeEditor& editor, String& text ) {
			if ( editor.isTextSelectionEnabled() && !editor.mDoc->isLoading() )
				editor.mDoc->getAllSelectedTextToBuffer( text );
		} );
	} else {
		PrimarySelection::cancel( this );
	}
	resetCursor();
	invalidateDraw();
	sendCommonEvent( Event::OnSelectionChanged );
	notifyAccessibilityEvent( AccessibilityEvent::SelectionChanged );
}

void UICodeEditor::onDocumentLineCountChange( const size_t& lastCount, const size_t& newCount ) {
	updateScrollBar();

	if ( Math::countDigits( (Int64)lastCount ) != Math::countDigits( (Int64)newCount ) )
		invalidateLineWrapMaxWidth( false );

	if ( !mDocView.isWrapEnabled() )
		sendCommonEvent( Event::OnVisibleLinesCountChange );
}

void UICodeEditor::onDocumentLineChanged( const Int64& lineNumber ) {
	mDoc->getHighlighter()->invalidate( lineNumber );

	updateHighlightWordCache();
}

void UICodeEditor::onDocumentUndoRedo( const TextDocument::UndoRedo& ) {
	onDocumentSelectionChange( {} );
	DocEvent event( this, mDoc.get(), Event::OnDocumentUndoRedo );
	sendEvent( &event );
}

void UICodeEditor::onDocumentSaved( TextDocument* doc ) {
	DocEvent event( this, doc, Event::OnDocumentSave );
	sendEvent( &event );
}

void UICodeEditor::onDocumentMoved( TextDocument* doc ) {
	DocEvent event( this, doc, Event::OnDocumentMoved );
	sendEvent( &event );
	refreshTag();
}

void UICodeEditor::onDocumentClosed( TextDocument* doc ) {
	getUISceneNode()->removeActionsByTag( mTagFoldRange );
	DocEvent event( this, doc, Event::OnDocumentClosed );
	sendEvent( &event );
}

void UICodeEditor::onDocumentLineMove( const Int64& fromLine, const Int64& toLine,
									   const Int64& numLines ) {
	mDocView.updateCache( fromLine, toLine, numLines );

	if ( !mColorBoxesCache.empty() ) {
		Int64 linesCount = mDoc->linesCount();
		if ( numLines > 0 ) {
			for ( Int64 i = linesCount - 1; i >= fromLine; --i ) {
				auto lineIt = mColorBoxesCache.find( i - numLines );
				if ( lineIt != mColorBoxesCache.end() ) {
					const auto& line = lineIt->second;
					if ( line.first == mDoc->getLineHash( i ) ) {
						auto nl = mColorBoxesCache.extract( lineIt );
						nl.key() = i;
						mColorBoxesCache.insert( std::move( nl ) );
					}
				}
			}
		} else if ( numLines < 0 ) {
			for ( Int64 i = fromLine; i < linesCount; i++ ) {
				auto lineIt = mColorBoxesCache.find( i - numLines );
				if ( lineIt != mColorBoxesCache.end() &&
					 lineIt->second.first == mDoc->getLineHash( i ) ) {
					auto nl = mColorBoxesCache.extract( lineIt );
					nl.key() = i;
					mColorBoxesCache[i] = std::move( nl.mapped() );
				}
			}
		}
	}

	if ( !mFont || ( mFont->isMonospace() && getLigatureFeatures() == 0 ) ||
		 mLinesWidthCache.empty() )
		return;

	Int64 linesCount = mDoc->linesCount();
	if ( numLines > 0 ) {
		for ( Int64 i = linesCount - 1; i >= fromLine; --i ) {
			auto lineIt = mLinesWidthCache.find( i - numLines );
			if ( lineIt != mLinesWidthCache.end() ) {
				const auto& line = lineIt->second;
				if ( line.first == mDoc->getLineHash( i ) ) {
					auto nl = mLinesWidthCache.extract( lineIt );
					nl.key() = i;
					mLinesWidthCache.insert( std::move( nl ) );
				}
			}
		}
	} else if ( numLines < 0 ) {
		for ( Int64 i = fromLine; i < linesCount; i++ ) {
			auto lineIt = mLinesWidthCache.find( i - numLines );
			if ( lineIt != mLinesWidthCache.end() &&
				 lineIt->second.first == mDoc->getLineHash( i ) ) {
				auto nl = mLinesWidthCache.extract( lineIt );
				nl.key() = i;
				mLinesWidthCache[i] = std::move( nl.mapped() );
			}
		}
	}
}

void UICodeEditor::onDocumentDirtyOnFileSystem( TextDocument* doc ) {
	DocEvent event( this, doc, Event::OnDocumentDirtyOnFileSystem );
	sendEvent( &event );
}

DocumentLineRange UICodeEditor::getDocumentLineRange() const {
	auto visibleLineRange = getVisibleLineRange();
	return DocumentLineRange( mDocView.getVisibleIndexPosition( visibleLineRange.first ).line(),
							  mDocView.getVisibleIndexPosition( visibleLineRange.second ).line() );
}

DocumentViewLineRange UICodeEditor::getVisibleLineRange() const {
	Float lineHeight = getLineHeight();
	VisibleIndex minLine =
		static_cast<VisibleIndex>( eemax( 0.f, eefloor( mScroll.y / lineHeight ) ) );
	VisibleIndex maxLine = static_cast<VisibleIndex>(
		eemin( eemax( getTotalVisibleLines() - 1.f, 0.f ),
			   eefloor( ( editorHeight() + mScroll.y ) / lineHeight ) + 1 ) );
	return { minLine, maxLine };
}

TextRange UICodeEditor::getVisibleRange() const {
	auto visibleLineRange = getDocumentLineRange();
	return mDoc->sanitizeRange( TextRange(
		TextPosition( visibleLineRange.first, 0 ),
		TextPosition(
			visibleLineRange.second,
			mDoc->endOfLine( { static_cast<Int64>( visibleLineRange.second ), 0 } ).column() ) ) );
}

int UICodeEditor::getVisibleLinesCount() const {
	return eefloor( editorHeight() / getLineHeight() ) + 1;
}

const StyleSheetLength& UICodeEditor::getLineSpacing() const {
	return mLineSpacing;
}

void UICodeEditor::setLineSpacing( const StyleSheetLength& lineSpace ) {
	if ( lineSpace != mLineSpacing ) {
		mLineSpacing = lineSpace;
		invalidateDraw();
	}
}

void UICodeEditor::scrollTo( TextPosition position, bool centered, bool forceExactPosition,
							 bool scrollX ) {
	scrollTo( { position, position }, centered, forceExactPosition, scrollX );
}

void UICodeEditor::scrollToVisibleIndex( Int64 visibleIndex, bool centered,
										 bool forceExactPosition ) {
	Rectf scrollArea = getVisibleScrollArea();
	Float lineHeight = getLineHeight();
	Int64 minDistance = mHScrollBar->isVisible() ? 3 : 2;
	scrollArea.Top += lineHeight;
	scrollArea.Bottom = eemax( scrollArea.Top, scrollArea.Bottom - minDistance * lineHeight );

	Vector2f offsetEnd{ 0.f, static_cast<Float>( mDocView.getLineYOffset(
								 static_cast<VisibleIndex>( visibleIndex ), lineHeight ) ) };

	// Vertical Scroll
	Float halfScreenSize = eefloor( getViewportDimensions().getHeight() * 0.5f );
	if ( centered || forceExactPosition ) {
		setScrollY(
			eeclamp( offsetEnd.y - ( centered ? halfScreenSize : 0 ), 0.f, getMaxScroll().y ) );
	} else if ( offsetEnd.y < scrollArea.Top ) {
		setScrollY( eeclamp( offsetEnd.y - lineHeight, 0.f, getMaxScroll().y ) );
	} else if ( offsetEnd.y > scrollArea.Bottom - lineHeight ) {
		setScrollY(
			eeclamp( offsetEnd.y - scrollArea.getHeight() - lineHeight, 0.f, getMaxScroll().y ) );
	}
}

void UICodeEditor::scrollTo( TextRange position, bool centered, bool forceExactPosition,
							 bool scrollX ) {
	position.normalize();
	Vector2f offsetStart = getTextPositionOffset( position.start() ).asFloat();
	Vector2f offsetEnd = getTextPositionOffset( position.end() ).asFloat();

	if ( scrollX && mLongestLineWidthDirty && offsetEnd.x > mLongestLineWidth &&
		 offsetEnd.x > mScroll.x + getViewportWidth() && needsHorizontalLength() ) {
		// A new document may still be waiting for the deferred width scan. Measure only
		// the destination line so an explicit scroll can reveal it immediately.
		const Float width = getLineWidth( position.end().line() );
		if ( width > mLongestLineWidth ) {
			mLongestLineWidth = width;
			mLongestLineIndex = position.end().line();
			updateScrollBar();
		}
	}

	Rectf scrollArea = getVisibleScrollArea();
	Float lineHeight = getLineHeight();
	Int64 minDistance = mHScrollBar->isVisible() ? 3 : 2;
	scrollArea.Top += lineHeight;
	scrollArea.Bottom = eemax( scrollArea.Top, scrollArea.Bottom - minDistance * lineHeight );

	if ( forceExactPosition || !scrollArea.contains( offsetEnd ) ) {
		// Vertical Scroll
		Float halfScreenSize = eefloor( getViewportDimensions().getHeight() * 0.5f );
		if ( forceExactPosition || centered ) {
			setScrollY(
				eeclamp( offsetEnd.y - ( centered ? halfScreenSize : 0 ), 0.f, getMaxScroll().y ) );
		} else if ( offsetEnd.y < scrollArea.Top ) {
			setScrollY( eeclamp( offsetEnd.y - lineHeight, 0.f, getMaxScroll().y ) );
		} else if ( offsetEnd.y > scrollArea.Bottom - lineHeight ) {
			setScrollY( eeclamp( offsetEnd.y - scrollArea.getHeight() - lineHeight, 0.f,
								 getMaxScroll().y ) );
		}
	}

	// Horizontal Scroll
	if ( !scrollX )
		return;
	Float minVisibility = getGlyphWidth();
	Float viewPortWidth = getViewportWidth();
	if ( viewPortWidth == 0 )
		return;
	if ( offsetEnd.x + minVisibility > mScroll.x + viewPortWidth ) {
		setScrollX( eefloor( eemax( 0.f, offsetEnd.x + minVisibility - viewPortWidth ) ) );
	} else if ( offsetEnd.x < mScroll.x ) {
		if ( offsetEnd.x - minVisibility < viewPortWidth )
			setScrollX( 0.f );
		else {
			Float offsetXStart = offsetStart.x;
			setScrollX( eefloor( eemax( 0.f, offsetXStart - minVisibility ) ) );
		}
	}
}

const UICodeEditor::MinimapConfig& UICodeEditor::getMinimapConfig() const {
	return mMinimapConfig;
}

void UICodeEditor::setMinimapConfig( const UICodeEditor::MinimapConfig& minimapConfig ) {
	mMinimapConfig = minimapConfig;
}

bool UICodeEditor::isMinimapShown() const {
	return mMinimapEnabled;
}

void UICodeEditor::showMinimap( bool showMinimap ) {
	if ( showMinimap != mMinimapEnabled ) {
		mMinimapEnabled = showMinimap;
		invalidateLineWrapMaxWidth( true );
	}
}

bool UICodeEditor::setScrollX( const Float& val, bool emitEvent ) {
	if ( !mApplyingScrollController )
		stopScrollController();
	Float oldVal = mScroll.x;
	mScroll.x = eefloor( eeclamp<Float>( val, 0.f, getMaxScroll().x ) );
	if ( oldVal != mScroll.x ) {
		invalidateDraw();
		updateIMELocation();
		if ( emitEvent )
			sendCommonEvent( Event::OnScrollChange );
		if ( mHorizontalScrollBarEnabled && emitEvent )
			mHScrollBar->setValue( mScroll.x / getMaxScroll().x, false );
		return true;
	}
	return false;
}

bool UICodeEditor::setScrollY( const Float& val, bool emitEvent ) {
	if ( !mApplyingScrollController )
		stopScrollController();
	Float oldVal = mScroll.y;
	mScroll.y = eefloor( eeclamp<Float>( val, 0, getMaxScroll().y ) );
	if ( oldVal != mScroll.y ) {
		invalidateDraw();
		updateIMELocation();
		if ( emitEvent )
			sendCommonEvent( Event::OnScrollChange );
		if ( mVerticalScrollBarEnabled && emitEvent )
			mVScrollBar->setValue( mScroll.y / getMaxScroll().y, false );
		return true;
	}
	return false;
}

Vector2d UICodeEditor::getTextPositionOffset( const TextPosition& position,
											  std::optional<Float> lineHeight,
											  bool allowVisualLineEnd, bool visualizeNewLine,
											  Text::LigatureCaretMode ligatureCaretMode ) const {
	double lh = lineHeight ? *lineHeight : getLineHeight();
	if ( mDocView.isWrappedLine( position.line() ) ) {
		auto info = mDocView.getVisibleLineRange( position, allowVisualLineEnd );
		auto firstWrappedIndex = mDocView.toVisibleIndex( position.line() );
		Float offsetX =
			( info.visibleIndex != firstWrappedIndex ? mDocView.getLinePadding( position.line() )
													 : 0.f );
		double offsetY = mDocView.getLineYOffset( info.visibleIndex, lh );
		if ( !isMonospaceLine( position.line() ) ) {
			if ( !info.range.isValid() )
				return {};
			const auto& line = mDoc->line( position.line() ).getText();
			auto partialLine =
				line.view().substr( info.range.start().column(), info.range.end().column() );
			Float x =
				Text::findCharacterPos(
					position.column() - info.range.start().column(), mFont, getCharacterSize(),
					partialLine, mFontStyleConfig.Style, mTabWidth,
					mFontStyleConfig.OutlineThickness, mTabStops ? 0 : std::optional<Float>(),
					false, mDoc->line( position.line() ).getTextHints() | getWidgetTextDrawHints(),
					mTextDirection, {}, ligatureCaretMode )
					.x;
			if ( visualizeNewLine && allowVisualLineEnd &&
				 position.column() == (Int64)mDoc->line( position.line() ).getText().size() - 1 )
				x += getGlyphWidth();
			return { x + offsetX, offsetY };
		}
		const String& line = mDoc->line( position.line() ).getText();
		Float glyphWidth = getGlyphWidth();
		Float x = 0;
		Int64 maxCol = eemin( position.column(), info.range.end().column() );
		for ( auto i = info.range.start().column(); i < maxCol; i++ ) {
			if ( line[i] == '\t' ) {
				x += Text::tabAdvance( glyphWidth, mTabWidth,
									   mTabStops ? x : std::optional<Float>{} );
			} else if ( visualizeNewLine || ( line[i] != '\n' && line[i] != '\r' ) ) {
				x += glyphWidth;
			}
		}
		if ( visualizeNewLine && allowVisualLineEnd &&
			 position.column() == (Int64)mDoc->line( position.line() ).getText().size() - 1 )
			x += glyphWidth;
		return { x + offsetX, offsetY };
	}

	double offsetY = mDocView.getLineYOffset( position.line(), lh );
	if ( !isMonospaceLine( position.line() ) ) {
		bool isLastChar =
			position.column() == (Int64)mDoc->line( position.line() ).getText().size();
		Float x =
			Text::findCharacterPos(
				isLastChar ? position.column() - 1 : position.column(), mFont, getCharacterSize(),
				mDoc->line( position.line() ).getText(), mFontStyleConfig.Style, mTabWidth,
				mFontStyleConfig.OutlineThickness, mTabStops ? 0 : std::optional<Float>(), false,
				mDoc->line( position.line() ).getTextHints() | getWidgetTextDrawHints(),
				mTextDirection, {}, ligatureCaretMode )
				.x;
		if ( visualizeNewLine && isLastChar )
			x += getGlyphWidth();
		return { x, offsetY };
	}

	const String& line = mDoc->line( position.line() ).getText();
	Float glyphWidth = getGlyphWidth();
	Float x = 0;
	Int64 maxCol = eemin( (Int64)line.size(), position.column() );
	for ( auto i = 0; i < maxCol; i++ ) {
		if ( line[i] == '\t' ) {
			x += Text::tabAdvance( glyphWidth, mTabWidth, mTabStops ? x : std::optional<Float>{} );
		} else if ( visualizeNewLine || ( line[i] != '\n' && line[i] != '\r' ) ) {
			x += glyphWidth;
		}
	}
	return { x, offsetY };
}

template <typename StringType> size_t UICodeEditor::characterWidth( const StringType& str ) const {
	Int64 cc = str.size();
	Int64 count = 0;
	for ( Int64 i = 0; i < cc; i++ )
		count += str[i] == '\t' ? mTabWidth : 1;
	return count;
}

size_t UICodeEditor::characterWidth( const String& str ) const {
	return characterWidth<String>( str );
}

Float UICodeEditor::getTextWidth( const String& text, std::optional<Float> tabOffset,
								  Uint32 textHints ) const {
	return getTextWidth<String>( text, false, tabOffset, textHints );
}

size_t UICodeEditor::characterWidth( const String::View& str ) const {
	return characterWidth<String::View>( str );
}

Float UICodeEditor::getTextWidth( const String::View& text, std::optional<Float> tabOffset,
								  Uint32 textHints ) const {
	return getTextWidth<String::View>( text, false, tabOffset, textHints );
}

Float UICodeEditor::getTextWidth( const String& text, bool fromMonospaceLine,
								  std::optional<Float> tabOffset, Uint32 textHints ) const {
	return getTextWidth<String>( text, fromMonospaceLine, tabOffset, textHints );
}

Float UICodeEditor::getTextWidth( const String::View& text, bool fromMonospaceLine,
								  std::optional<Float> tabOffset, Uint32 textHints ) const {
	return getTextWidth<String::View>( text, fromMonospaceLine, tabOffset, textHints );
}

template <typename StringType>
Float UICodeEditor::getTextWidth( const StringType& line, bool fromMonospaceLine,
								  std::optional<Float> tabOffset, Uint32 textHints ) const {
	if ( !fromMonospaceLine && isNotMonospace() ) {
		return Text::getTextWidth( mFont, getCharacterSize(), line, mFontStyleConfig.Style,
								   mTabWidth, 0.f, textHints, mTextDirection, tabOffset );
	}

	Float glyphWidth = getGlyphWidth();
	size_t len =
		line.length() ? ( line[line.length() - 1] == '\n' ? line.length() - 1 : line.length() ) : 0;
	Float x = 0;
	for ( size_t i = 0; i < len; i++ )
		x +=
			( line[i] == '\t' )
				? Text::tabAdvance( glyphWidth, mTabWidth,
									mTabStops ? ( x + ( tabOffset ? *tabOffset : 0 ) ) : tabOffset )
				: glyphWidth;
	return x;
}

Vector2d UICodeEditor::getTextPositionOffsetSanitized( TextPosition position,
													   std::optional<Float> lineHeight ) const {
	position.setLine( eeclamp<Int64>( position.line(), 0L, mDoc->linesCount() - 1 ) );
	// This is different from sanitizePosition, since allows the last character.
	position.setColumn(
		eeclamp<Int64>( position.column(), 0L,
						eemax<Int64>( 0, position.line() < static_cast<Int64>( mDoc->linesCount() )
											 ? mDoc->line( position.line() ).size()
											 : 0 ) ) );
	return getTextPositionOffset( position, lineHeight );
}

const bool& UICodeEditor::isLocked() const {
	return mLocked;
}

void UICodeEditor::setLocked( bool locked ) {
	if ( mLocked != locked ) {
		mLocked = locked;
		if ( !mLocked ) {
			if ( hasFocus() ) {
				resetCursor();
				getUISceneNode()->getWindow()->startTextInput();
				mDoc->setActiveClient( this );
				updateIMELocation();
			} else {
				mCursorVisible = false;
			}
		}
		invalidateDraw();
	}
}

const Color& UICodeEditor::getLineNumberFontColor() const {
	return mLineNumberFontColor;
}

void UICodeEditor::setLineNumberFontColor( const Color& lineNumberFontColor ) {
	if ( lineNumberFontColor != mLineNumberFontColor ) {
		mLineNumberFontColor = lineNumberFontColor;
		invalidateDraw();
	}
}

const Color& UICodeEditor::getLineNumberActiveFontColor() const {
	return mLineNumberActiveFontColor;
}

void UICodeEditor::setLineNumberActiveFontColor( const Color& lineNumberActiveFontColor ) {
	if ( mLineNumberActiveFontColor != lineNumberActiveFontColor ) {
		mLineNumberActiveFontColor = lineNumberActiveFontColor;
		invalidateDraw();
	}
}

KeyBindings& UICodeEditor::getKeyBindings() {
	return mKeyBindings;
}

KeyBindings* UICodeEditor::getOwnKeyBindings() {
	return &mKeyBindings;
}

MouseBindings& UICodeEditor::getMouseBindings() {
	return mMouseBindings;
}

void UICodeEditor::setKeyBindings( const KeyBindings& keyBindings ) {
	mKeyBindings = keyBindings;
}

void UICodeEditor::addKeyBindingString( const std::string& shortcut, const std::string& command,
										const bool& allowLocked ) {
	mKeyBindings.addKeybindString( shortcut, command );
	if ( allowLocked )
		mUnlockedCmd.insert( command );
}

void UICodeEditor::addKeyBinding( const KeyBindings::Shortcut& shortcut, const std::string& command,
								  const bool& allowLocked ) {
	mKeyBindings.addKeybind( shortcut, command );
	if ( allowLocked )
		mUnlockedCmd.insert( command );
}

void UICodeEditor::replaceKeyBindingString( const std::string& shortcut, const std::string& command,
											const bool& allowLocked ) {
	mKeyBindings.replaceKeybindString( shortcut, command );
	if ( allowLocked )
		mUnlockedCmd.insert( command );
}

void UICodeEditor::replaceKeyBinding( const KeyBindings::Shortcut& shortcut,
									  const std::string& command, const bool& allowLocked ) {
	mKeyBindings.replaceKeybind( shortcut, command );
	if ( allowLocked )
		mUnlockedCmd.insert( command );
}

void UICodeEditor::addKeyBindsString( const std::map<std::string, std::string>& binds,
									  const bool& allowLocked ) {
	mKeyBindings.addKeybindsString( binds );
	for ( const auto& bind : binds ) {
		if ( allowLocked ) {
			mUnlockedCmd.insert( bind.second );
		}
	}
}

void UICodeEditor::addKeyBinds( const KeyBindings::ShortcutMap& binds, const bool& allowLocked ) {
	mKeyBindings.addKeybinds( binds );
	for ( const auto& bind : binds ) {
		if ( allowLocked ) {
			mUnlockedCmd.insert( bind.second );
		}
	}
}

const bool& UICodeEditor::getHighlightCurrentLine() const {
	return mHighlightCurrentLine;
}

void UICodeEditor::setHighlightCurrentLine( const bool& highlightCurrentLine ) {
	if ( mHighlightCurrentLine != highlightCurrentLine ) {
		mHighlightCurrentLine = highlightCurrentLine;
		invalidateDraw();
	}
}

const Uint32& UICodeEditor::getLineBreakingColumn() const {
	return mLineBreakingColumn;
}

void UICodeEditor::setLineBreakingColumn( const Uint32& lineBreakingColumn ) {
	if ( lineBreakingColumn != mLineBreakingColumn ) {
		mLineBreakingColumn = lineBreakingColumn;
		invalidateDraw();
		if ( mLineWrapType == LineWrapType::LineBreakingColumn ) {
			if ( mLineBreakingColumn )
				invalidateLineWrapMaxWidth( false );
			else
				mLineWrapType = LineWrapType::Viewport;
		}
	}
}

void UICodeEditor::setColumnRulers( std::vector<Uint32> columns ) {
	columns.erase( std::remove( columns.begin(), columns.end(), 0 ), columns.end() );
	std::sort( columns.begin(), columns.end() );
	columns.erase( std::unique( columns.begin(), columns.end() ), columns.end() );
	if ( columns != mColumnRulers ) {
		mColumnRulers = std::move( columns );
		invalidateDraw();
	}
}

void UICodeEditor::addUnlockedCommand( const std::string& command ) {
	mUnlockedCmd.insert( command );
}

void UICodeEditor::removeUnlockedCommand( const std::string& command ) {
	mUnlockedCmd.erase( command );
}

void UICodeEditor::addUnlockedCommands( const std::vector<std::string>& commands ) {
	mUnlockedCmd.insert( commands.begin(), commands.end() );
}

void UICodeEditor::removeUnlockedCommands( const std::vector<std::string>& commands ) {
	for ( const auto& cmd : commands )
		removeUnlockedCommand( cmd );
}

bool UICodeEditor::isUnlockedCommand( const std::string& command ) {
	return mUnlockedCmd.find( command ) != mUnlockedCmd.end();
}

UICodeEditor* UICodeEditor::setFontShadowColor( const Color& color ) {
	if ( mFontStyleConfig.ShadowColor != color ) {
		mFontStyleConfig.ShadowColor = color;
		if ( mFontStyleConfig.ShadowColor != Color::Transparent )
			mFontStyleConfig.Style |= Text::Shadow;
		else
			mFontStyleConfig.Style &= ~Text::Shadow;
		invalidateDraw();
		onFontStyleChanged();
	}

	return this;
}

const Color& UICodeEditor::getFontShadowColor() const {
	return mFontStyleConfig.getFontShadowColor();
}

UICodeEditor* UICodeEditor::setFontShadowOffset( const Vector2f& offset ) {
	if ( mFontStyleConfig.ShadowOffset != offset ) {
		mFontStyleConfig.ShadowOffset = offset;
		invalidateDraw();
		onFontStyleChanged();
	}

	return this;
}

const Vector2f& UICodeEditor::getFontShadowOffset() const {
	return mFontStyleConfig.getFontShadowOffset();
}

void UICodeEditor::syncScrollBarValues() {
	const auto maxScroll = getMaxScroll();
	if ( mHorizontalScrollBarEnabled )
		mHScrollBar->setValue( maxScroll.x > 0.f ? mScroll.x / maxScroll.x : 0.f, false );
	if ( mVerticalScrollBarEnabled )
		mVScrollBar->setValue( maxScroll.y > 0.f ? mScroll.y / maxScroll.y : 0.f, false );
}

void UICodeEditor::setScroll( const Vector2f& val, bool emitEvent ) {
	setScrollX( val.x, emitEvent );
	setScrollY( val.y, emitEvent );
	if ( !emitEvent )
		syncScrollBarValues();
}

bool UICodeEditor::getShowLineEndings() const {
	return mShowLineEndings;
}

void UICodeEditor::setShowLineEndings( bool showLineEndings ) {
	if ( mShowLineEndings != showLineEndings ) {
		mShowLineEndings = showLineEndings;
		invalidateDraw();
	}
}

UICodeEditor* UICodeEditor::setFontStyle( const Uint32& fontStyle ) {
	if ( mFontStyleConfig.Style != fontStyle ) {
		mFontStyleConfig.Style = fontStyle;
		invalidateDraw();
		onFontStyleChanged();

		if ( auto* newFont = getUISceneNode()->reevaluateFontStyle(
				 mFontStyleConfig.Font, fontStyle,
				 ( fontStyle & Text::Bold ) ? FontWeight::Bold : FontWeight::Normal ) )
			setFont( newFont );
	}

	return this;
}

FontWeight UICodeEditor::getFontWeight() const {
	return mFontStyleConfig.Weight;
}

UICodeEditor* UICodeEditor::setFontWeight( const FontWeight& weight ) {
	mFontStyleConfig.Weight = weight;

	Uint32 weightStyle = ( weight >= FontWeight::SemiBold ) ? Text::Bold : 0;
	Uint32 newStyle = ( mFontStyleConfig.Style & ~Text::Bold ) | weightStyle;

	if ( mFontStyleConfig.Style != newStyle ) {
		mFontStyleConfig.Style = newStyle;
		invalidateDraw();
		onFontStyleChanged();

		if ( auto* newFont =
				 getUISceneNode()->reevaluateFontStyle( mFontStyleConfig.Font, newStyle, weight ) )
			setFont( newFont );
	}

	return this;
}

Uint32 UICodeEditor::getTextDecoration() const {
	Uint32 flags = mFontStyleConfig.Style;
	flags &= ~( Text::Style::Bold | Text::Style::Italic | Text::Style::Shadow );
	return flags;
}

UICodeEditor* UICodeEditor::setTextDecoration( const Uint32& textDecoration ) {
	if ( mFontStyleConfig.Style != textDecoration ) {
		mFontStyleConfig.Style &= ~( Text::Underlined | Text::StrikeThrough );
		mFontStyleConfig.Style |= textDecoration;
		invalidateDraw();
		onFontStyleChanged();
	}
	return this;
}

const Uint32& UICodeEditor::getFontStyle() const {
	return mFontStyleConfig.getFontStyle();
}

const Float& UICodeEditor::getOutlineThickness() const {
	return mFontStyleConfig.OutlineThickness;
}

UICodeEditor* UICodeEditor::setOutlineThickness( const Float& outlineThickness ) {
	if ( mFontStyleConfig.OutlineThickness != outlineThickness ) {
		mFontStyleConfig.OutlineThickness = outlineThickness;
		invalidateDraw();
		onFontStyleChanged();
	}

	return this;
}

const Color& UICodeEditor::getOutlineColor() const {
	return mFontStyleConfig.OutlineColor;
}

UICodeEditor* UICodeEditor::setOutlineColor( const Color& outlineColor ) {
	if ( mFontStyleConfig.OutlineColor != outlineColor ) {
		mFontStyleConfig.OutlineColor = outlineColor;
		invalidateDraw();
		onFontStyleChanged();
	}

	return this;
}

bool UICodeEditor::isTextSelectionEnabled() const {
	return 0 != ( mFlags & UI_TEXT_SELECTION_ENABLED );
}

void UICodeEditor::setTextSelection( const bool& active ) {
	if ( active ) {
		mFlags |= UI_TEXT_SELECTION_ENABLED;
	} else {
		mFlags &= ~UI_TEXT_SELECTION_ENABLED;
		PrimarySelection::cancel( this );
	}
}

bool UICodeEditor::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Locked:
			setLocked( attribute.asBool() );
			break;
		case PropertyId::Color:
			setFontColor( attribute.asColor() );
			break;
		case PropertyId::TextShadowColor: {
			setFontShadowColor( attribute.asColor() );
			break;
		}
		case PropertyId::TextShadowOffset:
			setFontShadowOffset( attribute.asVector2f() );
			break;
		case PropertyId::SelectionColor:
			setFontSelectedColor( attribute.asColor() );
			break;
		case PropertyId::SelectionBackColor:
			setFontSelectionBackColor( attribute.asColor() );
			break;
		case PropertyId::FontFamily: {
			Font* font = getUISceneNode()->getFontFromNamesList( attribute.value(), getFontStyle(),
																 getFontWeight() );
			if ( NULL != font && font->loaded() ) {
				setFont( font );
			}
			break;
		}
		case PropertyId::FontSize:
			setFontSize( lengthFromValue( attribute ) );
			break;
		case PropertyId::TextDecoration:
			setTextDecoration( attribute.asTextDecoration() );
			break;
		case PropertyId::FontStyle: {
			setFontStyle( attribute.asFontStyle() );
			break;
		}
		case PropertyId::FontWeight: {
			setFontWeight( Text::stringToFontWeight( attribute.value() ) );
			break;
		}
		case PropertyId::TextStrokeWidth:
			setOutlineThickness( lengthFromValue( attribute ) );
			break;
		case PropertyId::TextStrokeColor:
			setOutlineColor( attribute.asColor() );
			break;
		case PropertyId::TextSelection:
			setTextSelection( attribute.asBool() );
			break;
		case PropertyId::LineSpacing:
			setLineSpacing( attribute.asStyleSheetLength() );
			break;
		case PropertyId::EnableCodeEditorFlags:
			setCodeEditorFlags( attribute.asString(), true );
			break;
		case PropertyId::DisableCodeEditorFlags:
			setCodeEditorFlags( attribute.asString(), false );
			break;
		case PropertyId::LineWrapMode:
			setLineWrapMode( LineWrap::toLineWrapMode( attribute.asString() ) );
			break;
		case PropertyId::LineWrapType:
			setLineWrapType( LineWrap::toLineWrapType( attribute.asString() ) );
			break;
		case PropertyId::Text:
		case PropertyId::Value:
			mDoc->textInput( attribute.asString() );
			break;
		case PropertyId::BackgroundColor: {
			setBackgroundColor( attribute.asColor() );
			updateDynamicTheme();
			break;
		}
		default:
			return UITouchDraggableWidget::applyProperty( attribute );
	}

	return true;
}

std::string UICodeEditor::getPropertyString( const PropertyDefinition* propertyDef,
											 const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Locked:
			return isLocked() ? "true" : "false";
		case PropertyId::Color:
			return getFontColor().toHexString();
		case PropertyId::TextShadowColor:
			return getFontShadowColor().toHexString();
		case PropertyId::TextShadowOffset:
			return String::fromFloat( getFontShadowOffset().x ) + " " +
				   String::fromFloat( getFontShadowOffset().y );
		case PropertyId::SelectionColor:
			return getFontSelectedColor().toHexString();
		case PropertyId::SelectionBackColor:
			return getFontSelectionBackColor().toHexString();
		case PropertyId::FontFamily:
			return NULL != getFont() ? getUISceneNode()->getFontFamilyName( getFont() ) : "";
		case PropertyId::FontSize:
			return String::fromFloat( PixelDensity::pxToDp( getFontSize() ), "dp" );
		case PropertyId::TextDecoration:
			return Text::styleFlagToString( getTextDecoration() );
		case PropertyId::FontStyle:
			return Text::styleFlagToString( getFontStyle() );
		case PropertyId::FontWeight:
			return Text::fontWeightToString( mFontStyleConfig.Weight );
		case PropertyId::TextStrokeWidth:
			return pixelsLengthToString( getOutlineThickness() );
		case PropertyId::TextStrokeColor:
			return getOutlineColor().toHexString();
		case PropertyId::TextSelection:
			return isTextSelectionEnabled() ? "true" : "false";
		case PropertyId::LineSpacing:
			return getLineSpacing().toString();
		case PropertyId::EnableCodeEditorFlags:
			return getCodeEditorFlags( true );
		case PropertyId::DisableCodeEditorFlags:
			return getCodeEditorFlags( false );
		case PropertyId::LineWrapMode:
			return LineWrap::fromLineWrapMode( getLineWrapMode() );
		case PropertyId::LineWrapType:
			return LineWrap::fromLineWrapType( getLineWrapType() );
		case PropertyId::Text:
			return mDoc->getLineTextUtf8( 0 );
		default:
			return UITouchDraggableWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UICodeEditor::getPropertiesImplemented() const {
	auto props = UITouchDraggableWidget::getPropertiesImplemented();
	auto local = { PropertyId::Locked,
				   PropertyId::Color,
				   PropertyId::TextShadowColor,
				   PropertyId::TextShadowOffset,
				   PropertyId::SelectionColor,
				   PropertyId::SelectionBackColor,
				   PropertyId::FontFamily,
				   PropertyId::FontSize,
				   PropertyId::FontStyle,
				   PropertyId::TextStrokeWidth,
				   PropertyId::TextStrokeColor,
				   PropertyId::TextSelection,
				   PropertyId::LineSpacing,
				   PropertyId::EnableCodeEditorFlags,
				   PropertyId::DisableCodeEditorFlags,
				   PropertyId::LineWrapMode,
				   PropertyId::LineWrapType,
				   PropertyId::Text,
				   PropertyId::TextDecoration };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

const bool& UICodeEditor::getHighlightMatchingBracket() const {
	return mHighlightMatchingBracket;
}

void UICodeEditor::setHighlightMatchingBracket( const bool& highlightMatchingBracket ) {
	if ( highlightMatchingBracket != mHighlightMatchingBracket ) {
		mHighlightMatchingBracket = highlightMatchingBracket;
		checkMatchingBrackets();
		invalidateDraw();
	}
}

const Color& UICodeEditor::getMatchingBracketColor() const {
	return mMatchingBracketColor;
}

void UICodeEditor::setMatchingBracketColor( const Color& matchingBracketColor ) {
	if ( matchingBracketColor != mMatchingBracketColor ) {
		mMatchingBracketColor = matchingBracketColor;
		invalidateDraw();
	}
}

const bool& UICodeEditor::getHighlightSelectionMatch() const {
	return mHighlightSelectionMatch;
}

void UICodeEditor::setHighlightSelectionMatch( const bool& highlightSelection ) {
	if ( highlightSelection != mHighlightSelectionMatch ) {
		mHighlightSelectionMatch = highlightSelection;
		invalidateDraw();
	}
}

const Color& UICodeEditor::getSelectionMatchColor() const {
	return mSelectionMatchColor;
}

void UICodeEditor::setSelectionMatchColor( const Color& highlightSelectionMatchColor ) {
	if ( highlightSelectionMatchColor != mSelectionMatchColor ) {
		mSelectionMatchColor = highlightSelectionMatchColor;
		invalidateDraw();
	}
}

const bool& UICodeEditor::getEnableColorPickerOnSelection() const {
	return mEnableColorPickerOnSelection;
}

void UICodeEditor::setEnableColorPickerOnSelection( const bool& enableColorPickerOnSelection ) {
	mEnableColorPickerOnSelection = enableColorPickerOnSelection;
}

void UICodeEditor::setEnableInlineColorBoxes( const bool& enableInlineColorBoxes ) {
	if ( enableInlineColorBoxes != mEnableInlineColorBoxes ) {
		mEnableInlineColorBoxes = enableInlineColorBoxes;
		invalidateDraw();
	}
}

void UICodeEditor::setSyntaxDefinition( const SyntaxDefinition& definition ) {
	if ( &definition == &mDoc->getSyntaxDefinition() )
		return;
	std::string oldLang( mDoc->getSyntaxDefinition().getLanguageName() );
	mDoc->getHighlighter()->reset();
	mDoc->setSyntaxDefinition( definition );
	if ( mMinimapEnabled && getUISceneNode()->hasThreadPool() ) {
		mDoc->getHighlighter()->tokenizeAsync( getUISceneNode()->getThreadPool(), [this] {
			runOnMainThread( [this] { invalidateDraw(); } );
		} );
	}
	findRegionsDelayed();
	invalidateDraw();
	DocSyntaxDefEvent event( this, mDoc.get(), Event::OnDocumentSyntaxDefinitionChange, oldLang,
							 mDoc->getSyntaxDefinition().getLanguageName() );
	sendEvent( &event );
}

void UICodeEditor::resetSyntaxDefinition() {
	std::string oldLang( mDoc->getSyntaxDefinition().getLanguageName() );
	mDoc->resetSyntax();
	if ( oldLang != mDoc->getSyntaxDefinition().getLanguageName() ) {
		mDoc->getHighlighter()->reset();
		invalidateDraw();
		DocSyntaxDefEvent event( this, mDoc.get(), Event::OnDocumentSyntaxDefinitionChange, oldLang,
								 mDoc->getSyntaxDefinition().getLanguageName() );
		sendEvent( &event );
	}
}

const SyntaxDefinition& UICodeEditor::getSyntaxDefinition() const {
	return mDoc->getSyntaxDefinition();
}

void UICodeEditor::checkMatchingBrackets() {
	if ( !mHighlightMatchingBracket )
		return;
	static const std::vector<String::StringBaseType> open{ '{', '(', '[' };
	static const std::vector<String::StringBaseType> close{ '}', ')', ']' };
	mMatchingBrackets = TextRange();
	TextPosition pos = mDoc->sanitizePosition( mDoc->getSelection().start() );
	auto searchChar = mDoc->getChar( pos );
	auto isOpenIt = std::find( open.begin(), open.end(), searchChar );
	auto isCloseIt = std::find( close.begin(), close.end(), searchChar );
	if ( ( isOpenIt == open.end() && isCloseIt == close.end() ) && pos.column() > 0 ) {
		searchChar = mDoc->getChar( TextPosition( pos.line(), pos.column() - 1 ) );
		isOpenIt = std::find( open.begin(), open.end(), searchChar );
		isCloseIt = std::find( close.begin(), close.end(), searchChar );
		if ( isOpenIt != open.end() ) {
			pos.setColumn( pos.column() - 1 );
		} else if ( isCloseIt != close.end() ) {
			pos.setColumn( pos.column() - 1 );
		}
	}

	if ( ( isOpenIt == open.end() && isCloseIt == close.end() ) || mDoc->isHuge() )
		return;

	if ( isOpenIt != open.end() ) {
		size_t index = std::distance( open.begin(), isOpenIt );
		String::StringBaseType openBracket = open[index];
		String::StringBaseType closeBracket = close[index];
		TextPosition closePosition = mDoc->getMatchingBracket(
			pos, openBracket, closeBracket, TextDocument::MatchDirection::Forward, true,
			Milliseconds( 100 ) );
		mMatchingBrackets = { pos, closePosition };
	} else if ( isCloseIt != close.end() ) {
		size_t index = std::distance( close.begin(), isCloseIt );
		String::StringBaseType openBracket = open[index];
		String::StringBaseType closeBracket = close[index];
		TextPosition closePosition = mDoc->getMatchingBracket(
			pos, openBracket, closeBracket, TextDocument::MatchDirection::Backward, true,
			Milliseconds( 100 ) );
		mMatchingBrackets = { pos, closePosition };
	}
}

Int64 UICodeEditor::getColFromXOffset( VisibleIndex visibleIndex, const Float& x ) const {
	if ( x < 0 || !mFont || mDoc->isLoading() )
		return 0;

	TextPosition pos = mDoc->sanitizePosition( mDocView.getVisibleIndexPosition( visibleIndex ) );

	if ( mDocView.isWrappedLine( pos.line() ) ) {
		auto visibleIndexRange = mDocView.getVisibleIndexRange( visibleIndex );
		auto firstVisibleIndex = mDocView.toVisibleIndex( visibleIndexRange.start().line() );
		Float xOffset = firstVisibleIndex != visibleIndex
							? mDocView.getLinePadding( visibleIndexRange.start().line() )
							: 0;

		auto line = mDoc->line( visibleIndexRange.start().line() )
						.getText()
						.view()
						.substr( visibleIndexRange.start().column(), visibleIndexRange.length() );

		if ( !isMonospaceLine( pos.line() ) ) {
			// The hit test is for one visual row. A document newline adds an empty paragraph.
			if ( !line.empty() && line.back() == '\n' )
				line.remove_suffix( 1 );
			return visibleIndexRange.start().column() +
				   Text::findCharacterFromPos(
					   Vector2i( eemax( -xOffset + x, 0.f ), 0 ), true, mFont, getCharacterSize(),
					   line, mFontStyleConfig.Style, mTabWidth, 0.f,
					   mTabStops ? 0 : std::optional<Float>(),
					   mDoc->line( pos.line() ).getTextHints() | getWidgetTextDrawHints(),
					   mTextDirection );
		}

		Int64 len = line.length();
		Float glyphWidth = getGlyphWidth();
		for ( int i = 0; i < len; i++ ) {
			bool isTab = ( line[i] == '\t' );
			Float advance = isTab ? Text::tabAdvance( glyphWidth, mTabWidth,
													  mTabStops ? xOffset : std::optional<Float>{} )
								  : glyphWidth;
			if ( xOffset >= x ) {
				auto col = xOffset - x > advance * 0.5f ? eemax<Int64>( 0, i - 1 ) : i;
				return visibleIndexRange.start().column() + col;
			} else if ( isTab && ( xOffset + advance > x ) ) {
				auto col =
					x - xOffset > ( advance * 0.5f ) ? eemin<Int64>( i + 1, line.size() - 1 ) : i;
				return visibleIndexRange.start().column() + col;
			}
			xOffset += advance;
		}
		return visibleIndexRange.start().column() + static_cast<Int64>( line.size() ) - 1;
	}

	const String& line = mDoc->line( pos.line() ).getText();
	if ( !isMonospaceLine( pos.line() ) ) {
		return Text::findCharacterFromPos(
			Vector2i( x, 0 ), true, mFont, getCharacterSize(),
			line.view().substr( 0, line.size() - 1 ), mFontStyleConfig.Style, mTabWidth, 0.f,
			mTabStops ? 0 : std::optional<Float>(),
			mDoc->line( pos.line() ).getTextHints() | getWidgetTextDrawHints(), mTextDirection );
	}

	Int64 len = line.length();
	Float glyphWidth = getGlyphWidth();
	Float xOffset = 0;
	for ( int i = 0; i < len; i++ ) {
		bool isTab = ( line[i] == '\t' );
		Float advance = isTab ? Text::tabAdvance( glyphWidth, mTabWidth,
												  mTabStops ? xOffset : std::optional<Float>{} )
							  : glyphWidth;
		if ( xOffset >= x ) {
			return xOffset - x > ( advance * 0.5f ) ? eemax<Int64>( 0, i - 1 ) : i;
		} else if ( isTab && ( xOffset + advance > x ) ) {
			return x - xOffset > ( advance * 0.5f ) ? eemin<Int64>( i + 1, line.size() - 1 ) : i;
		}
		xOffset += advance;
	}
	return static_cast<Int64>( line.size() ) - 1;
}

Float UICodeEditor::getFontHeight() const {
	return mFont->getFontHeight( getCharacterSize() );
}

Float UICodeEditor::getLineHeight() const {
	return getFontHeight() + eeceil( convertLength( mLineSpacing, mSize.getWidth() ) );
}

Float UICodeEditor::getLineOffset() const {
	return eeceil( convertLength( mLineSpacing, mSize.getWidth() ) * 0.5f );
}

bool UICodeEditor::gutterSpaceExists( UICodeEditorPlugin* plugin ) const {
	for ( const auto& space : mPluginGutterSpaces ) {
		if ( space.plugin == plugin )
			return true;
	}
	return false;
}

Float UICodeEditor::getGutterLocalStartOffset( UICodeEditorPlugin* plugin ) const {
	Float offset = 0;
	for ( const auto& space : mPluginGutterSpaces ) {
		if ( space.plugin == plugin )
			return offset;
		offset += space.space;
	}
	return offset;
}

Float UICodeEditor::getGutterSpace( UICodeEditorPlugin* plugin ) const {
	for ( const auto& space : mPluginGutterSpaces ) {
		if ( space.plugin == plugin )
			return space.space;
	}
	return 0;
}

Float UICodeEditor::getPluginsGutterSpace() const {
	return mPluginsGutterSpace;
}

Float UICodeEditor::getTotalTopSpace() const {
	Float space = 0.f;
	if ( mPluginsTopSpace > 0 ) {
		for ( auto& plugin : mPluginTopSpaces ) {
			space += plugin.space;
		}
	}
	return space;
}

bool UICodeEditor::topSpaceExists( UICodeEditorPlugin* plugin ) const {
	for ( const auto& space : mPluginTopSpaces ) {
		if ( space.plugin == plugin )
			return true;
	}
	return false;
}

bool UICodeEditor::registerGutterSpace( UICodeEditorPlugin* plugin, const Float& pixels,
										int order ) {
	if ( gutterSpaceExists( plugin ) )
		return false;
	mPluginGutterSpaces.push_back( { plugin, pixels, order } );
	mPluginsGutterSpace += pixels;
	std::sort( mPluginGutterSpaces.begin(), mPluginGutterSpaces.end(),
			   []( const PluginRequestedSpace& left, const PluginRequestedSpace& right ) {
				   return left.order < right.order;
			   } );
	return true;
}

bool UICodeEditor::unregisterGutterSpace( UICodeEditorPlugin* plugin ) {
	for ( size_t i = 0; i < mPluginGutterSpaces.size(); ++i ) {
		if ( mPluginGutterSpaces[i].plugin == plugin ) {
			mPluginsGutterSpace -= mPluginGutterSpaces[i].space;
			mPluginGutterSpaces.erase( mPluginGutterSpaces.begin() + i );
			return true;
		}
	}
	return false;
}

bool UICodeEditor::registerTopSpace( UICodeEditorPlugin* plugin, const Float& pixels, int order ) {
	if ( topSpaceExists( plugin ) )
		return false;
	mPluginTopSpaces.push_back( { plugin, pixels, order } );
	mPluginsTopSpace += pixels;
	std::sort( mPluginTopSpaces.begin(), mPluginTopSpaces.end(),
			   []( const PluginRequestedSpace& left, const PluginRequestedSpace& right ) {
				   return left.order < right.order;
			   } );
	return true;
}

bool UICodeEditor::unregisterTopSpace( UICodeEditorPlugin* plugin ) {
	for ( size_t i = 0; i < mPluginTopSpaces.size(); ++i ) {
		if ( mPluginTopSpaces[i].plugin == plugin ) {
			mPluginsTopSpace -= mPluginTopSpaces[i].space;
			mPluginTopSpaces.erase( mPluginTopSpaces.begin() + i );
			return true;
		}
	}
	return false;
}

Float UICodeEditor::getCharacterSize() const {
	return mFontStyleConfig.getFontCharacterSize();
}

Float UICodeEditor::getGlyphWidth() const {
	return mGlyphWidth;
}

void UICodeEditor::updateGlyphWidth() {
	if ( !mFont ) {
		mGlyphWidth = 0;
		return;
	}
	mGlyphWidth = mFont->getGlyph( '@', getCharacterSize(), false, false ).advance;
	mMouseWheelScroll = 3 * getLineHeight();
	invalidateLongestLineWidth();
	if ( mFontStyleConfig.Font )
		invalidateLineWrapMaxWidth( false );
}

DrawablePtr UICodeEditor::findIcon( const std::string& name ) {
	UIIcon* icon = getUISceneNode()->findIcon( name );
	return icon ? icon->createDrawable( mMenuIconSize ) : DrawablePtr{};
}

const bool& UICodeEditor::getColorPreview() const {
	return mColorPreview;
}

void UICodeEditor::setColorPreview( bool colorPreview ) {
	mColorPreview = colorPreview;
}

void UICodeEditor::resetCursor() {
	mCursorVisible = true;
	mBlinkTimer.restart();
}

TextPosition UICodeEditor::moveToLineOffset( const TextPosition& position, int offset,
											 const size_t& cursorIdx ) {
	auto& xo = mLastXOffset[cursorIdx];
	if ( xo.position != position )
		xo.offset = getTextPositionOffsetSanitized( position ).x;

	auto info = mDocView.getVisibleLineRange( position );
	auto offsetVisibleIndex = visibleIndexOffset( info.visibleIndex, offset );
	auto nextLine = mDocView.getVisibleIndexRange( offsetVisibleIndex );
	xo.position.setLine( nextLine.end().line() );
	xo.position.setColumn( getColFromXOffset( offsetVisibleIndex, xo.offset ) );
	return xo.position;
}

void UICodeEditor::moveToPreviousLine() {
	jumpLinesUp( -1 );
}

void UICodeEditor::moveToNextLine() {
	jumpLinesDown( 1 );
}

void UICodeEditor::moveToPreviousPage() {
	jumpLinesUp( -getViewPortLineCount().y );
}

void UICodeEditor::moveToNextPage() {
	jumpLinesDown( getViewPortLineCount().y );
}

void UICodeEditor::addCursorAbove() {
	size_t cursorIdx = mDoc->getTopMostCursorIndex();
	TextPosition curPos = mDoc->getSelections()[cursorIdx].start();
	if ( curPos.line() == 0 )
		return;
	auto newPos( moveToLineOffset( curPos, -1, cursorIdx ) );
	mDoc->addSelection( { newPos, newPos } );
}

void UICodeEditor::addCursorBelow() {
	size_t cursorIdx = mDoc->getBottomMostCursorIndex();
	TextPosition curPos = mDoc->getSelections()[cursorIdx].start();
	if ( curPos.line() >= (Int64)mDoc->linesCount() - 1 )
		return;
	auto newPos( moveToLineOffset( curPos, 1, cursorIdx ) );
	mDoc->addSelection( { newPos, newPos } );
}

void UICodeEditor::moveToStartOfLine() {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		auto selection = mDoc->getSelectionIndex( i );
		auto info = mDocView.getVisibleLineRange( mDoc->getSelectionIndex( i ).start() );
		mDoc->setSelection( i, info.range.start() != selection.start()
								   ? info.range.start()
								   : mDoc->startOfLine( selection.start() ) );
	}
	mDoc->mergeSelection();
}

void UICodeEditor::moveToEndOfLine() {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		auto selection = mDoc->getSelectionIndex( i );
		auto info = mDocView.getVisibleLineRange( selection.start() );
		mDoc->setSelection( i, info.range.end() != selection.end()
								   ? info.range.end()
								   : mDoc->endOfLine( selection.end() ) );
	}
	mDoc->mergeSelection();
}

void UICodeEditor::moveToStartOfContent() {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		TextPosition start = mDoc->getSelectionIndex( i ).start();
		auto info = mDocView.getVisibleLineRange( start );
		TextPosition contentStart = mDoc->startOfContent( mDoc->endOfLine( start ) );
		if ( info.range.start().column() != 0 ) {
			mDoc->setSelection( i,
								info.range.start() != start ? info.range.start() : contentStart );
		} else {
			mDoc->setSelection( i, contentStart.column() == start.column()
									   ? TextPosition( start.line(), 0 )
									   : contentStart );
		}
	}
	mDoc->mergeSelection();
}

void UICodeEditor::selectToStartOfLine() {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		auto selection = mDoc->getSelectionIndex( i );
		auto info = mDocView.getVisibleLineRange( mDoc->getSelectionIndex( i ).start() );
		mDoc->selectTo( i, info.range.start() != selection.start()
							   ? info.range.start()
							   : mDoc->startOfLine( selection.start() ) );
	}
	mDoc->mergeSelection();
}

void UICodeEditor::selectToEndOfLine() {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		auto selection = mDoc->getSelectionIndex( i );
		auto info = mDocView.getVisibleLineRange( selection.start() );
		mDoc->selectTo( i, info.range.end() != selection.start()
							   ? info.range.end()
							   : mDoc->endOfLine( selection.start() ) );
	}
	mDoc->mergeSelection();
}

void UICodeEditor::selectToStartOfContent() {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		TextPosition start = mDoc->getSelectionIndex( i ).start();
		auto info = mDocView.getVisibleLineRange( start );
		if ( info.range.start().column() != 0 ) {
			mDoc->selectTo( i, info.range.start() != start ? info.range.start()
														   : mDoc->startOfContent( start ) );
		} else {
			TextPosition indented = mDoc->startOfContent( mDoc->getSelectionIndex( i ).start() );
			mDoc->selectTo( i, indented.column() == start.column() ? TextPosition( start.line(), 0 )
																   : indented );
		}
	}
	mDoc->mergeSelection();
}

void UICodeEditor::jumpLinesUp( int offset ) {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		TextPosition position = mDoc->getSelections()[i].start();
		if ( mDocView.getVisibleLineRange( position ).visibleIndex == VisibleIndex::first ) {
			mDoc->setSelection( i, mDoc->startOfDoc(), mDoc->startOfDoc() );
		} else {
			mDoc->moveTo( i, moveToLineOffset( position, offset, i ) );
		}
	}
	mDoc->mergeSelection();
}

void UICodeEditor::jumpLinesDown( int offset ) {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		TextPosition position = mDoc->getSelections()[i].start();
		Int64 visibleIndex = static_cast<Int64>( mDocView.getVisibleLineInfo( i ).visibleIndex );
		if ( visibleIndex >= (Int64)mDocView.getVisibleLinesCount() - offset ) {
			mDoc->setSelection( i, mDoc->endOfDoc(), mDoc->endOfDoc() );
		} else {
			mDoc->moveTo( i, moveToLineOffset( position, offset, i ) );
		}
	}
	mDoc->mergeSelection();
}

void UICodeEditor::jumpLinesUp() {
	jumpLinesDown( -mJumpLinesLength );
}

void UICodeEditor::jumpLinesDown() {
	jumpLinesDown( mJumpLinesLength );
}

void UICodeEditor::selectToPreviousLine() {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		TextPosition position = mDoc->getSelectionIndex( i ).start();
		mDoc->selectTo( i, moveToLineOffset( position, -1 ) );
	}
	mDoc->mergeSelection();
}

void UICodeEditor::selectToNextLine() {
	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		TextPosition position = mDoc->getSelectionIndex( i ).start();
		if ( position.line() == (Int64)mDocView.getVisibleLinesCount() - 1 ) {
			mDoc->selectTo( i, mDoc->endOfDoc() );
		} else {
			mDoc->selectTo( i, moveToLineOffset( position, 1 ) );
		}
	}
	mDoc->mergeSelection();
}

void UICodeEditor::moveScrollUp() {
	setScrollY( mScroll.y - getLineHeight() );
}

void UICodeEditor::moveScrollDown() {
	setScrollY( mScroll.y + getLineHeight() );
}

size_t UICodeEditor::getJumpLinesLength() const {
	return mJumpLinesLength;
}

void UICodeEditor::setJumpLinesLength( size_t jumpLinesLength ) {
	mJumpLinesLength = jumpLinesLength;
}

std::string UICodeEditor::getFileLockIconName() const {
	return mFileLockIconName;
}

void UICodeEditor::setFileLockIconName( const std::string& fileLockIconName ) {
	if ( mFileLockIconName != fileLockIconName ) {
		mFileLockIconName = fileLockIconName;
		mFileLockIcon = nullptr;
	}
}

bool UICodeEditor::getDisplayLockedIcon() const {
	return mDisplayLockedIcon;
}

void UICodeEditor::setDisplayLockedIcon( bool displayLockedIcon ) {
	mDisplayLockedIcon = displayLockedIcon;
}

void UICodeEditor::indent() {
	UIEventDispatcher* eventDispatcher =
		static_cast<UIEventDispatcher*>( getUISceneNode()->getEventDispatcher() );
	if ( !eventDispatcher->justGainedFocus() ) {
		mDoc->indent();
	}
}

void UICodeEditor::unindent() {
	UIEventDispatcher* eventDispatcher =
		static_cast<UIEventDispatcher*>( getUISceneNode()->getEventDispatcher() );
	if ( !eventDispatcher->justGainedFocus() ) {
		mDoc->unindent();
	}
}

void UICodeEditor::copy() {
	getUISceneNode()->getWindow()->getClipboard()->setText( mDoc->getAllSelectedText().toUtf8() );
}

void UICodeEditor::cut() {
	getUISceneNode()->getWindow()->getClipboard()->setText( mDoc->getAllSelectedText().toUtf8() );
	mDoc->deleteSelection();
}

void UICodeEditor::paste() {
	mDoc->pasteText( String::fromUtf8( getUISceneNode()->getWindow()->getClipboard()->getText() ) );
	sendCommonEvent( Event::OnTextPasted );
}

void UICodeEditor::pastePrimarySelection( const Vector2i* position ) {
	if ( isLocked() || mDoc->isLoading() )
		return;
	auto text = PrimarySelection::getPasteText( *this );
	if ( text.empty() )
		return;
	if ( position ) {
		mDoc->resetSelection();
		mDoc->setSelection( resolveScreenPosition( position->asFloat() ) );
	}
	mDoc->pasteText( String::fromUtf8( text ) );
	sendCommonEvent( Event::OnTextPasted );
}

void UICodeEditor::fontSizeGrow() {
	if ( setInternalFontSize( eemin<Float>( 96, mFontStyleConfig.CharacterSize + 1 ) ) ) {
		Float line = mScroll.y / getLineHeight();
		Float col = mScroll.x / getGlyphWidth();
		updateLongestLineWidth();
		setScrollY( getLineHeight() * line );
		setScrollX( getGlyphWidth() * col );
		invalidateDraw();
	}
}

void UICodeEditor::fontSizeShrink() {
	if ( setInternalFontSize( eemax<Float>( 4, mFontStyleConfig.CharacterSize - 1 ) ) ) {
		Float line = mScroll.y / getLineHeight();
		Float col = mScroll.x / getGlyphWidth();
		updateLongestLineWidth();
		setScrollY( getLineHeight() * line );
		setScrollX( getGlyphWidth() * col );
		invalidateDraw();
	}
}

void UICodeEditor::fontSizeReset() {
	if ( setInternalFontSize( mFontSize ) ) {
		Float line = mScroll.y / getLineHeight();
		Float col = mScroll.x / getGlyphWidth();
		updateLongestLineWidth();
		setScrollY( getLineHeight() * line );
		setScrollX( getGlyphWidth() * col );
	}
}

const bool& UICodeEditor::getShowWhitespaces() const {
	return mShowWhitespaces;
}

void UICodeEditor::setShowWhitespaces( const bool& showWhitespaces ) {
	if ( mShowWhitespaces != showWhitespaces ) {
		mShowWhitespaces = showWhitespaces;
		invalidateDraw();
	}
}

const TextSearchParams& UICodeEditor::getHighlightWord() const {
	return mHighlightWord;
}

void UICodeEditor::updateHighlightWordCache() {
	struct HighlightSearchJob {
		HighlightSearchJob( std::shared_ptr<TextDocument> searchedDocument,
							TextSearchParams searchedParams ) :
			document( std::move( searchedDocument ) ), params( std::move( searchedParams ) ) {}

		const std::shared_ptr<TextDocument> document;
		const TextSearchParams params;
		TextRanges ranges;
	};

	if ( mHighlightWord.isEmpty() )
		return;

	if ( getUISceneNode()->hasThreadPool() ) {
		Uint64 tag = reinterpret_cast<Uint64>( this );
		removeActionsByTag( tag );
		runOnMainThread(
			[this, tag]() {
				auto threadPool = getUISceneNode()->getThreadPool();
				threadPool->removeWithTag( tag );
				auto search = std::make_shared<HighlightSearchJob>( mDoc, mHighlightWord );
				const auto lifetime = mAsyncLifetime.weakHandle();
				threadPool->run(
					[search, lifetime]() {
						if ( search->document->isRunningTransaction() )
							return;
						Clock docSearch;
						search->document->stopActiveFindAll();

						const String searchedText = search->params.escapeSequences
														? String::unescape( search->params.text )
														: search->params.text;
						search->ranges = search->document
											 ->findAll( searchedText, search->params.caseSensitive,
														search->params.wholeWord,
														search->params.type, search->params.range )
											 .ranges();

						Log::info( "Document search triggered in document: \"%s\", searched for "
								   "\"%s\" and took %.2f ms",
								   search->document->getFilename(), search->params.text.toUtf8(),
								   docSearch.getElapsedTime().asMilliseconds() );

						lifetime.run( [search]( UICodeEditor* editor ) {
							if ( editor->mDoc != search->document ||
								 editor->mHighlightWord != search->params )
								return;
							{
								Lock l( editor->mHighlightWordCacheMutex );
								editor->mHighlightWordCache = std::move( search->ranges );
							}
							editor->invalidateDraw();
						} );
					},
					{}, tag );
			},
			Milliseconds( 16 ), tag );
	} else {
		if ( mDoc->isRunningTransaction() )
			return;
		mHighlightWordCache =
			mDoc->findAll( mHighlightWord.escapeSequences ? String::unescape( mHighlightWord.text )
														  : mHighlightWord.text,
						   mHighlightWord.caseSensitive, mHighlightWord.wholeWord,
						   mHighlightWord.type, mHighlightWord.range, 100 )
				.ranges();
	}
}

void UICodeEditor::setHighlightWord( const TextSearchParams& highlightWord ) {
	if ( mHighlightWord != highlightWord ) {
		mHighlightWord = highlightWord;
		updateHighlightWordCache();
		invalidateDraw();
	}
}

const TextRange& UICodeEditor::getHighlightTextRange() const {
	return mHighlightTextRange;
}

void UICodeEditor::setHighlightTextRange( const TextRange& highlightSelection ) {
	if ( highlightSelection != mHighlightTextRange ) {
		mHighlightTextRange = highlightSelection;
		invalidateDraw();
	}
}

void UICodeEditor::registerPlugin( UICodeEditorPlugin* plugin ) {
	auto it = std::find( mPlugins.begin(), mPlugins.end(), plugin );
	if ( it == mPlugins.end() ) {
		mPlugins.push_back( plugin );
		plugin->onRegister( this );
	}
}

void UICodeEditor::unregisterPlugin( UICodeEditorPlugin* plugin ) {
	auto it = std::find( mPlugins.begin(), mPlugins.end(), plugin );
	if ( it != mPlugins.end() ) {
		mPlugins.erase( it );
		plugin->onUnregister( this );
	}
}

const Time& UICodeEditor::getFindLongestLineWidthUpdateFrequency() const {
	return mFindLongestLineWidthUpdateFrequency;
}

void UICodeEditor::setFindLongestLineWidthUpdateFrequency(
	const Time& findLongestLineWidthUpdateFrequency ) {
	mFindLongestLineWidthUpdateFrequency = findLongestLineWidthUpdateFrequency;
}

const bool& UICodeEditor::getHorizontalScrollBarEnabled() const {
	return mHorizontalScrollBarEnabled;
}

void UICodeEditor::setHorizontalScrollBarEnabled( const bool& horizontalScrollBarEnabled ) {
	if ( horizontalScrollBarEnabled != mHorizontalScrollBarEnabled ) {
		mHorizontalScrollBarEnabled = horizontalScrollBarEnabled;
		invalidateLongestLineWidth();
		updateScrollBar();
	}
}

bool UICodeEditor::getVerticalScrollBarEnabled() const {
	return mVerticalScrollBarEnabled;
}

void UICodeEditor::setVerticalScrollBarEnabled( const bool& verticalScrollBarEnabled ) {
	if ( verticalScrollBarEnabled != mVerticalScrollBarEnabled ) {
		mVerticalScrollBarEnabled = verticalScrollBarEnabled;
		invalidateLongestLineWidth();
		updateScrollBar();
	}
}

void UICodeEditor::drawMatchingBrackets( const Vector2f& startScroll, const Float& lineHeight ) {
	if ( mMatchingBrackets.isValid() ) {
		Primitives primitive;
		primitive.setForceDraw( false );
		primitive.setColor( Color( mMatchingBracketColor ).blendAlpha( mAlpha ) );
		auto drawBracket = [&]( const TextPosition& pos ) {
			auto info = mDocView.getVisibleLineRange( pos );
			if ( !info.range.isValid() )
				return;
			auto offset = getTextPositionOffset( pos, lineHeight );
			primitive.drawRectangle(
				Rectf( Vector2f( startScroll.x + offset.x, startScroll.y + offset.y ),
					   Sizef( getGlyphWidth(), lineHeight ) ) );
		};
		drawBracket( mMatchingBrackets.start() );
		drawBracket( mMatchingBrackets.end() );
		primitive.setForceDraw( true );
	}
}

void UICodeEditor::drawSelectionMatch( const DocumentLineRange& lineRange,
									   const Vector2f& startScroll, const Float& lineHeight,
									   const DocumentViewLineRange& visibleLineRange ) {
	static const String notSpaceStr = "\t ";
	if ( !mDoc->hasSelection() )
		return;
	TextRange selection = mDoc->getSelection( true );
	const String& selectionLine = mDoc->line( selection.start().line() ).getText();
	if ( selection.start().column() >= 0 &&
		 selection.start().column() < (Int64)selectionLine.size() &&
		 selection.end().column() >= 0 && selection.end().column() < (Int64)selectionLine.size() ) {
		String text( selectionLine.substr(
			selection.start().column(), selection.end().column() - selection.start().column() ) );
		if ( !text.empty() && text.find_first_not_of( notSpaceStr.view() ) != String::InvalidPos )
			drawWordMatch( text, lineRange, startScroll, lineHeight, true, visibleLineRange );
	}
}

void UICodeEditor::drawWordRanges( const TextRanges& ranges, const DocumentLineRange& lineRange,
								   const Vector2f& startScroll, const Float& lineHeight,
								   bool ignoreSelectionMatch,
								   const DocumentViewLineRange& visibleLineRange ) {
	if ( ranges.empty() )
		return;
	Primitives primitives;
	primitives.setForceDraw( false );
	primitives.setColor( Color( mSelectionMatchColor ).blendAlpha( mAlpha ) );
	TextRange selection = mDoc->getSelection( true );
	Rectf area = getScreenBounds();
	Int64 lastSkipLine = -1;

	for ( const auto& range : ranges ) {
		if ( !range.intersectsLineRange( lineRange ) )
			continue;

		if ( ignoreSelectionMatch && selection.inSameLine() &&
			 selection.start() == range.start() ) {
			continue;
		}

		if ( ranges.isSorted() && range.start().line() == lastSkipLine )
			continue;

		auto rects =
			getTextRangeRectangles( range, startScroll, {}, lineHeight, visibleLineRange, true );

		for ( const auto& rect : rects ) {
			if ( area.intersect( rect ) ) {
				primitives.drawRectangle( rect );
			} else if ( rect.Left > area.Right ) {
				lastSkipLine = range.start().line();
			}
		}
	}

	primitives.setForceDraw( true );
}

void UICodeEditor::drawWordMatch( const String& text, const DocumentLineRange& lineRange,
								  const Vector2f& startScroll, const Float& lineHeight,
								  bool ignoreSelectionMatch,
								  const DocumentViewLineRange& visibleLineRange ) {
	if ( text.empty() )
		return;
	Primitives primitives;
	primitives.setForceDraw( false );
	primitives.setColor( Color( mSelectionMatchColor ).blendAlpha( mAlpha ) );
	for ( auto ln = lineRange.first; ln <= lineRange.second; ln++ ) {
		if ( !mDocView.isLineVisible( ln ) )
			continue;

		const String& line = mDoc->line( ln ).getText();
		size_t pos = 0;
		// Skip ridiculously long lines.
		if ( line.size() > EE_1KB )
			continue;

		do {
			pos = line.find( text, pos );
			const auto InvalidPos = String::InvalidPos;
			if ( pos != InvalidPos ) {
				if ( ignoreSelectionMatch ) {
					TextRange selection = mDoc->getSelection( true );
					if ( selection.inSameLine() && selection.start().line() == ln &&
						 selection.start().column() == (Int64)pos ) {
						pos = selection.end().column();
						continue;
					}
				}

				Int64 startCol = pos;
				Int64 endCol = pos + text.size();
				auto rects =
					getTextRangeRectangles( { { ln, startCol }, { ln, endCol } }, startScroll, {},
											lineHeight, visibleLineRange );
				for ( const auto& rect : rects )
					primitives.drawRectangle( rect );

				pos = endCol;
			} else {
				break;
			}
		} while ( true );
	}
	primitives.setForceDraw( true );
}

void UICodeEditor::drawLineText( const Int64& line, Vector2f position, const Float& fontSize,
								 const Float& lineHeight,
								 const DocumentViewLineRange& visibleLineRange ) {
	Vector2f originalPosition( position );
	// const auto& tokens = mDoc->getHighlighter()->getLine( line );
	mDoc->getHighlighter()->copyLineToBuffer( line, mTokens );
	const auto& tokens = mTokens;
	const auto& docLine = mDoc->line( line );
	const String& strLine = docLine.getText();
	Primitives primitives;
	Int64 curChar = 0;
	Int64 maxWidth = eeceil( mSize.getWidth() / getGlyphWidth() + 1 );
	bool isMonospace = isMonospaceLine( line );
	bool isFallbackFont = false;
	bool isEmojiFallbackFont = false;
	bool ended = false;
	Float lineOffset = getLineOffset();
	size_t pos = 0;
	Float initX = position.x;
	Uint32 drawHints = docLine.getTextHints() | getWidgetTextDrawHints();
	if ( mDoc->mightBeBinary() && mFont->getType() == FontType::TTF ) {
		FontTrueType* ttf = static_cast<FontTrueType*>( mFont );
		isFallbackFont = ttf->isFallbackFontEnabled();
		isEmojiFallbackFont = ttf->isEmojiFallbackEnabled();
		ttf->setEnableFallbackFont( false );
		ttf->setEnableEmojiFallback( false );
	}

	const std::vector<ColorBoxData>* colorBoxesPtr = nullptr;
	size_t colorBoxIdx = 0;
	if ( mEnableInlineColorBoxes ) {
		auto it = mColorBoxesCache.find( line );
		if ( it == mColorBoxesCache.end() || it->second.first != mDoc->getLineHash( line ) ) {
			std::vector<ColorBoxData> colorBoxes;
			size_t cachePos = 0;
			for ( const auto& token : tokens ) {
				if ( token.type == "string"_sst || token.type == "number"_sst ||
					 token.type == "literal"_sst ) {
					String::View text = strLine.view().substr( cachePos, token.len );
					String::View str = String::trim( text );
					if ( str.size() >= 4 ) {
						if ( str[0] == '"' || str[0] == '\'' )
							str = str.substr( 1 );
						if ( !str.empty() && ( str.back() == '"' || str.back() == '\'' ) )
							str = str.substr( 0, str.size() - 1 );
						if ( Color::isColorString( str, false ) ) {
							ColorBoxData data;
							data.startColumn = cachePos;
							data.endColumn = cachePos + token.len;
							data.color = Color::fromString( String( str ).toUtf8() );
							colorBoxes.push_back( data );
						}
					}
				}
				cachePos += token.len;
			}
			mColorBoxesCache[line] = { mDoc->getLineHash( line ), std::move( colorBoxes ) };
			it = mColorBoxesCache.find( line );
		}
		if ( !it->second.second.empty() )
			colorBoxesPtr = &it->second.second;
	}

	WhitespaceDisplayConfig whitespaceDisplayConfig =
		mShowWhitespaces ? WhitespaceDisplayConfig{ L'·', mTabIndentCharacter, mTabIndentAlignment,
													Color( mWhitespaceColor ).blendAlpha( mAlpha ),
													std::optional<Float>{} }
						 : WhitespaceDisplayConfig{};

	String::View buff;
	Sizef size;
	FontStyleConfig fontStyle( mFontStyleConfig );
	fontStyle.CharacterSize = fontSize;

	if ( mDocView.isWrappedLine( line ) ) {
		auto vline = mDocView.getVisibleLineInfo( line );
		size_t curvline = 1;
		size_t lineLength = strLine.length();
		size_t nextLineCol = vline.visualLines[curvline].column();
		size_t tokenPos;
		Int64 curVisibleIndex;
		for ( const auto& token : tokens ) {
			tokenPos = 0;
			curVisibleIndex = static_cast<Int64>( vline.visibleIndex ) + curvline;
			while ( tokenPos < token.len && nextLineCol != pos && !ended ) {
				Int64 maxLength = nextLineCol - pos;
				auto textSize = std::min( (Int64)( (Int64)token.len - tokenPos ), maxLength );
				String::View text = strLine.view().substr( pos, textSize );

				if ( curVisibleIndex >= static_cast<Int64>( visibleLineRange.first ) &&
					 curVisibleIndex <=
						 static_cast<Int64>( visibleIndexOffset( visibleLineRange.second, 1 ) ) ) {
					if ( !mUseDefaultStyle ) {
						const SyntaxColorScheme::Style& style =
							mColorScheme.getSyntaxStyle( token.type );
						fontStyle.Style = style.style;
						fontStyle.FontColor = Color( style.color ).blendAlpha( mAlpha );
						fontStyle.OutlineThickness = style.outlineThickness;
						if ( fontStyle.OutlineThickness )
							fontStyle.OutlineColor = style.outlineColor;

						if ( style.background != Color::Transparent ) {
							primitives.setColor( Color( style.background ).blendAlpha( mAlpha ) );
							primitives.drawRectangle( Rectf(
								position, Sizef( getTextWidth( text, isMonospace,
															   mTabStops ? position.x - initX
																		 : std::optional<Float>{} ),
												 lineHeight ) ) );
						}
					}

					if ( colorBoxesPtr ) {
						while ( colorBoxIdx < colorBoxesPtr->size() &&
								(Int64)pos >= ( *colorBoxesPtr )[colorBoxIdx].endColumn ) {
							colorBoxIdx++;
						}
						if ( colorBoxIdx < colorBoxesPtr->size() ) {
							const auto& colorBox = ( *colorBoxesPtr )[colorBoxIdx];
							if ( (Int64)pos >= colorBox.startColumn &&
								 (Int64)pos < colorBox.endColumn ) {
								primitives.setColor( colorBox.color );
								primitives.drawRectangle( Rectf(
									position,
									Sizef( getTextWidth( text, isMonospace,
														 mTabStops ? position.x - initX
																   : std::optional<Float>{} ),
										   lineHeight ) ) );

								Color textColor;
								if ( colorBox.color.perceivedLuminance() > 128 ) {
									textColor = Color::Black;
								} else {
									textColor = Color::White;
								}
								fontStyle.FontColor = textColor.blendAlpha( mAlpha );
							}
						}
					}

					if ( mTabStops )
						whitespaceDisplayConfig.tabOffset = position.x - initX;

					position.x +=
						Text::draw( text, { position.x, position.y + lineOffset }, fontStyle,
									mTabWidth, drawHints, mTextDirection, whitespaceDisplayConfig )
							.getWidth();
				}

				pos += text.size();
				tokenPos += text.size();

				if ( tokenPos < lineLength && tokenPos == token.len && nextLineCol != pos )
					break;

				position.y += lineHeight;
				position.x = originalPosition.x + vline.paddingStart;
				curvline++;
				curVisibleIndex++;

				if ( curvline < vline.visualLines.size() ) {
					nextLineCol = vline.visualLines[curvline].column();
				} else {
					nextLineCol = strLine.size();
				}

				if ( curVisibleIndex > static_cast<Int64>( visibleLineRange.second ) + 1 ) {
					ended = true;
					break;
				}
			}
		}
	} else {
		bool getChunkHints = !Text::canSkipShaping( drawHints ) && tokens.size() > 8192;
		for ( const auto& token : tokens ) {
			String::View text = strLine.view();
			if ( pos < strLine.size() && !( pos == 0 && text.size() == token.len ) ) {
				buff = strLine.view().substr( pos, token.len );
				text = buff;
			}
			pos += token.len;

			if ( mTabStops )
				whitespaceDisplayConfig.tabOffset = position.x - initX;

			Float textWidth =
				isMonospace ? getTextWidth( text, isMonospace, whitespaceDisplayConfig.tabOffset )
							: 0;
			if ( !isMonospace || ( position.x + textWidth >= mScreenPos.x &&
								   position.x <= mScreenPos.x + mSize.getWidth() ) ) {
				Int64 curCharsWidth = text.size();
				Int64 curPositionChar = eefloor( mScroll.x / getGlyphWidth() );
				Float curMaxPositionChar = curPositionChar + maxWidth;
				if ( !mUseDefaultStyle ) {
					const SyntaxColorScheme::Style& style =
						mColorScheme.getSyntaxStyle( token.type );
					fontStyle.Style = style.style;
					fontStyle.FontColor = Color( style.color ).blendAlpha( mAlpha );
					fontStyle.OutlineThickness = style.outlineThickness;
					if ( fontStyle.OutlineThickness )
						fontStyle.OutlineColor = style.outlineColor;

					if ( style.background != Color::Transparent ) {
						primitives.setColor( Color( style.background ).blendAlpha( mAlpha ) );
						primitives.drawRectangle(
							Rectf( position, Sizef( textWidth, lineHeight ) ) );
					}
				}

				if ( colorBoxesPtr ) {
					while ( colorBoxIdx < colorBoxesPtr->size() &&
							(Int64)( pos - token.len ) >=
								( *colorBoxesPtr )[colorBoxIdx].endColumn ) {
						colorBoxIdx++;
					}
					if ( colorBoxIdx < colorBoxesPtr->size() ) {
						const auto& colorBox = ( *colorBoxesPtr )[colorBoxIdx];
						if ( (Int64)( pos - token.len ) >= colorBox.startColumn &&
							 (Int64)( pos - token.len ) < colorBox.endColumn ) {
							primitives.setColor( colorBox.color );
							primitives.drawRectangle(
								Rectf( position, Sizef( textWidth, lineHeight ) ) );

							Color textColor;
							if ( colorBox.color.perceivedLuminance() > 128 ) {
								textColor = Color::Black;
							} else {
								textColor = Color::White;
							}
							fontStyle.FontColor = textColor.blendAlpha( mAlpha );
						}
					}
				}

				if ( isMonospace &&
					 curPositionChar + curChar + curCharsWidth > curMaxPositionChar ) {
					if ( curChar < curPositionChar ) {
						Int64 charsToVisible = curPositionChar - curChar;
						Int64 start = eemax( (Int64)0, curPositionChar - curChar );
						Int64 minimumCharsToCoverScreen = maxWidth + charsToVisible - start;
						Int64 totalChars = curCharsWidth - start;
						Int64 end = eemin( totalChars, minimumCharsToCoverScreen );
						if ( curCharsWidth >= charsToVisible ) {
							String::View subText( text.substr( start, end ) );
							size = Text::draw(
								subText,
								{ position.x + start * getGlyphWidth(), position.y + lineOffset },
								fontStyle, mTabWidth,
								getChunkHints
									? String::getTextHints( subText ) | getWidgetTextDrawHints()
									: drawHints,
								mTextDirection, whitespaceDisplayConfig );
							if ( minimumCharsToCoverScreen == end )
								break;
						}
					} else {
						String::View subText( text.substr( 0, eemin( curCharsWidth, maxWidth ) ) );
						size = Text::draw( subText, { position.x, position.y + lineOffset },
										   fontStyle, mTabWidth,
										   getChunkHints ? String::getTextHints( subText ) |
															   getWidgetTextDrawHints()
														 : drawHints,
										   mTextDirection, whitespaceDisplayConfig );
					}
				} else {
					size = Text::draw(
						text, { position.x, position.y + lineOffset }, fontStyle, mTabWidth,
						getChunkHints ? String::getTextHints( text ) | getWidgetTextDrawHints()
									  : drawHints,
						mTextDirection, whitespaceDisplayConfig );
				}

				if ( !isMonospace )
					textWidth = size.getWidth();

				if ( position.x > mScreenPos.x + mSize.getWidth() )
					break;
			} else if ( position.x > mScreenPos.x + mSize.getWidth() ) {
				break;
			}

			position.x += textWidth;
			curChar += characterWidth( text );
		}
	}

	if ( mHandShown && mLinkPosition.isValid() && mLinkPosition.inSameLine() &&
		 mLinkPosition.start().line() == line ) {
		bool skipStyling = false;
		auto rects = getTextRangeRectangles( mLinkPosition, getScreenScroll(), {}, lineHeight,
											 visibleLineRange );
		auto screenBounds = getScreenBounds();
		if ( !std::any_of( rects.begin(), rects.end(), [&screenBounds]( const Rectf& rect ) {
				 return screenBounds.intersect( rect );
			 } ) ) {
			skipStyling = true;
		}

		if ( !mUseDefaultStyle && !skipStyling ) {
			auto tokenType = mDoc->getHighlighter()->getTokenTypeAt( mLinkPosition.start() );
			const SyntaxColorScheme::Style& style = mColorScheme.getSyntaxStyle( tokenType );
			SyntaxColorScheme::Style linkStyle = style;

			fontStyle.Style = style.style;
			fontStyle.FontColor = Color( style.color ).blendAlpha( mAlpha );
			fontStyle.OutlineThickness = style.outlineThickness;
			if ( fontStyle.OutlineThickness )
				fontStyle.OutlineColor = style.outlineColor;

			if ( mColorScheme.hasSyntaxStyle( "link_hover"_sst ) ) {
				linkStyle = mColorScheme.getSyntaxStyle( "link_hover"_sst );
				if ( linkStyle.color != Color::Transparent ) {
					fontStyle.FontColor = Color( linkStyle.color ).blendAlpha( mAlpha );
				}
				fontStyle.Style = linkStyle.style;
			}
		}

		if ( !skipStyling ) {
			for ( auto& rect : rects ) {
				if ( screenBounds.intersect( rect ) ) {
					if ( fontStyle.Style & Text::Underlined ) {
						Text::drawUnderline(
							{ rect.getPosition().x, rect.getPosition().y + lineOffset },
							rect.getWidth(), fontStyle.Font, fontStyle.CharacterSize,
							fontStyle.FontColor, fontStyle.Style, fontStyle.OutlineThickness,
							fontStyle.OutlineColor, fontStyle.ShadowColor, fontStyle.ShadowOffset );
					}

					if ( fontStyle.Style & Text::StrikeThrough ) {
						Text::drawStrikeThrough(
							{ rect.getPosition().x, rect.getPosition().y + lineOffset },
							rect.getWidth(), fontStyle.Font, fontStyle.CharacterSize,
							fontStyle.FontColor, fontStyle.Style, fontStyle.OutlineThickness,
							fontStyle.OutlineColor, fontStyle.ShadowColor, fontStyle.ShadowOffset );
					}
				}
			}
		}
	}

	if ( mDoc->mightBeBinary() && mFont->getType() == FontType::TTF ) {
		FontTrueType* ttf = static_cast<FontTrueType*>( mFont );
		ttf->setEnableFallbackFont( isFallbackFont );
		ttf->setEnableEmojiFallback( isEmojiFallbackFont );
	}
}

SmallVector<Rectf, 4> UICodeEditor::getTextRangeRectangles(
	const TextRange& range, const Vector2f& startScroll,
	std::optional<const DocumentLineRange> lineRange, std::optional<Float> lineHeight,
	std::optional<DocumentViewLineRange> visibleLineRange, bool visualizeNewLines ) {
	SmallVector<Rectf, 4> rects;
	Float lh = lineHeight ? *lineHeight : getLineHeight();
	Int64 startLine =
		eemax<Int64>( lineRange ? lineRange->first : range.start().line(), range.start().line() );
	Int64 endLine =
		eemin<Int64>( lineRange ? lineRange->second : range.end().line(), range.end().line() );
	for ( auto ln = startLine; ln <= endLine; ln++ ) {
		if ( !mDocView.isLineVisible( ln ) )
			continue;
		const String& line = mDoc->line( ln ).getText();
		Rectf selRect;
		if ( mDocView.isWrappedLine( ln ) ) {
			auto fromInfo = mDocView.getVisibleLineRange(
				ln == range.start().line() ? range.start() : mDoc->startOfLine( { ln, 0 } ) );
			auto toInfo = mDocView.getVisibleLineRange(
				ln == range.end().line() ? range.end() : mDoc->endOfLine( { ln, 0 } ) );
			auto realFromInfoVisibleIndex = fromInfo.visibleIndex;
			auto realToInfoVisibleIndex = toInfo.visibleIndex;
			if ( visibleLineRange ) {
				if ( fromInfo.visibleIndex < visibleLineRange->first )
					fromInfo.visibleIndex = visibleLineRange->first;
				if ( toInfo.visibleIndex > visibleLineRange->second )
					toInfo.visibleIndex = visibleLineRange->second;
			}

			for ( Int64 visibleIdx = static_cast<Int64>( fromInfo.visibleIndex );
				  visibleIdx <= static_cast<Int64>( toInfo.visibleIndex ); visibleIdx++ ) {
				auto info =
					mDocView.getVisibleIndexPosition( static_cast<VisibleIndex>( visibleIdx ) );
				Vector2d startOffset;
				Vector2d endOffset;
				if ( ln == range.start().line() && fromInfo.range.start().line() == ln &&
					 realFromInfoVisibleIndex == static_cast<VisibleIndex>( visibleIdx ) ) {
					startOffset =
						getTextPositionOffset( range.start(), lh, false, visualizeNewLines );
				} else {
					startOffset = getTextPositionOffset( info, lh );
				}
				selRect.Top = startScroll.y + startOffset.y;
				selRect.Bottom = selRect.Top + lh;
				selRect.Left = startScroll.x + startOffset.x;
				if ( ln == range.end().line() && toInfo.range.end().line() == ln &&
					 realToInfoVisibleIndex == static_cast<VisibleIndex>( visibleIdx ) ) {
					endOffset = getTextPositionOffset( range.end(), lh );
				} else {
					auto nextInfo = mDocView.getVisibleIndexPosition(
						static_cast<VisibleIndex>( visibleIdx + 1 ) );
					if ( nextInfo.line() == info.line() ) {
						endOffset = getTextPositionOffset( { info.line(), nextInfo.column() }, lh,
														   true, visualizeNewLines );
					} else {
						endOffset = getTextPositionOffset( mDoc->endOfLine( { ln, 0 } ), lh, true,
														   visualizeNewLines );
					}
				}
				selRect.Right = startScroll.x + endOffset.x;
				selRect.normalize();
				rects.push_back( selRect );
			}
		} else {
			if ( range.start().line() == ln ) {
				auto startOffset = getTextPositionOffset( { ln, range.start().column() }, lh, false,
														  visualizeNewLines );
				selRect.Top = startScroll.y + startOffset.y;
				selRect.Bottom = selRect.Top + lh;
				selRect.Left = startScroll.x + startOffset.x;
				if ( range.end().line() == ln ) {
					selRect.Right =
						startScroll.x + getTextPositionOffset( { ln, range.end().column() }, lh,
															   false, visualizeNewLines )
											.x;
				} else {
					selRect.Right = startScroll.x + getTextPositionOffset(
														{ ln, static_cast<Int64>( line.length() ) },
														lh, false, visualizeNewLines )
														.x;
				}
			} else if ( range.end().line() == ln ) {
				auto startOffset = getTextPositionOffset( { ln, 0 }, lh );
				selRect.Top = startScroll.y + startOffset.y;
				selRect.Bottom = selRect.Top + lh;
				selRect.Left = startScroll.x + startOffset.x;
				selRect.Right =
					startScroll.x + getTextPositionOffset( { ln, range.end().column() }, lh, false,
														   visualizeNewLines )
										.x;
			} else {
				auto startOffset = getTextPositionOffset( { ln, 0 }, lh );
				selRect.Top = startScroll.y + startOffset.y;
				selRect.Bottom = selRect.Top + lh;
				selRect.Left = startScroll.x + startOffset.x;
				selRect.Right = startScroll.x +
								getTextPositionOffset( { ln, static_cast<Int64>( line.length() ) },
													   lh, false, visualizeNewLines )
									.x;
			}
			selRect.normalize();
			rects.push_back( selRect );
		}
	}
	return rects;
}

void UICodeEditor::drawTextRange( const TextRange& range, const DocumentLineRange& lineRange,
								  const Vector2f& startScroll, const Float& lineHeight,
								  const Color& backgroundColor,
								  const DocumentViewLineRange& visibleLineRange ) {
	Primitives primitives;
	primitives.setForceDraw( false );
	primitives.setColor( Color( backgroundColor ).blendAlpha( mAlpha ) );
	auto rects =
		getTextRangeRectangles( range, startScroll, lineRange, lineHeight, visibleLineRange, true );
	for ( const auto& rect : rects )
		primitives.drawRectangle( rect );
	if ( !rects.empty() )
		primitives.setForceDraw( true );
}

void UICodeEditor::drawLineNumbers( const DocumentLineRange& lineRange, const Vector2f& startScroll,
									const Vector2f& screenStart, const Float& lineHeight,
									const Float& lineNumberWidth, const int& lineNumberDigits,
									const Float& fontSize ) {
	Primitives primitives;
	primitives.setColor( Color( mLineNumberBackgroundColor ).blendAlpha( mAlpha ) );
	Float w = 0.f;
	if ( mShowLineNumber )
		w += lineNumberWidth;
	bool foldVisible = mShowFoldingRegion && mDoc->getFoldRangeService().canFold();
	if ( foldVisible )
		w += mFoldRegionWidth;
	primitives.drawRectangle( Rectf( { screenStart.x, screenStart.y + mPluginsTopSpace },
									 Sizef( w, editorHeight() - mPluginsTopSpace ) ) );
	TextRange selection = mDoc->getSelection( true );
	Float lineOffset = getLineOffset();

	for ( auto plugin : mPlugins ) {
		plugin->drawLineNumbersBefore( this, lineRange, startScroll, screenStart, lineHeight,
									   lineNumberWidth, lineNumberDigits, fontSize );
	}

	for ( int i = lineRange.first; i <= lineRange.second; i++ ) {
		if ( !mDocView.isLineVisible( i ) )
			continue;
		String::StringBaseType pos[16];

		if ( mShowLinesRelativePosition && selection.start().line() != i ) {
			String::intToStrBuf<int, String::StringBaseType>( eeabs( i - selection.start().line() ),
															  pos, 16, lineNumberDigits, ' ' );
		} else {
			String::intToStrBuf<int, String::StringBaseType>( i + 1, pos, 16, lineNumberDigits,
															  ' ' );
		}

		auto lnPos(
			Vector2f( screenStart.x + mLineNumberPaddingLeft,
					  startScroll.y + mDocView.getLineYOffset( i, lineHeight ) + lineOffset ) );

		if ( mShowLineNumber ) {
			Text::draw( String::View{ pos }, lnPos.round(), mFontStyleConfig.Font, fontSize,
						( i >= selection.start().line() && i <= selection.end().line() )
							? mLineNumberActiveFontColor
							: mLineNumberFontColor,
						mFontStyleConfig.Style, mFontStyleConfig.OutlineThickness,
						mFontStyleConfig.OutlineColor, mFontStyleConfig.ShadowColor,
						mFontStyleConfig.ShadowOffset, 4,
						TextHints::AllAscii | getWidgetTextDrawHints() );
		}

		if ( foldVisible && mDoc->getFoldRangeService().isFoldingRegionInLine( i ) ) {
			bool isFolded = mDocView.isFolded( i );
			bool currentLineHasFold =
				std::find_if( mDoc->getSelections().begin(), mDoc->getSelections().end(),
							  [i]( const TextRange& sel ) { return i == sel.start().line(); } ) !=
				mDoc->getSelections().end();

			if ( mFoldsAlwaysVisible || mFoldsVisible || currentLineHasFold ) {
				if ( ( isFolded && mFoldedDrawable ) || ( !isFolded && mFoldedDrawable ) ) {
					Drawable* drawable = ( isFolded ? mFoldedDrawable : mFoldDrawable ).get();
					GlyphDrawable::DrawMode oldMode;

					if ( drawable->getDrawableType() == Drawable::Type::GLYPH ) {
						oldMode = static_cast<GlyphDrawable*>( drawable )->getDrawMode();
						static_cast<GlyphDrawable*>( drawable )
							->setDrawMode( GlyphDrawable::DrawMode::Text );
					}

					lnPos = Vector2f( screenStart.x + ( mShowLineNumber ? lineNumberWidth : 0.f ),
									  lnPos.y );

					drawable->setColorFilter( mLineNumberActiveFontColor );
					drawable->draw( lnPos );

					if ( drawable->getDrawableType() == Drawable::Type::GLYPH )
						static_cast<GlyphDrawable*>( drawable )->setDrawMode( oldMode );
				} else {
					Float dim = PixelDensity::dpToPx( 6 );
					Float center = ( mFoldRegionWidth - dim ) * 0.5f;
					Float dimH = isFolded ? dim : eeceil( dim * 0.75f );
					lnPos = Vector2f( screenStart.x + ( mShowLineNumber ? lineNumberWidth : 0.f ) +
										  center,
									  lnPos.y + eeceil( ( lineHeight - dimH ) * 0.5f ) );
					primitives.setColor( mLineNumberActiveFontColor );
					Triangle2f tri;
					if ( isFolded ) {
						tri.V[0] = { 0, 0 };
						tri.V[1] = { 0, dim };
						tri.V[2] = { dim, dim * 0.5f };
					} else {
						tri.V[0] = { 0, 0 };
						tri.V[1] = { dim, 0 };
						tri.V[2] = { dim * 0.5f, dim * 0.75f };
					}
					tri.V[0] += lnPos;
					tri.V[1] += lnPos;
					tri.V[2] += lnPos;
					// The fold arrow stands alone: smooth its diagonal edges.
					primitives.setFillAntialiasing( true );
					primitives.drawTriangle( tri );
					primitives.setFillAntialiasing( false );
				}
			}

			if ( isFolded ) {
				FontStyleConfig fontStyle( mFontStyleConfig );
				const auto& style = mColorScheme.getSyntaxStyle( "normal"_sst );
				fontStyle.FontColor = style.color;

				Vector2f offset( startScroll );
				offset.x += getGlyphWidth();

				offset +=
					getTextPositionOffset( { i, static_cast<Int64>( mDoc->getLineLength( i ) ) },
										   lineHeight, true )
						.asFloat();

				Text::draw( String( (String::StringBaseType)0x2026 /* … */ ), offset, fontStyle,
							mTabWidth, getWidgetTextDrawHints() );

				primitives.setColor( mLineBreakColumnColor );
				primitives.drawLine(
					{ { startScroll.x, offset.y + lineHeight },
					  { startScroll.x + getViewportWidth(), offset.y + lineHeight } } );
			}
		}
	}

	for ( auto plugin : mPlugins ) {
		plugin->drawLineNumbersAfter( this, lineRange, startScroll, screenStart, lineHeight,
									  lineNumberWidth, lineNumberDigits, fontSize );
	}
}

void UICodeEditor::drawColorPreview( const Vector2f& startScroll, const Float& lineHeight,
									 const DocumentViewLineRange& visibleLineRange ) {
	Primitives primitives;
	primitives.setColor( mPreviewColor );
	auto rects =
		getTextRangeRectangles( mPreviewColorRange, startScroll, {}, lineHeight, visibleLineRange );
	for ( const auto& rect : rects ) {
		primitives.drawRectangle( Rectf( Vector2f( rect.Left + mScroll.x, rect.Top + lineHeight ),
										 Sizef( rect.getWidth(), lineHeight * 2 ) ) );
	}
}

static Int64 getLineSpaces( TextDocument& doc, int line, int dir, int indentSize ) {
	if ( line < 0 || line >= (int)doc.linesCount() )
		return -1;
	const auto& text = doc.line( line ).getText();
	if ( text.size() <= 1 )
		return -1;
	auto s = text.find_first_not_of( " \t\n" );
	if ( s == std::string::npos )
		return -getLineSpaces( doc, line + dir, dir, indentSize );
	int n = 0;
	for ( size_t i = 0; i < s; ++i )
		n += text[i] == ' ' ? 1 : indentSize;
	return n;
}

static Int64 getLineIndentGuideSpaces( TextDocument& doc, int line, int indentSize ) {
	if ( doc.line( line ).getText().find_first_not_of( " \t\n" ) == std::string::npos )
		return eemax( getLineSpaces( doc, line - 1, -1, indentSize ),
					  getLineSpaces( doc, line + 1, 1, indentSize ) );
	return getLineSpaces( doc, line, 0, indentSize );
}

void UICodeEditor::drawIndentationGuides( const DocumentLineRange& lineRange,
										  const Vector2f& startScroll, const Float& lineHeight ) {
	Primitives p;
	p.setForceDraw( false );
	Float w = eefloor( PixelDensity::dpToPx( 1 ) );
	String idt( mDoc->getIndentString() );
	auto spaceW = getTextWidth( String( " " ), {} );
	p.setColor( Color( mWhitespaceColor ).blendAlpha( mAlpha ) );
	auto indentSize = mDoc->getIndentType() == TextDocument::IndentType::IndentTabs
						  ? getTabWidth()
						  : mDoc->getIndentWidth();
	for ( auto index = lineRange.first; index <= lineRange.second; index++ ) {
		if ( !mDocView.isLineVisible( index ) )
			continue;
		Vector2f position(
			{ startScroll.x, static_cast<Float>( startScroll.y +
												 mDocView.getLineYOffset( index, lineHeight ) ) } );
		auto spaces = getLineIndentGuideSpaces( *mDoc.get(), index, indentSize );
		for ( auto i = 0; i < spaces; i += indentSize )
			p.drawRectangle( Rectf( { position.x + spaceW * i, position.y }, { w, lineHeight } ) );
	}
}

void UICodeEditor::drawLineEndings( const DocumentLineRange& lineRange, const Vector2f& startScroll,
									const Float& /*lineHeight*/ ) {
	Color color( Color( mWhitespaceColor ).blendAlpha( mAlpha ) );
	auto fontSize = getCharacterSize();
	bool hasMainGlyph = mFont && mFont->getType() == FontType::TTF &&
						static_cast<FontTrueType*>( mFont )->hasGlyph( 0x23CE ); // ⏎
	bool hasSecondaryGlyph = !hasMainGlyph && mFont && mFont->getType() == FontType::TTF &&
							 static_cast<FontTrueType*>( mFont )->hasGlyph( 0x21B5 ); // ↵
	GlyphDrawable* nl = mFont->getGlyphDrawable(
		hasMainGlyph ? 0x23CE : ( hasSecondaryGlyph ? 0x21B5 /*'↵'*/ : 172 /* '¬'*/ ), fontSize );
	nl->setDrawMode( GlyphDrawable::DrawMode::Text );
	nl->setColor( color );
	for ( auto index = lineRange.first; index <= lineRange.second; index++ ) {
		if ( !mDocView.isLineVisible( index ) )
			continue;
		auto offset =
			getTextPositionOffset( { index, static_cast<Int64>( mDoc->line( index ).size() ) } );
		Vector2f position( { static_cast<Float>( startScroll.x + offset.x ),
							 static_cast<Float>( startScroll.y + offset.y ) } );
		nl->draw( Vector2f( position.x, position.y ) );
	}
}

std::shared_ptr<const TextDocument::DocumentRefCommands> UICodeEditor::getDefaultEditorCommands() {
#define EE_CODE_EDITOR_COMMAND( Name, Method )                                         \
	{                                                                                  \
		Name, []( Client* client ) { static_cast<UICodeEditor*>( client )->Method(); } \
	}
	static const auto commands = std::make_shared<const TextDocument::DocumentRefCommands>(
		TextDocument::DocumentRefCommands{
			EE_CODE_EDITOR_COMMAND( "move-to-previous-line", moveToPreviousLine ),
			EE_CODE_EDITOR_COMMAND( "move-to-next-line", moveToNextLine ),
			EE_CODE_EDITOR_COMMAND( "move-to-previous-page", moveToPreviousPage ),
			EE_CODE_EDITOR_COMMAND( "move-to-next-page", moveToNextPage ),
			EE_CODE_EDITOR_COMMAND( "move-to-start-of-line", moveToStartOfLine ),
			EE_CODE_EDITOR_COMMAND( "move-to-end-of-line", moveToEndOfLine ),
			EE_CODE_EDITOR_COMMAND( "move-to-start-of-content", moveToStartOfContent ),
			EE_CODE_EDITOR_COMMAND( "select-to-previous-line", selectToPreviousLine ),
			EE_CODE_EDITOR_COMMAND( "select-to-next-line", selectToNextLine ),
			EE_CODE_EDITOR_COMMAND( "select-to-start-of-line", selectToStartOfLine ),
			EE_CODE_EDITOR_COMMAND( "select-to-end-of-line", selectToEndOfLine ),
			EE_CODE_EDITOR_COMMAND( "select-to-start-of-content", selectToStartOfContent ),
			EE_CODE_EDITOR_COMMAND( "move-scroll-up", moveScrollUp ),
			EE_CODE_EDITOR_COMMAND( "move-scroll-down", moveScrollDown ),
			EE_CODE_EDITOR_COMMAND( "jump-lines-up", jumpLinesUp ),
			EE_CODE_EDITOR_COMMAND( "jump-lines-down", jumpLinesDown ),
			EE_CODE_EDITOR_COMMAND( "indent", indent ),
			EE_CODE_EDITOR_COMMAND( "unindent", unindent ),
			EE_CODE_EDITOR_COMMAND( "copy", copy ),
			EE_CODE_EDITOR_COMMAND( "cut", cut ),
			EE_CODE_EDITOR_COMMAND( "paste", paste ),
			EE_CODE_EDITOR_COMMAND( "paste-primary-selection", pastePrimarySelection ),
			EE_CODE_EDITOR_COMMAND( "font-size-grow", fontSizeGrow ),
			EE_CODE_EDITOR_COMMAND( "font-size-shrink", fontSizeShrink ),
			EE_CODE_EDITOR_COMMAND( "font-size-reset", fontSizeReset ),
			{ "lock",
			  []( Client* client ) { static_cast<UICodeEditor*>( client )->setLocked( true ); } },
			{ "unlock",
			  []( Client* client ) { static_cast<UICodeEditor*>( client )->setLocked( false ); } },
			{ "lock-toggle",
			  []( Client* client ) {
				  auto* editor = static_cast<UICodeEditor*>( client );
				  editor->setLocked( !editor->isLocked() );
			  } },
			EE_CODE_EDITOR_COMMAND( "open-containing-folder", openContainingFolder ),
			EE_CODE_EDITOR_COMMAND( "copy-containing-folder-path", copyContainingFolderPath ),
			EE_CODE_EDITOR_COMMAND( "copy-file-path", copyFilePath ),
			{ "copy-file-path-and-position",
			  []( Client* client ) {
				  static_cast<UICodeEditor*>( client )->copyFilePath( true );
			  } },
			EE_CODE_EDITOR_COMMAND( "open-context-menu", createContextMenu ),
			EE_CODE_EDITOR_COMMAND( "add-cursor-at-mouse-position", addCursorAtMousePosition ),
			EE_CODE_EDITOR_COMMAND( "add-cursors-from-current-to-mouse-position",
									addCursorsFromCurrentToMousePosition ),
			EE_CODE_EDITOR_COMMAND( "toggle-fold", toggleFoldUnfold ),
			EE_CODE_EDITOR_COMMAND( "fold-all", foldAll ),
			EE_CODE_EDITOR_COMMAND( "unfold-all", unfoldAll ),
			EE_CODE_EDITOR_COMMAND( "fold", fold ),
			EE_CODE_EDITOR_COMMAND( "unfold", unfold ),
			{ "open-hover-url",
			  []( Client* client ) {
				  auto* editor = static_cast<UICodeEditor*>( client );
				  if ( !editor->mLink.empty() )
					  Engine::instance()->openURI( editor->mLink );
			  } },
			EE_CODE_EDITOR_COMMAND( "add-cursor-above", addCursorAbove ),
			EE_CODE_EDITOR_COMMAND( "add-cursor-below", addCursorBelow ),
		} );
#undef EE_CODE_EDITOR_COMMAND
	return commands;
}

void UICodeEditor::registerCommands() {
	mDoc->setSharedRefCommands( getDefaultEditorCommands() );
	// This is the only default editor command bound to a specific editor instance.
	mDoc->setCommand( "find-replace", [this] { showFindReplace(); } );

	if ( mUnlockedCmd.empty() ) {
		mUnlockedCmd.reserve( 8 );
		mUnlockedCmd.insert( { "copy", "select-all", "open-containing-folder",
							   "copy-containing-folder-path", "copy-file-path",
							   "copy-file-path-and-position", "open-context-menu",
							   "find-replace" } );
	}
}

void UICodeEditor::showFindReplace() {
	if ( !mFindReplaceEnabled )
		return;
	auto context = mUISceneNode->makeCurrent();
	if ( nullptr == mFindReplace ) {
		mFindReplace = UIDocFindReplace::New( this, mDoc );
		mFindReplace->on( Event::OnVisibleChange, [this]( auto ) {
			sendCommonEvent( mFindReplace->isVisible() ? Event::OnShowFindReplace
													   : Event::OnHideFindReplace );
		} );
	}
	mFindReplace->setReplaceDisabled( mLocked );
	mFindReplace->show();
}

Tools::UIDocFindReplace* UICodeEditor::getFindReplace() {
	return mFindReplace;
}

void UICodeEditor::registerKeybindings() {
	// Bindings use copy-on-write storage, so unmodified editors share both lookup maps and only
	// allocate their own copy if an editor-specific binding is changed.
	mKeyBindings.setKeybinds( *getDefaultKeybindings() );
	mMouseBindings.addMousebinds( getDefaultMousebindings() );
}

void UICodeEditor::onCursorPosChange() {
	mLastActivity.restart();
	sendCommonEvent( Event::OnCursorPosChange );
	invalidateDraw();
	ensureMainThread( [this] { mDocView.ensureCursorVisibility(); } );
}

static bool checkHexa( const std::string& hexStr ) {
	for ( size_t i = 1; i < hexStr.size(); ++i )
		if ( !isxdigit( hexStr[i] ) )
			return false;
	return true;
}

void UICodeEditor::checkMouseOverColor( const Vector2i& position ) {
	if ( !mColorPreview || mDoc->isLoading() )
		return;
	TextPosition pos( resolveScreenPosition( position.asFloat() ) );
	const String& line = mDoc->line( pos.line() ).getText();
	if ( pos.column() >= (Int64)line.size() - 1 ) {
		resetPreviewColor();
		return;
	}
	TextPosition start( mDoc->previousWordBoundary( pos, true, 12, true ) );
	if ( start.isValid() && start.column() > 0 && start.column() < (Int64)line.size() ) {
		TextPosition end( mDoc->nextWordBoundary( pos, true, 12, true ) );
		if ( !end.isValid() )
			return;
		TextRange wordPos = { { start.line(), start.column() - 1 }, end };
		mDoc->getTextToBuffer( wordPos, mMouseOverColorBuffer );
		String& word = mMouseOverColorBuffer;
		bool found = false;
		if ( word[0] == '#' && ( word.size() == 7 || word.size() == 9 ) ) {
			if ( checkHexa( word ) )
				found = true;
		} else {
			wordPos = { start, end };
			mDoc->getTextToBuffer( wordPos, word );
			if ( end.column() < (Int64)line.size() && line[end.column()] == '(' &&
				 ( "rgb" == word || "rgba" == word || "hsl" == word || "hsv" == word ||
				   "hsla" == word || "hsva" == word ) ) {
				const String& text = mDoc->line( start.line() ).getText();
				size_t endFun = String::findCloseBracket( text, end.column(), '(', ')' );
				if ( endFun != std::string::npos ) {
					word.append( text, end.column(), endFun - end.column() + 1 );
					if ( word.find( "--" ) == String::InvalidPos ) {
						found = true;
						wordPos = { wordPos.start(), { wordPos.end().line(), (Int64)endFun + 1 } };
					}
				}
			}
		}
		if ( found ) {
			mPreviewColor = Color::fromString( word.toUtf8() );
			mPreviewColorRange = wordPos;
			invalidateDraw();
		} else {
			resetPreviewColor();
		}
	} else if ( mPreviewColorRange.isValid() ) {
		resetPreviewColor();
	}
}

String UICodeEditor::checkMouseOverLink( const Vector2i& position, bool checkModifiers ) {
	if ( !mInteractiveLinks || ( checkModifiers && !getInput()->isKeyModPressed() ) )
		return resetLinkOver( position );

	TextPosition pos( resolveScreenPosition( position.asFloat() ) );
	if ( pos.line() >= (Int64)mDoc->linesCount() )
		return resetLinkOver( position );

	const String& line = mDoc->line( pos.line() ).getText();
	if ( pos.column() >= (Int64)line.size() - 1 )
		return resetLinkOver( position );

	if ( mDoc->getChar( pos ) == '\n' )
		return resetLinkOver( position );

	TextPosition startB( mDoc->previousSpaceBoundaryInLine( pos, 1024, true ) );
	TextPosition endB( mDoc->nextSpaceBoundaryInLine( pos, 1024, true ) );

	if ( !startB.isValid() || !endB.isValid() )
		return resetLinkOver( position );

	if ( startB.column() >= (Int64)line.size() || endB.column() >= (Int64)line.size() )
		return resetLinkOver( position );

	if ( pos.column() <= startB.column() || pos.column() >= endB.column() )
		return resetLinkOver( position );

	String partialLine( line.substr( startB.column(), endB.column() ) );

	LuaPattern words( LuaPattern::getURIPattern() );
	int start, end = 0;
	std::string linkStr( partialLine.toUtf8() );

	int offset = 0;
	std::vector<std::pair<int, int>> links;
	do {
		if ( words.find( linkStr, start, end, offset ) ) {
			links.emplace_back( std::make_pair( start, end ) );
			offset = end;
		}
	} while ( start != end );

	if ( !links.empty() ) {
		for ( const auto& link : links ) {
			if ( pos.column() >= startB.column() + link.first &&
				 pos.column() <= startB.column() + link.second ) {
				if ( checkModifiers ) {
					getUISceneNode()->setCursor( Cursor::Hand );
					mHandShown = true;
				}
				mLinkPosition = { { startB.line(), startB.column() + link.first },
								  { startB.line(), startB.column() + link.second } };
				mLink = String( linkStr.substr( link.first, link.second - link.first ) );
				invalidateDraw();
				return mLink;
			}
		}
	}

	return resetLinkOver( position );
}

String UICodeEditor::resetLinkOver( const Vector2i& mousePos ) {
	if ( mHandShown ) {
		mHandShown = false;
		updateMouseCursor( mousePos.asFloat() );
		mLinkPosition = TextRange();
		mLink.clear();
		invalidateDraw();
	}
	return "";
}

void UICodeEditor::resetPreviewColor() {
	if ( mPreviewColorRange != TextRange() ) {
		mPreviewColorRange = TextRange();
		mPreviewColor = Color::Transparent;
		invalidateDraw();
	}
}

Float UICodeEditor::getMinimapWidth() const {
	if ( !mMinimapEnabled )
		return 0.f;
	Float w = PixelDensity::dpToPx( mMinimapConfig.width );
	Float pw = getPixelsSize().getWidth();
	// Max [mMinimapConfig.maxPercentWidth]% of the editor view width
	if ( pw != 0 && w / pw > mMinimapConfig.maxPercentWidth )
		w = pw * mMinimapConfig.maxPercentWidth;
	return w;
}

Rectf UICodeEditor::getMinimapRect( const Vector2f& start ) const {
	Float w = getMinimapWidth();
	Float h = getPixelsSize().getHeight() -
			  ( mHScrollBar->isVisible() ? mHScrollBar->getPixelsSize().getHeight() : 0.f );
	return Rectf(
		{ start.x + getPixelsSize().getWidth() - w -
			  ( mVScrollBar->isVisible() ? mVScrollBar->getPixelsSize().getWidth() : 0.f ),
		  start.y },
		Sizef( w, h ) );
}

static const SyntaxStyleType SYNTAX_NORMAL = SyntaxStyleTypes::Normal;

struct MinimapTextRangesVars {
	BatchRenderer* BR;
	Float minimapStart;
	Float charHeight;
	Int64 minimapStartLine;
	Float lineSpacing;
	Rectf rect;
	Float minimapCutoffX;
	Float widthScale;
	Int64 endidx;
	Int64 maxVisibleColumn;
};

void UICodeEditor::drawMinimap( const Vector2f& start, const DocumentLineRange&,
								const DocumentViewLineRange& visibleLineRange ) {
	Float charHeight = PixelDensity::getPixelDensity() * mMinimapConfig.scale;
	// Pixel-aligned rectangles have consistent coverage across GPUs, including with MSAA.
	if ( !mMinimapConfig.allowSmoothing )
		charHeight = eemax( 1.f, Math::round( charHeight ) );
	Float charSpacing =
		eemax( 1.f, eefloor( 0.8 * PixelDensity::getPixelDensity() * mMinimapConfig.scale ) );
	Float lineSpacing = getMinimapLineSpacing();
	Rectf rect( getMinimapRect( start ) );
	if ( !mMinimapConfig.allowSmoothing )
		rect = rect.round();
	Int64 visibleLinesCount = ( static_cast<Int64>( visibleLineRange.second ) -
								static_cast<Int64>( visibleLineRange.first ) );
	Int64 visibleLinesStart = static_cast<Int64>( visibleLineRange.first );
	Float scrollerHeight = visibleLinesCount * lineSpacing;
	Int64 lineCount = getTotalVisibleLines();
	Float visibleY = rect.Top + visibleLinesStart * lineSpacing;
	Int64 maxMinmapLines = eefloor( rect.getHeight() / lineSpacing );
	Int64 minimapStartLine = 0;

	if ( isMinimapFileTooLarge() && visibleLinesCount ) {
		Float scrollPos = static_cast<Float>( visibleLinesStart - 1 ) /
						  (Float)( lineCount - visibleLinesCount - 1 );
		scrollPos = eeclamp( scrollPos, 0.f, 1.f );
		Float scrollPosPixels = scrollPos * ( rect.getHeight() - scrollerHeight );
		visibleY = rect.Top + scrollPosPixels;
		Float t = ( lineCount - visibleLinesStart ) / visibleLinesCount;
		if ( t <= 1 )
			visibleY += scrollerHeight * ( 1.f - t );
		minimapStartLine = visibleLinesStart - eefloor( scrollPosPixels / lineSpacing );
		minimapStartLine = eemax( 0ll, eemin( minimapStartLine, lineCount - maxMinmapLines ) );
	}

	if ( !mMinimapConfig.allowSmoothing )
		visibleY = Math::round( visibleY );

	GlobalBatchRenderer* BR = GlobalBatchRenderer::instance();
	BR->setTexture( nullptr );
	BR->setBlendMode( BlendMode::Alpha() );
	BR->quadsBegin();

	if ( mMinimapConfig.drawBackground ) {
		BR->quadsSetColor( Color( mMinimapBackgroundColor ).blendAlpha( mAlpha ) );
		BR->batchQuad( rect );
	}

	BR->quadsSetColor( Color( mMinimapVisibleAreaColor ).blendAlpha( mAlpha ) );
	BR->batchQuad( { { rect.Left, visibleY }, Sizef( rect.getWidth(), scrollerHeight ) } );
	if ( mMinimapHover || mMinimapDragging ) {
		BR->quadsSetColor( Color( mMinimapHoverColor ).blendAlpha( mAlpha ) );
		BR->batchQuad( { { rect.Left, visibleY }, Sizef( rect.getWidth(), scrollerHeight ) } );
	}

	Float gutterWidth = PixelDensity::dpToPx( mMinimapConfig.gutterWidth );
	if ( !mMinimapConfig.allowSmoothing )
		gutterWidth = Math::round( gutterWidth );
	Float lineY = rect.Top;

	const auto* batchSyntaxType = &SYNTAX_NORMAL;
	auto colorSyntaxType = *batchSyntaxType;
	Color color = mColorScheme.getSyntaxStyle( *batchSyntaxType ).color;
	color.a *= 0.5f;
	Float batchWidth = 0;
	Float batchStart = rect.Left;
	Float minimapCutoffX = rect.Left + rect.getWidth();
	Float widthScale = charSpacing / getGlyphWidth();
	Int64 maxVisibleColumn = eeceil( rect.getWidth() / charSpacing );
	auto flushBatch = [&]() {
		if ( colorSyntaxType != *batchSyntaxType ) {
			Color newColor = mColorScheme.getSyntaxStyle( *batchSyntaxType ).color;

			if ( newColor != Color::Transparent ) {
				newColor.a *= 0.5f;
				color = newColor;
			}

			colorSyntaxType = *batchSyntaxType;
		}

		if ( batchWidth <= 0 )
			return;

		BR->quadsSetColor( color.blendAlpha( mAlpha ) );
		BR->batchQuad( { { batchStart, lineY }, { batchWidth, charHeight } } );

		batchStart += batchWidth;
		batchWidth = 0;
	};

	Int64 endidx = minimapStartLine + maxMinmapLines;
	endidx = eemin( endidx, lineCount - 1 );

	Float minimapStart = rect.Left + gutterWidth;

	// Avoid heap allocating the lambda
	MinimapTextRangesVars v{ BR,   minimapStart,   charHeight, minimapStartLine, lineSpacing,
							 rect, minimapCutoffX, widthScale, endidx,			 maxVisibleColumn };

	const auto drawMinimapTextRanges = [this, &v]( const TextRanges& ranges,
												   const Color& backgroundColor,
												   bool drawCompleteLine = false ) {
		v.BR->quadsSetColor( backgroundColor );
		Int64 lineSkip = -1;
		for ( const auto& range : ranges ) {
			if ( !mDocView.isWrapEnabled() && range.start().column() > v.maxVisibleColumn )
				continue;

			auto rangeStart = mDocView.getVisibleLineRange( range.start() );
			if ( rangeStart.visibleIndex == VisibleIndex::invalid )
				continue;

			auto rangeEnd = mDocView.getVisibleLineRange( range.end() );
			if ( rangeEnd.visibleIndex == VisibleIndex::invalid )
				continue;

			if ( v.minimapStartLine > static_cast<Int64>( rangeEnd.visibleIndex ) ||
				 v.endidx < static_cast<Int64>( rangeStart.visibleIndex ) )
				continue;

			if ( ranges.isSorted() && static_cast<Int64>( rangeStart.visibleIndex ) > v.endidx &&
				 static_cast<Int64>( rangeEnd.visibleIndex ) > v.endidx )
				break;

			if ( lineSkip == static_cast<Int64>( rangeStart.visibleIndex ) )
				continue;

			auto selRects = getTextRangeRectangles(
				range, { 0, v.rect.Top - v.minimapStartLine * v.lineSpacing }, {}, v.lineSpacing,
				DocumentViewLineRange{ static_cast<VisibleIndex>( v.minimapStartLine ),
									   static_cast<VisibleIndex>( v.endidx ) } );

			for ( auto& selRect : selRects ) {
				auto curLine = eefloor( selRect.Top / v.lineSpacing );

				if ( curLine == lineSkip )
					continue;

				selRect.Bottom = selRect.Top + v.charHeight;
				if ( drawCompleteLine ) {
					selRect.Left = v.minimapStart;
					selRect.Right = v.minimapStart + v.rect.getWidth();
				} else {
					selRect.Left = v.minimapStart + selRect.Left * v.widthScale;
					selRect.Right = v.minimapStart + selRect.Right * v.widthScale;
				}

				if ( selRect.Left <= v.minimapCutoffX ) {
					v.BR->batchQuad( mMinimapConfig.allowSmoothing ? selRect : selRect.round() );
				} else {
					lineSkip = curLine;
				}
			}
		}
	};

	auto drawWordMatch = [this, &drawMinimapTextRanges]( const String& text, const Int64& ln ) {
		size_t pos = 0;
		const String& line( mDoc->line( ln ).getText() );
		if ( line.size() > 300 )
			return;
		do {
			pos = line.find( text, pos );
			if ( pos != String::InvalidPos ) {
				Int64 startCol = pos;
				Int64 endCol = pos + text.size();
				TextRange range( { ln, startCol }, { ln, endCol } );
				drawMinimapTextRanges( { range },
									   Color( mMinimapHighlightColor ).blendAlpha( mAlpha ) );
				pos = endCol;
			} else {
				break;
			}
		} while ( true );
	};

	String selectionString;

	if ( mDoc->hasSelection() &&
		 mDoc->getSelection().start().line() == mDoc->getSelection().end().line() ) {
		TextRange selection = mDoc->getSelection( true );
		const String& selectionLine = mDoc->line( selection.start().line() ).getText();
		if ( selection.start().column() >= 0 &&
			 selection.start().column() < (Int64)selectionLine.size() &&
			 selection.end().column() >= 0 &&
			 selection.end().column() < (Int64)selectionLine.size() ) {
			auto text( selectionLine.view().substr( selection.start().column(),
													selection.end().column() -
														selection.start().column() ) );
			static const String notSpaceStr = "\t ";
			if ( !text.empty() &&
				 text.find_first_not_of( notSpaceStr.view() ) != String::InvalidPos ) {
				selectionString = text;
			}
		}
	}

	if ( !mHighlightWord.isEmpty() ) {
		Lock l( mHighlightWordCacheMutex );
		drawMinimapTextRanges( mHighlightWordCache,
							   Color( mMinimapHighlightColor ).blendAlpha( mAlpha ) );
	}

	Int64 minimapStartDocLine =
		mDocView.getVisibleIndexPosition( static_cast<VisibleIndex>( minimapStartLine ) ).line();
	Int64 endDocIdx =
		mDocView.getVisibleIndexPosition( static_cast<VisibleIndex>( endidx ) ).line();
	DocumentLineRange docRange = { minimapStartDocLine, endDocIdx };
	DocumentViewLineRange docViewRange = { static_cast<VisibleIndex>( minimapStartLine ),
										   static_cast<VisibleIndex>( endidx ) };

	for ( auto* plugin : mPlugins ) {
		plugin->minimapDrawBefore( this, docRange, docViewRange, { rect.Left, lineY },
								   { rect.getWidth(), charHeight }, charSpacing, gutterWidth,
								   drawMinimapTextRanges );
	}

	// Taken once instead of several times per line. They also keep the text of each line alive
	// while it is read. The highlighter locks its lines before the document: keep that order.
	// Plugins must not be called while they are held.
	std::optional<Lock> highlighterLock;
	std::optional<TextDocument::ScopedReadLock> documentLock;
	highlighterLock.emplace( mDoc->getHighlighter()->getLinesMutex() );
	documentLock.emplace( *mDoc );

	for ( Int64 line = minimapStartDocLine; line <= endDocIdx; line++ ) {
		if ( !mDocView.isLineVisible( line ) )
			continue;
		batchSyntaxType = &SYNTAX_NORMAL;
		batchStart = rect.Left + gutterWidth;
		batchWidth = 0;

		if ( mHighlightWord.isEmpty() && !selectionString.empty() )
			drawWordMatch( selectionString, line );

		// const auto& tokens = mDoc->getHighlighter()->getLine( line, false );
		mDoc->getHighlighter()->copyLineToBuffer( line, mTokens, false );
		const auto& tokens = mTokens;
		const auto& text = mDoc->line( line ).getText();
		Int64 pos = 0;
		bool wrappedLine = mDocView.isWrappedLine( line );

		if ( wrappedLine ) {
			bool outOfRange = false;
			auto vline = mDocView.getVisibleLineInfo( line );
			size_t curvline = 1;
			Int64 nextLineCol = vline.visualLines[curvline].column();
			Int64 lineLength = text.size();
			Int64 curVisualIndex;
			Float paddingStart =
				vline.paddingStart != 0.f
					? vline.paddingStart / mDocView.getWhiteSpaceWidth() * charSpacing
					: 0.f;

			if ( !mMinimapConfig.allowSmoothing )
				paddingStart = Math::round( paddingStart );

			for ( const auto& token : tokens ) {
				if ( outOfRange )
					break;

				if ( !token.len )
					continue;

				if ( *batchSyntaxType != token.type ) {
					flushBatch();
					batchSyntaxType = &token.type;
				}

				curVisualIndex = static_cast<Int64>( vline.visibleIndex ) + curvline - 1;
				Int64 remainingToken = token.len;

				while ( remainingToken > 0 ) {
					Int64 maxLength = nextLineCol - pos;
					Int64 maxPos = pos + std::min( remainingToken, maxLength );

					if ( curVisualIndex >= minimapStartLine ) {
						for ( auto i = pos; i < maxPos; i++ ) {
							String::StringBaseType ch = text[i];
							if ( ch == ' ' || ch == '\n' ) {
								flushBatch();
								batchSyntaxType = &token.type;
								batchStart += charSpacing;
								while ( i + 1 < maxPos &&
										( text[i + 1] == ' ' || text[i + 1] == '\n' ) ) {
									++i;
									batchStart += charSpacing;
								}
							} else if ( ch == '\t' ) {
								flushBatch();
								batchSyntaxType = &token.type;
								batchStart += charSpacing * mMinimapConfig.tabWidth;
							} else {
								batchWidth += charSpacing;
							}
						}
					}

					remainingToken = remainingToken - ( maxPos - pos );
					pos = maxPos;

					if ( pos == nextLineCol ) {

						if ( curVisualIndex >= minimapStartLine ) {
							flushBatch();
							batchSyntaxType = &token.type;
							lineY += lineSpacing;
						}

						curvline++;
						curVisualIndex = static_cast<Int64>( vline.visibleIndex ) + curvline - 1;
						if ( curvline < vline.visualLines.size() ) {
							nextLineCol = vline.visualLines[curvline].column();
						} else {
							nextLineCol = lineLength;
						}

						batchStart = rect.Left + gutterWidth + paddingStart;
						batchWidth = 0;

						if ( pos == lineLength )
							break;

						if ( curVisualIndex > endidx + 1 ) {
							outOfRange = true;
							break;
						}
					} else if ( !remainingToken ) {
						break;
					}
				}
			}
		} else {
			Int64 tokenPos = 0;
			for ( const auto& token : tokens ) {
				if ( *batchSyntaxType != token.type ) {
					flushBatch();
					batchSyntaxType = &token.type;
				}

				size_t pos = tokenPos;
				size_t end = pos + token.len <= text.size() ? tokenPos + token.len : text.size();

				while ( pos < end ) {
					String::StringBaseType ch = text[pos];

					if ( ch == ' ' || ch == '\n' ) {
						flushBatch();

						do {
							batchStart += charSpacing;
							++pos;
						} while ( pos < end && ( text[pos] == ' ' || text[pos] == '\n' ) );

						continue;
					}

					if ( ch == '\t' ) {
						flushBatch();
						batchStart += charSpacing * mMinimapConfig.tabWidth;
						++pos;
						continue;
					}

					if ( batchStart + batchWidth > minimapCutoffX ) {
						flushBatch();
						break;
					}

					batchWidth += charSpacing;
					++pos;
				}

				tokenPos += token.len;
			}
		}

		flushBatch();
		batchSyntaxType = &SYNTAX_NORMAL;

		if ( !wrappedLine )
			lineY += lineSpacing;
	}

	documentLock.reset();
	highlighterLock.reset();

	for ( auto* plugin : mPlugins ) {
		plugin->minimapDrawAfter( this, docRange, docViewRange, { rect.Left, lineY },
								  { rect.getWidth(), charHeight }, charSpacing, gutterWidth,
								  drawMinimapTextRanges );
	}

	if ( mHighlightTextRange.isValid() && mHighlightTextRange.hasSelection() ) {
		drawMinimapTextRanges( { mHighlightTextRange },
							   Color( mMinimapSelectionColor ).blendAlpha( mAlpha ) );
	}

	if ( mDoc->hasSelection() ) {
		drawMinimapTextRanges( mDoc->getSelectionsSorted(),
							   Color( mMinimapSelectionColor ).blendAlpha( mAlpha ) );
	}

	for ( size_t i = 0; i < mDoc->getSelections().size(); ++i ) {
		const auto& selection = mDoc->getSelectionIndex( i );
		if ( mDocView.isFolded( selection.start().line(), true ) )
			continue;
		Float selectionY =
			rect.Top +
			( static_cast<Int64>( mDocView.getVisibleLineRange( selection.start() ).visibleIndex ) -
			  minimapStartLine ) *
				lineSpacing;
		BR->quadsSetColor( Color( mMinimapCurrentLineColor ).blendAlpha( mAlpha ) );
		BR->batchQuad( { { rect.Left, selectionY }, { rect.getWidth(), lineSpacing } } );
	}

	BR->draw();
}

Vector2f UICodeEditor::getScreenStart() const {
	const auto& screenPos = getScreenPos();
	return Vector2f( eefloor( screenPos.x + mPaddingPx.Left ),
					 eefloor( screenPos.y + mPaddingPx.Top ) );
}

Vector2f UICodeEditor::getScreenScroll() const {
	// Fractional gutter and top bar sizes can put bitmap glyphs between framebuffer pixels.
	return ( getScreenStart() + Vector2f( getGutterWidth(), getPluginsTopSpace() ) ).round() -
		   mScroll;
}

Float UICodeEditor::getMinimapLineSpacing() const {
	return eemax( 1.f, eefloor( 2 * PixelDensity::getPixelDensity() * mMinimapConfig.scale ) );
}

bool UICodeEditor::getShowFoldingRegion() const {
	return mShowFoldingRegion;
}

void UICodeEditor::setShowFoldingRegion( bool showFoldingRegion ) {
	if ( mShowFoldingRegion != showFoldingRegion ) {
		mShowFoldingRegion = showFoldingRegion;
		invalidateDraw();
	}
}

const DrawablePtr& UICodeEditor::getFoldDrawable() const {
	return mFoldDrawable;
}

void UICodeEditor::setFoldDrawable( DrawablePtr foldDrawable ) {
	mFoldDrawable = std::move( foldDrawable );
}

const DrawablePtr& UICodeEditor::getFoldedDrawable() const {
	return mFoldedDrawable;
}

void UICodeEditor::setFoldedDrawable( DrawablePtr foldedDrawable ) {
	mFoldedDrawable = std::move( foldedDrawable );
}

bool UICodeEditor::getFoldsAlwaysVisible() const {
	return mFoldsAlwaysVisible;
}

void UICodeEditor::setFoldsAlwaysVisible( bool foldsAlwaysVisible ) {
	mFoldsAlwaysVisible = foldsAlwaysVisible;
}

Time UICodeEditor::getFoldsRefreshTime() const {
	return mFoldsRefreshTime;
}

void UICodeEditor::setFoldsRefreshTime( const Time& foldsRefreshTime ) {
	mFoldsRefreshTime = foldsRefreshTime;
}

bool UICodeEditor::isMinimapFileTooLarge() const {
	return mDocView.getVisibleLinesCount() > 1 &&
		   mDocView.getVisibleLinesCount() >
			   eefloor( getMinimapRect( getScreenStart() ).getHeight() / getMinimapLineSpacing() );
}

const Time& UICodeEditor::getCursorBlinkTime() const {
	return mBlinkTime;
}

void UICodeEditor::setCursorBlinkTime( const Time& blinkTime ) {
	mBlinkTime = blinkTime;
	if ( mBlinkTime == Time::Zero && !mCursorVisible && hasFocus() &&
		 getUISceneNode()->getWindow()->hasFocus() ) {
		resetCursor();
	}
}

UICodeEditor::CursorShape UICodeEditor::getCursorShape() const {
	return mCursorShape;
}

void UICodeEditor::setCursorShape( CursorShape shape ) {
	if ( mCursorShape == shape )
		return;
	mCursorShape = shape;
	invalidateDraw();
}

bool UICodeEditor::getAutoCloseXMLTags() const {
	return mAutoCloseXMLTags;
}

void UICodeEditor::setAutoCloseXMLTags( bool autoCloseXMLTags ) {
	mAutoCloseXMLTags = autoCloseXMLTags;
}

static bool isAlreadyClosedTag( TextDocument* doc, TextPosition start,
								size_t maxSearchTokens = 1000 ) {
	SyntaxHighlighter* highlighter = doc->getHighlighter();
	TextPosition endOfDoc = doc->endOfDoc();
	do {
		String::StringBaseType ch = doc->getChar( start );
		switch ( ch ) {
			case '>': {
				auto tokenType = highlighter->getTokenTypeAt( start );
				if ( tokenType != "comment"_sst && tokenType != "string"_sst )
					return true;
				break;
			}
			case '<': {
				auto tokenType = highlighter->getTokenTypeAt( start );
				if ( tokenType != "comment"_sst && tokenType != "string"_sst )
					return false;
				break;
			}
			default:
				break;
		}
		start = doc->positionOffset( start, 1 );
	} while ( start.isValid() && start != endOfDoc && --maxSearchTokens );
	return false;
}

bool UICodeEditor::checkAutoCloseXMLTag( const String& text ) {
	if ( !mAutoCloseXMLTags || text.empty() || text.size() > 1 || text[0] != '>' ||
		 mDoc->getSelection().hasSelection() )
		return false;
	TextPosition start( mDoc->getSelection().start() );
	if ( start.line() >= (Int64)mDoc->linesCount() )
		return false;
	const auto& line = mDoc->line( start.line() ).getText();
	if ( start.column() >= (Int64)line.size() || start.column() <= 1 || line.size() < 2 )
		return false;
	if ( line[start.column() - 1] != '>' || ( line.size() > 2 && line[start.column() - 2] == '/' ) )
		return false;
	const SyntaxDefinition& definition =
		mDoc->getHighlighter()->getSyntaxDefinitionFromTextPosition( start );
	if ( !definition.getAutoCloseXMLTags() )
		return false;
	SyntaxStyleType type = mDoc->getHighlighter()->getTokenTypeAt( start );
	if ( type == SyntaxStyleTypes::String || type == SyntaxStyleTypes::Comment )
		return false;
	size_t foundOpenPos = line.find_last_of( "<", start.column() - 1 );
	if ( foundOpenPos == String::InvalidPos || start.column() - foundOpenPos < 1 )
		return false;
	std::string tag( line.substr( foundOpenPos, start.column() - foundOpenPos ).toUtf8() );
	LuaPattern pattern( "<([%w_%-]+).*>" );
	auto match = pattern.gmatch( tag );
	if ( match.matches() && !isAlreadyClosedTag( mDoc.get(), start ) ) {
		mDoc->textInput( String( "</" + match.group( 1 ) + ">" ) );
		mDoc->setSelection( start );
		return true;
	}
	return false;
}

Int64 UICodeEditor::getCurrentColumnCount() const {
	Int64 count = 0;
	mDoc->safeLineOp(
		mDoc->getSelection().start().line(), [this, &count]( TextDocumentLine& line ) {
			const String& lineText = mDoc->line( mDoc->getSelection().start().line() ).getText();
			Int64 lineLen = lineText.size();
			Int64 sel = eemin( mDoc->getSelection().start().column(), lineLen );
			for ( Int64 i = 0; i < sel; i++ )
				count += lineText[i] == '\t' ? mTabWidth : 1;
		} );
	return count;
}

bool UICodeEditor::getFindReplaceEnabled() const {
	return mFindReplaceEnabled;
}

void UICodeEditor::setFindReplaceEnabled( bool findReplaceEnabled ) {
	mFindReplaceEnabled = findReplaceEnabled;
}

const Vector2f& UICodeEditor::getScroll() const {
	return mScroll;
}

bool UICodeEditor::stopMinimapDragging( const Vector2f& mousePos ) {
	if ( mMinimapDragging ) {
		mMinimapDragging = false;
		getEventDispatcher()->setNodeDragging( NULL );
		mVScrollBar->setEnabled( true );
		updateMouseCursor( mousePos );
		updateMipmapHover( mousePos );
		return true;
	}
	return false;
}

static void debounceFindRegions( UISceneNode* sceneNode, std::weak_ptr<TextDocument> weakDoc,
								 Time refreshTime, String::HashType tag ) {
	sceneNode->debounce(
		[sceneNode, weakDoc, refreshTime, tag]() {
			auto doc = weakDoc.lock();
			if ( doc ) {
				if ( doc->getHighlighter()->isTokenizingAsync() ) {
					debounceFindRegions( sceneNode, weakDoc, refreshTime, tag );
				} else {
					doc->getFoldRangeService().findRegions();
				}
			}
		},
		refreshTime, tag );
}

void UICodeEditor::findRegionsDelayed() {
	if ( !mDoc->getFoldRangeService().canFold() )
		return;
	UISceneNode* sceneNode = getUISceneNode();
	if ( sceneNode ) {
		std::weak_ptr<TextDocument> weakDoc = mDoc;
		debounceFindRegions( sceneNode, weakDoc,
							 mFoldsIsFirst ? Milliseconds( 100 ) : mFoldsRefreshTime,
							 mTagFoldRange );

		mFoldsIsFirst = false;
	}
}

void UICodeEditor::refreshTag() {
	mTagFoldRange = String::hash( mDoc->getUUID().toString() + ":foldrange" );
}

bool UICodeEditor::isNotMonospace() const {
	return getLigatureFeatures() != 0 || ( mFont && !mFont->isMonospace() ) ||
		   Text::TextShaperEnabled;
}

void UICodeEditor::updateMouseCursor( const Vector2f& position ) {
	if ( getScreenBounds().contains( position ) ) {
		auto localPos( convertToNodeSpace( position ) );
		bool overGutterOrTop =
			localPos.x < mPaddingPx.Left + getGutterWidth() || localPos.y < mPluginsTopSpace;
		getUISceneNode()->setCursor(
			mHandShown ? Cursor::Hand
					   : ( !overGutterOrTop && !mLocked ? Cursor::IBeam : Cursor::Arrow ) );
	}
}

void UICodeEditor::setTabIndentCharacter( Uint32 chr ) {
	if ( mTabIndentCharacter != chr ) {
		mTabIndentCharacter = chr;
		invalidateDraw();
	}
}

void UICodeEditor::setTabIndentAlignment( CharacterAlignment alignment ) {
	if ( mTabIndentAlignment != alignment ) {
		mTabIndentAlignment = alignment;
		invalidateDraw();
	}
}

bool UICodeEditor::isMonospaceLine( Int64 lineIndex ) const {
	return getLigatureFeatures() == 0 && mFont &&
		   ( ( mFont->isMonospace() &&
			   ( !Text::TextShaperEnabled || mDoc->line( lineIndex ).isAscii() ) ) ||
			 ( mFont->getType() == FontType::TTF &&
			   static_cast<FontTrueType*>( mFont )->isMonospaceForAscii() &&
			   mDoc->line( lineIndex ).isAscii() ) );
}

Float UICodeEditor::editorWidth() const {
	return eemax( 0.f, mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right );
}

Float UICodeEditor::editorHeight() const {
	return eemax( 0.f, mSize.getHeight() - mPaddingPx.Top - mPaddingPx.Bottom );
}

bool UICodeEditor::isScrollable() const {
	return UIWidget::isScrollable() &&
		   ( (Int64)getTotalVisibleLines() - (Int64)getViewPortLineCount().y > 0 );
}

void UICodeEditor::setCursorVisible( bool visible ) {
	if ( visible != mCursorVisible ) {
		mCursorVisible = visible;
		invalidateDraw();
	}
}

bool UICodeEditor::isCursorVisible() const {
	return mCursorVisible;
}

void UICodeEditor::setDisableCursorBlinkingAfterAMinuteOfInactivity(
	bool disableCursorBlinkingAfterAMinuteOfInactivity ) {
	mDisableCursorBlinkingAfterAMinuteOfInactivity = disableCursorBlinkingAfterAMinuteOfInactivity;
}

bool UICodeEditor::isCursorBlinkingAfterAMinuteOfInactivityDisabled() const {
	return mDisableCursorBlinkingAfterAMinuteOfInactivity;
}

void UICodeEditor::setAllowSelectingTextFromGutter( bool allow ) {
	mAllowSelectingTextFromGutter = allow;
}

bool UICodeEditor::allowSelectingTextFromGutter() const {
	return mAllowSelectingTextFromGutter;
}

void UICodeEditor::setTabStops( bool enabled ) {
	if ( mTabStops != enabled ) {
		mTabStops = enabled;
		mDocView.setTabStops( enabled );
	}
}

void UICodeEditor::setKerningEnabled( bool enabled ) {
	if ( mKerningEnabled != enabled ) {
		mKerningEnabled = enabled;
		mDocView.setTextHints( getWidgetTextDrawHints() );
		mLinesWidthCache.clear();
		invalidateLongestLineWidth();
		invalidateDraw();
	}
}

bool UICodeEditor::isKerningEnabled() const {
	return mKerningEnabled;
}

void UICodeEditor::setLigatureFeatures( Uint32 features ) {
	features &= TextHints::OpenTypeFeatures;
	if ( !mLigaturesOverride || mLigatureFeatures != features ) {
		mLigaturesOverride = true;
		mLigatureFeatures = features;
		onTextHintsChanged();
	}
}

Uint32 UICodeEditor::getLigatureFeatures() const {
	return getWidgetTextDrawHints() & TextHints::OpenTypeFeatures;
}

void UICodeEditor::clearLigaturesOverride() {
	if ( mLigaturesOverride ) {
		mLigaturesOverride = false;
		onTextHintsChanged();
	}
}

void UICodeEditor::onTextHintsChanged() {
	mDocView.setTextHints( getWidgetTextDrawHints() );
	mLinesWidthCache.clear();
	invalidateLongestLineWidth();
	invalidateDraw();
}

void UICodeEditor::setTextDirection( TextDirection direction ) {
	if ( direction == mTextDirection )
		return;
	mTextDirection = direction;
	invalidateDraw();
}

TextDirection UICodeEditor::getTextDirection() const {
	return mTextDirection;
}

void UICodeEditor::loadFromXmlNode( const pugi::xml_node& node ) {
	beginAttributesTransaction();

	UITouchDraggableWidget::loadFromXmlNode( node );

	std::string text;
	bool hasElementChildren = false;
	for ( pugi::xml_node child : node.children() ) {
		if ( child.type() == pugi::node_element ) {
			hasElementChildren = true;
			break;
		}
	}

	auto collectText = []( const pugi::xml_node& n, std::string& out, auto& self ) -> void {
		for ( pugi::xml_node c : n.children() ) {
			if ( c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata ) {
				out += c.value();
			} else if ( c.type() == pugi::node_element ) {
				self( c, out, self );
			}
		}
	};

	if ( hasElementChildren ) {
		for ( pugi::xml_node child : node.children() ) {
			if ( child.type() == pugi::node_element ) {
				if ( !text.empty() )
					text += "\n";
				collectText( child, text, collectText );
			}
		}
	} else {
		for ( pugi::xml_node child : node.children() ) {
			if ( child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata ) {
				text += child.value();
			}
		}
		if ( !text.empty() && text.back() == '\n' )
			text.pop_back();
	}

	if ( !text.empty() )
		mDoc->textInput( text );

	endAttributesTransaction();
}

void UICodeEditor::onAutoSize() {
	if ( mHeightPolicy == SizePolicy::WrapContent ) {
		auto visibleLineCount = getTotalVisibleLines();
		Float lineHeight = getLineHeight();
		Float height = std::ceil( lineHeight * visibleLineCount + mPaddingPx.Top +
								  mPaddingPx.Bottom + getTotalTopSpace() );
		if ( mHorizontalScrollBarEnabled && mHScrollBar->isVisible() ) {
			height += std::ceil( mHScrollBar->getPixelsSize().getHeight() );
		}
		setPixelsHeight( height );
	}
}

void UICodeEditor::onClassChange() {
	for ( const auto& name : mClasses ) {
		if ( String::startsWith( name, "language-" ) ) {
			auto langname = std::string_view{ name }.substr( 9 );
			setSyntaxDefinition( SyntaxDefinitionManager::instance()->findFromString( langname ) );
		}
	}
}

bool UICodeEditor::needsHorizontalLength() const {
	return mDocView.getConfig().mode == LineWrapMode::NoWrap ||
		   mLineWrapType == LineWrapType::LineBreakingColumn;
}

void UICodeEditor::setUseDefaultStyle( bool use ) {
	if ( mUseDefaultStyle != use ) {
		mUseDefaultStyle = use;
		invalidateDraw();
	}
}

void UICodeEditor::setDynamicTheming( bool set ) {
	if ( mDynamicTheming != set ) {
		mDynamicTheming = set;
		updateDynamicTheme();
		invalidateDraw();
	}
}

void UICodeEditor::updateDynamicTheme() {
	if ( !mDynamicTheming )
		return;
	Color color( getFontColor() );
	if ( mStyle && mStyle->getProperty( PropertyId::BackgroundColor ) )
		color = getBackgroundColor();
	if ( color != Color::Transparent ) {
		if ( color.perceivedLuminance() > 128 ) {
			setColorScheme( SyntaxColorScheme::getDefaultLight() );
		} else {
			setColorScheme( SyntaxColorScheme::getDefaultDark() );
		}
	}
}

}} // namespace EE::UI
