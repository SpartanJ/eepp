#include "historymenu.hpp"
#include "placement.hpp"

#include <algorithm>
#include <cmath>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitablecell.hpp>
#include <eepp/ui/uitableview.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uitooltip.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/window.hpp>
#include <utility>

namespace EEClip {

using namespace EE::Math;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

/** A click on the icon takes the focus from the menu before it is reported: within this time, it
 * closes the menu instead of opening it again. */
constexpr auto ReopenGuard = std::chrono::milliseconds( 400 );

constexpr int Width = 440;
constexpr int LargeWidth = 600;
constexpr unsigned LargeRows = 10;
constexpr int MinRows = 3;
/** Around the thumbnails, in dp. */
constexpr int ThumbnailMargin = 2;
/** Of the largest preview, in dp. */
constexpr int PreviewWidth = 400;
constexpr int PreviewHeight = 300;

} // namespace

HistoryMenu::HistoryMenu( UIApplication& app, Executor& executor, const History& history,
						  Callbacks callbacks ) :
	mWindow( *app.getWindow() ),
	mScene( *app.getUI() ),
	mHistory( history ),
	mCallbacks( std::move( callbacks ) ),
	mThumbnails( mScene, executor, [this] { mList->invalidateDraw(); } ),
	mPreviews( mScene, executor, [this] { updatePreview(); } ),
	mModel( std::make_shared<HistoryModel>(
		history, [this]( const auto& content ) { return mThumbnails.get( content ); } ) ) {
	mModel->setLabels( { mScene.i18n( "eeclip_image", "Image" ).toUtf8(),
						 mScene.i18n( "eeclip_files", "files" ).toUtf8() } );
	mScene.combineStyleSheet( R"css(
		#eeclip { border: 1dp solid var(--tab-line); padding: 1dp; }
		.eeclip-bar { padding: 4dp; }
		#history tableview::cell::icon {
			max-width: 64dp;
			max-height: 100%;
			tint: white;
			margin-right: 6dp;
		}
		#status { font-size: 11dp; padding: 4dp 4dp 0dp 4dp; }
	)css" );
	mLayout = mScene.loadLayoutFromString( R"xml(
		<vbox id="eeclip" lw="mp" lh="mp">
			<hbox class="eeclip-bar" lw="mp" lh="wc">
				<TextInput id="search" lw="mp" lh="wc" />
			</hbox>
			<TableView id="history" lw="mp" lh="0dp" layout_weight="1" />
			<hbox id="locked" class="eeclip-bar" lw="mp" lh="wc" visible="false">
				<PushButton id="unlock" lw="mp" lh="wc"
					text="@string(eeclip_unlock_button, Unlock the Saved History…)" />
			</hbox>
			<TextView id="status" lw="mp" lh="wc" word-wrap="true" visible="false" />
			<hbox class="eeclip-bar" lw="mp" lh="wc">
				<PushButton id="pause" lw="0dp" lh="wc" layout_weight="1" />
				<PushButton id="clear" lw="0dp" lh="wc" layout_weight="1" margin-left="4dp"
					text="@string(eeclip_clear_button, Clear…)" />
				<PushButton id="preferences" lw="0dp" lh="wc" layout_weight="1" margin-left="4dp"
					text="@string(eeclip_preferences, Preferences)" />
				<PushButton id="quit" lw="0dp" lh="wc" layout_weight="1" margin-left="4dp"
					text="@string(eeclip_quit, Quit)" />
			</hbox>
		</vbox>)xml" );
	mSearch = mLayout->find<UITextInput>( "search" );
	mList = mLayout->find<UITableView>( "history" );
	mStatus = mLayout->find<UITextView>( "status" );
	mPause = mLayout->find<UIPushButton>( "pause" );
	mStatus->setAccessibilityLive( AccessibilityLive::Polite );
	mList->setAccessibilityLabel( mScene.i18n( "eeclip_history", "Clipboard history" ) );
	mList->setHeadersVisible( false );
	mList->setAutoColumnsWidth( true );
	mList->setFitAllColumnsToWidget( true );
	mList->setMainColumn( HistoryModel::Text );
	mList->setRowSearchByName( false );
	mList->setSingleClickNavigation( true );
	// The keyboard focus stays in the search field, which moves the selection.
	mList->setFocusOnSelection( false );
	mList->setSetupCellCb( [this]( UITableCell* cell ) {
		cell->setExpandTextView( true );
		cell->getTextView()->setTextOverflow( "ellipsis" );
		cell->setTooltipContent( [this, cell] { return createPreview( cell->getCurIndex() ); } );
	} );
	mList->setModel( mModel );
	setPaused( false );

	mSearch->on( Event::OnTextChanged, [this]( const Event* ) {
		update();
		selectRow( 0 );
	} );
	mSearch->on( Event::OnPressEnter,
				 [this]( const Event* ) { copy( selected(), Selection::Clipboard ); } );
	mList->onModelEvent( [this]( const ModelEvent* event ) {
		const auto id = mModel->entryId( event->getModelIndex() );
		if ( event->getModelEventType() == ModelEventType::Open ) {
			copy( id, Selection::Clipboard );
		} else if ( event->getModelEventType() == ModelEventType::OpenMenu ) {
			selectRow( event->getModelIndex().row() );
			showEntryMenu( id );
		}
	} );
	mLayout->on( Event::KeyDown, [this]( const Event* event ) {
		keyDown( *static_cast<const KeyEvent*>( event ) );
	} );
	mPause->onClick( [this]( const MouseEvent* ) {
		mCallbacks.togglePaused();
		mSearch->setFocus();
	} );
	const auto action = [this]( const char* id, std::function<void()>& run ) {
		mLayout->find<UIPushButton>( id )->onClick( [this, &run]( const MouseEvent* ) {
			if ( close() )
				run();
		} );
	};
	action( "unlock", mCallbacks.unlock );
	action( "clear", mCallbacks.clear );
	action( "preferences", mCallbacks.showPreferences );
	action( "quit", mCallbacks.quit );

	mWindow.setCloseRequestCallback( [this]( EE::Window::Window* ) {
		close();
		return false;
	} );
	mInputCallback = mWindow.getInput()->pushCallback( [this]( InputEvent* event ) {
		if ( event->Type == InputEvent::Window &&
			 event->window.type == InputEvent::WindowKeyboardFocusLost && close() )
			mClosedOnFocusLoss = Clock::now();
	} );
}

HistoryMenu::~HistoryMenu() {
	mWindow.getInput()->popCallback( mInputCallback );
	mWindow.setCloseRequestCallback( {} );
}

void HistoryMenu::prepare( unsigned rows ) {
	refresh();
	resize( usableArea( mWindow.getPosition() ), rows, false );
}

void HistoryMenu::toggle( Vector2i position, unsigned rows, std::string_view activationToken ) {
	if ( !close() && Clock::now() - mClosedOnFocusLoss >= ReopenGuard )
		show( position, rows, activationToken );
}

void HistoryMenu::show( std::optional<Vector2i> position, unsigned rows,
						std::string_view activationToken ) {
	if ( !mOpen ) {
		mOpen = true;
		mSearch->setText( "" );
		refresh();
		selectRow( 0 );
		const auto pointer = mWindow.getPosition() + mWindow.getInput()->queryMousePos();
		const auto area = usableArea( position.value_or( pointer ) );
		resize( area, rows, !position );
		const auto place = [this, area, position] {
			if ( !position ) {
				centerIn( mWindow, area );
				return;
			}
			// Below the point, or above it when there is no room, and always inside the area.
			const auto size = mWindow.getSizeInScreenCoordinates();
			const int x = std::min( position->x, area.Right - size.getWidth() );
			int y = position->y;
			if ( y + size.getHeight() > area.Bottom )
				y = std::min( y, area.Bottom ) - size.getHeight();
			mWindow.setPosition( std::max( area.Left, x ), std::max( area.Top, y ) );
		};
		place();
		mWindow.show();
		// Window managers may place a window when it maps.
		place();
	}
	mSearch->setFocus();
	mWindow.activate( activationToken );
}

void HistoryMenu::resize( const Rect& area, unsigned rows, bool large ) {
	const auto scale = mWindow.getScale() > 0 ? mWindow.getScale() : 1.f;
	if ( large )
		rows += LargeRows;
	auto size = toScreen( mWindow, { large ? LargeWidth : Width, Width } );
	size.x = std::min( size.x, area.getWidth() );
	mWindow.setSize( size.getWidth(), size.getHeight() );
	mScene.updateDirtyStyles();
	mScene.updateDirtyLayouts();
	const auto rowHeight = std::max( mList->getRowHeight(), 1.f );
	const auto around = mLayout->getPixelsSize().getHeight() - mList->getPixelsSize().getHeight() +
						mList->getPixelsPadding().getVerticalSum();
	// Only whole rows, as many as the display has room for.
	const auto room =
		static_cast<size_t>( std::max( 1.f, ( area.getHeight() * scale - around ) / rowHeight ) );
	const auto shown = std::min(
		room, std::clamp<size_t>( large ? rows : mHistory.entries().size(), MinRows, rows ) );
	size.y = std::min( static_cast<int>( std::ceil( ( around + rowHeight * shown ) / scale ) ),
					   area.getHeight() );
	mWindow.setSize( size.getWidth(), size.getHeight() );
}

void HistoryMenu::update() {
	// show() reads the history when the menu opens.
	if ( mOpen )
		refresh();
}

void HistoryMenu::refresh() {
	// The rows under the pointer can change.
	closeTooltips();
	mSearch->setHint( mHistory.entries().empty()
						  ? mScene.i18n( "eeclip_empty", "The history is empty" )
						  : mScene.i18n( "eeclip_search", "Type to search" ) );
	const int row = std::max<Int64>( 0, mList->getSelection().first().row() );
	// The selection follows its entry once moved from the top. Until then, new copies take it.
	const auto id = row ? selected() : 0;
	mList->getSelection().clear();
	mThumbnails.keepOnly( mHistory.entries() );
	mModel->refresh( mSearch->getText().toUtf8() );
	updateThumbnailSize();
	const int count = static_cast<int>( mModel->rowCount() );
	for ( int i = 0; id && i < count; ++i ) {
		if ( mModel->entryId( mModel->index( i ) ) == id ) {
			selectRow( i );
			return;
		}
	}
	selectRow( std::min( row, count - 1 ) );
}

void HistoryMenu::setPaused( bool paused ) {
	mPause->setText( paused ? mScene.i18n( "eeclip_resume", "Resume" )
							: mScene.i18n( "eeclip_pause_button", "Pause" ) );
}

void HistoryMenu::setLocked( bool locked ) {
	mLayout->find( "locked" )->setVisible( locked );
}

void HistoryMenu::setStatus( const String& status ) {
	mStatus->setText( status );
	mStatus->setVisible( !status.empty() );
}

bool HistoryMenu::close() {
	if ( !std::exchange( mOpen, false ) )
		return false;
	closeTooltips();
	mWindow.hide();
	return true;
}

void HistoryMenu::copy( Uint64 id, Selection selection, bool onlyText ) {
	if ( id && close() )
		mCallbacks.copy( id, selection, onlyText );
}

void HistoryMenu::updateThumbnailSize() {
	const auto height =
		std::max( 1, static_cast<int>( mList->getRowHeight() -
									   2 * PixelDensity::dpToPxI( ThumbnailMargin ) ) );
	mThumbnails.setSize( { height * 16 / 9, height } );
}

UIWidget* HistoryMenu::createPreview( const ModelIndex& index ) {
	const auto content = mModel->content( index );
	if ( !content || !Thumbnails::supports( *content ) )
		return nullptr;
	const auto scene = mScene.getPixelsSize();
	const Sizef room( std::min( PixelDensity::dpToPx( PreviewWidth ), scene.x * 0.9f ),
					  std::min( PixelDensity::dpToPx( PreviewHeight ), scene.y * 0.6f ) );
	const Sizef size( content->size.x, content->size.y );
	const auto scale = std::min( { room.x / size.x, room.y / size.y, 1.f } );

	auto* layout = UILinearLayout::NewVertical();
	auto* image = UIImage::New();
	image->setScaleType( UIScaleType::FitInside );
	image->setPixelsSize( std::max( 1.f, std::floor( size.x * scale ) ),
						  std::max( 1.f, std::floor( size.y * scale ) ) );
	image->setParent( layout );
	auto* text = UITextView::New();
	text->setText( mModel->describe( *content ) );
	text->setLayoutMarginTop( 4 );
	text->setParent( layout );
	layout->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );

	mPreview = image;
	mPreviewed = content;
	image->on( Event::OnClose, [this, image]( const Event* ) {
		// Another one can be open already.
		if ( mPreview != image )
			return;
		mPreview = nullptr;
		mPreviewed.reset();
		mPreviews.keepOnly( {} );
	} );
	mPreviews.setSize( room.asInt() );
	updatePreview();
	return layout;
}

void HistoryMenu::updatePreview() {
	if ( !mPreview )
		return;
	if ( auto drawable = mPreviews.get( mPreviewed ) )
		mPreview->setDrawable( std::move( drawable ) );
}

void HistoryMenu::closeTooltips() {
	const auto tooltips = mScene.getOpenTooltips();
	for ( auto* tooltip : tooltips )
		tooltip->setVisible( false );
}

Uint64 HistoryMenu::selected() const {
	return mModel->entryId( mList->getSelection().first() );
}

void HistoryMenu::selectRow( int row ) {
	if ( row >= 0 && static_cast<size_t>( row ) < mModel->rowCount() )
		mList->setSelection( mModel->index( row ) );
}

void HistoryMenu::keyDown( const KeyEvent& event ) {
	const auto mod = event.getSanitizedMod();
	switch ( event.getKeyCode() ) {
		case KEY_UP:
		case KEY_DOWN:
		case KEY_PAGEUP:
		case KEY_PAGEDOWN:
			if ( !mod && mModel->rowCount() )
				mList->forceKeyDown( event );
			break;
		case KEY_ESCAPE:
			if ( mSearch->getText().empty() )
				close();
			else
				mSearch->setText( "" );
			break;
		case KEY_DELETE:
			mCallbacks.remove( selected() );
			break;
		case KEY_RETURN:
		case KEY_KP_ENTER:
			// The search field reports the key without modifiers.
			if ( mod && !( mod & ~KEYMOD_SHIFT ) )
				copy( selected(), Selection::Clipboard, true );
			break;
		case KEY_P:
			if ( mod & KeyMod::getDefaultModifier() )
				mCallbacks.togglePin( selected() );
			break;
		default:
			break;
	}
}

void HistoryMenu::showEntryMenu( Uint64 id ) {
	const auto* entry = mHistory.find( id );
	if ( !entry )
		return;
	auto* menu = UIPopUpMenu::New();
	menu->setCloseOnHide( true );
	menu->add( mScene.i18n( "eeclip_copy", "Copy" ), {}, "Enter" )->setId( "copy" );
	const auto& content = *entry->content;
	if ( content.kind == EntryKind::Text && !content.formats.empty() ) {
		menu->add( mScene.i18n( "eeclip_copy_plain", "Copy Without Formatting" ), {},
				   "Shift+Enter" )
			->setId( "copy-text" );
	} else if ( content.kind == EntryKind::Files ) {
		menu->add( mScene.i18n( "eeclip_copy_paths", "Copy the Paths as Text" ), {}, "Shift+Enter" )
			->setId( "copy-text" );
	}
	if ( mPrimarySelection && content.kind != EntryKind::Image ) {
		menu->add( mScene.i18n( "eeclip_copy_primary", "Copy to the Selection (Middle Click)" ) )
			->setId( "copy-primary" );
	}
	menu->add( entry->pinned ? mScene.i18n( "eeclip_unpin", "Unpin" )
							 : mScene.i18n( "eeclip_pin", "Pin" ),
			   {}, "Ctrl+P" )
		->setId( "pin" );
	menu->addSeparator();
	menu->add( mScene.i18n( "eeclip_remove", "Remove" ), {}, "Shift+Delete" )->setId( "remove" );
	menu->on( Event::OnItemClicked, [this, id]( const Event* event ) {
		const auto& action = event->getNode()->getId();
		if ( action == "copy" )
			copy( id, Selection::Clipboard );
		else if ( action == "copy-primary" )
			copy( id, Selection::Primary, true );
		else if ( action == "copy-text" )
			copy( id, Selection::Clipboard, true );
		else if ( action == "pin" )
			mCallbacks.togglePin( id );
		else if ( action == "remove" )
			mCallbacks.remove( id );
	} );
	menu->on( Event::OnMenuHide, [this]( const Event* ) { mSearch->setFocus(); } );
	menu->showAtScreenPosition( mScene.getEventDispatcher()->getMousePosf() );
}

} // namespace EEClip
