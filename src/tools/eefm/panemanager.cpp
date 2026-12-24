#include "panemanager.hpp"
#include "config.hpp"
#include "eefm.hpp"
#include "fileoperations.hpp"
#include "location.hpp"
#include "mime.hpp"
#include "placescontroller.hpp"
#include "previewpanel.hpp"
#include "terminalpanel.hpp"
#include "thumbnails.hpp"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <ctime>
#include <eepp/system/filesystem.hpp>
#include <eepp/window/input.hpp>

namespace eefm {

namespace {

std::string sortOrderName( SortOrder order ) {
	return order == SortOrder::Descending ? "descending" : "ascending";
}

const char* PaneLayout = R"xml(
<vbox class="pane" layout_width="0" layout_height="match_parent" min-width="200dp">
	<TabWidget class="pane_tabs" layout_width="match_parent" layout_height="0" layout_weight="1" />
	<hbox class="pane_status_bar" layout_width="match_parent" layout_height="wrap_content">
		<TextView class="pane_status" layout_width="wrap_content" layout_height="wrap_content"
		 max-width="50%" text-overflow="ellipsis" clip="content-box" />
		<hbox class="pane_transfer" layout_width="0" layout_weight="1" gravity="right"
		 layout_height="wrap_content" visible="false">
			<PushButton class="transfer_text tool" layout_width="0" layout_weight="0.8"
			 layout_gravity="center_vertical" expand-text="true" text-align="left" text-overflow="ellipsis"
			 tooltip='@string(eefm_show_operations, "Show Operations")' />
			<ProgressBar class="transfer_bar" layout_width="0" layout_weight="0.2" min-width="0"
			 layout_gravity="center_vertical" display-percent="false" />
			<Loader class="operation_loader" lw="14dp" lh="14dp" outline-thickness="2dp"
			 layout_gravity="center_vertical" margin-right="4dp" fill-color="var(--primary)"
			 visible="false" />
			<PushButton class="transfer_cancel tool" layout_width="wrap_content" layout_height="wrap_content"
			 layout_gravity="center_vertical" icon="action-close"
			 tooltip='@string(eefm_cancel_all_operations, "Cancel All Operations")' />
		</hbox>
	</hbox>
	<hbox class="pane_filter_bar" layout_width="match_parent" layout_height="wrap_content">
		<hbox class="filter_frame" layout_width="0" layout_weight="1" layout_height="wrap_content">
			<SelectButton class="filter_lock" icon="filter-unlock" tooltip='@string(eefm_keep_filter, "Keep Filter When Changing Folders")' layout_gravity="center_vertical" />
			<TextInput class="filter_input" layout_width="0" layout_weight="1" layout_height="wrap_content" layout_gravity="center_vertical" hint='@string(eefm_filter, "Filter...")' />
			<SelectButton class="filter_case" icon="filter-case" tooltip='@string(eefm_match_case, "Match Case")' layout_gravity="center_vertical" />
			<DropDownList class="filter_mode" layout_width="72dp" layout_gravity="center_vertical" tooltip='@string(eefm_match_mode, "Match Mode")' />
		</hbox>
		<PushButton class="filter_close" icon="action-close" tooltip='@string(eefm_hide_filter, "Hide Filter Bar")' layout_gravity="center_vertical" />
	</hbox>
</vbox>
)xml";

/** The translated templates of the file list's dates and counts. The list formats every visible
 *  cell on each redraw, so they are read once and again only when the language changes. */
struct ListTemplates {
	bool loaded{ false };
	std::string language;
	std::string justNow, minutesAgo, timeFormat, todayTime, yesterdayTime, shortDateFormat;
	std::string itemOne, itemMany;
};

static const ListTemplates& listTemplates( UISceneNode* ui ) {
	thread_local ListTemplates templates;
	std::string language = ui->getTranslator().getCurrentLanguage();
	if ( templates.loaded && templates.language == language )
		return templates;
	templates.justNow = ui->i18n( "eefm_just_now", "Just now" ).toUtf8();
	templates.minutesAgo = ui->i18n( "eefm_minutes_ago", "%d minute(s) ago" ).toUtf8();
	templates.timeFormat = ui->i18n( "eefm_time_format", "%H:%M" ).toUtf8();
	templates.todayTime = ui->i18n( "eefm_today_time", "Today %s" ).toUtf8();
	templates.yesterdayTime = ui->i18n( "eefm_yesterday_time", "Yesterday %s" ).toUtf8();
	templates.shortDateFormat = ui->i18n( "eefm_short_date_format", "%d/%m/%y" ).toUtf8();
	templates.itemOne = ui->i18n( "eefm_item_one", "%llu item" ).toUtf8();
	templates.itemMany = ui->i18n( "eefm_item_many", "%llu items" ).toUtf8();
	templates.language = std::move( language );
	templates.loaded = true;
	return templates;
}

/** Dolphin-like dates: "5 minute(s) ago", "Today at 12:02", "29/09/2026 at 12:02". */
std::string formatTime( UISceneNode* ui, Int64 seconds ) {
	const auto& templates = listTemplates( ui );
	std::time_t now = std::time( nullptr );
	std::time_t when = static_cast<std::time_t>( seconds );
	Int64 diff = static_cast<Int64>( now ) - seconds;
	if ( diff >= 0 && diff < 60 )
		return templates.justNow;
	if ( diff >= 0 && diff < 3600 )
		return String::format( templates.minutesAgo, static_cast<int>( diff / 60 ) );
	std::tm local{}, today{};
#if EE_PLATFORM == EE_PLATFORM_WIN
	localtime_s( &local, &when );
	localtime_s( &today, &now );
#else
	localtime_r( &when, &local );
	localtime_r( &now, &today );
#endif
	char clock[16];
	std::strftime( clock, sizeof( clock ), templates.timeFormat.c_str(), &local );
	if ( local.tm_year == today.tm_year && local.tm_yday == today.tm_yday )
		return String::format( templates.todayTime, clock );
	std::time_t yesterday = now - 86400;
	std::tm yesterdayTm{};
#if EE_PLATFORM == EE_PLATFORM_WIN
	localtime_s( &yesterdayTm, &yesterday );
#else
	localtime_r( &yesterday, &yesterdayTm );
#endif
	if ( local.tm_year == yesterdayTm.tm_year && local.tm_yday == yesterdayTm.tm_yday )
		return String::format( templates.yesterdayTime, clock );
	// Short, as Dolphin: the year in two digits.
	char date[32];
	std::strftime( date, sizeof( date ), templates.shortDateFormat.c_str(), &local );
	return std::string( date ) + " " + clock;
}

std::string itemCount( UISceneNode* ui, Uint64 count ) {
	const auto& templates = listTemplates( ui );
	return String::format( count == 1 ? templates.itemOne : templates.itemMany,
						   static_cast<unsigned long long>( count ) );
}

/** Application column labels stay out of the provider-independent VFS model. */
class FileDirectoryModel : public VFSDirectoryModel {
  public:
	FileDirectoryModel( Executor& executor, const Config& config, UISceneNode& ui ) :
		VFSDirectoryModel( executor, config ), mUI( ui ) {}

	std::string columnName( const size_t& column ) const override {
		switch ( column ) {
			case Name:
				return mUI.i18n( "eefm_column_name", "Name" ).toUtf8();
			case Size:
				return mUI.i18n( "eefm_column_size", "Size" ).toUtf8();
			case Modified:
				return mUI.i18n( "eefm_column_modified", "Modified" ).toUtf8();
			case Type:
				return mUI.i18n( "eefm_column_type", "Type" ).toUtf8();
			case Permissions:
				return mUI.i18n( "eefm_column_permissions", "Permissions" ).toUtf8();
			case Owner:
				return mUI.i18n( "eefm_column_owner", "Owner" ).toUtf8();
			case Group:
				return mUI.i18n( "eefm_column_group", "Group" ).toUtf8();
			case Created:
				return mUI.i18n( "eefm_column_created", "Created" ).toUtf8();
			case Accessed:
				return mUI.i18n( "eefm_column_accessed", "Accessed" ).toUtf8();
			case Extension:
				return mUI.i18n( "eefm_column_extension", "File Extension" ).toUtf8();
			case LinkDestination:
				return mUI.i18n( "eefm_column_link_destination", "Link Destination" ).toUtf8();
			case Path:
				return mUI.i18n( "eefm_column_path", "Path" ).toUtf8();
			case FolderName:
				return mUI.i18n( "eefm_column_folder_name", "Folder Name" ).toUtf8();
			default:
				return {};
		}
	}

  private:
	UISceneNode& mUI;
};

} // namespace

PaneManager::PaneManager( App& app ) : mApp( app ), mUI( app.ui() ) {}

PaneManager::~PaneManager() = default;

int PaneManager::activeIndex() const {
	if ( auto* focused = paneForNode( mUI->getEventDispatcher()->getFocusNode() ) )
		return focused->index;
	return mLastFocusedPane;
}

void PaneManager::clearTabs() {
	for ( auto& pane : mPanes ) {
		if ( pane )
			pane->tabList.clear();
	}
}

void PaneManager::loadState( const nlohmann::json& state ) {
	mFilterCaseSensitive = state.value( "filter_case_sensitive", false );
	std::string mode = state.value( "filter_mode", "glob" );
	mFilterMode = mode == "text"	? VFSDirectoryModel::NameFilterMode::PlainText
				  : mode == "regex" ? VFSDirectoryModel::NameFilterMode::RegEx
									: VFSDirectoryModel::NameFilterMode::Glob;
	if ( state.contains( "view" ) && state["view"].is_object() )
		mViewState = state["view"];
}

void PaneManager::saveState( nlohmann::json& state ) {
	state["filter_case_sensitive"] = mFilterCaseSensitive;
	state["filter_mode"] = mFilterMode == VFSDirectoryModel::NameFilterMode::PlainText ? "text"
						   : mFilterMode == VFSDirectoryModel::NameFilterMode::RegEx   ? "regex"
																					   : "glob";
	nlohmann::json panes = nlohmann::json::array();
	for ( auto& pane : mPanes ) {
		nlohmann::json tabs = nlohmann::json::array();
		size_t current = 0;
		for ( Uint32 i = 0; i < pane->tabs->getTabCount(); ++i ) {
			FileTab* tab = findTab( pane->tabs->getTab( i ) );
			if ( !tab )
				continue;
			if ( tab->tab == pane->tabs->getTabSelected() )
				current = tabs.size();
			tabs.push_back( tab->model->uri().toString() );
		}
		panes.push_back( { { "tabs", tabs }, { "current", current } } );
	}
	state["panes"] = panes;
	if ( auto* tab = currentTab() )
		rememberViewState( tab );
	state["view"] = mViewState;
}

void PaneManager::createPane( int index, UIWidget* parent ) {
	auto owned = std::make_unique<Pane>();
	Pane& p = *owned;
	p.index = index;
	p.root = mUI->loadLayoutFromString( PaneLayout, parent )->asType<UIWidget>();
	p.tabs = p.root->findByClass<UITabWidget>( "pane_tabs" );
	p.status = p.root->findByClass<UITextView>( "pane_status" );
	// The status bar counts as empty space for the context menu (as Dolphin): with a full,
	// scrolled list it is the only place to reach Create New, Paste...
	for ( UIWidget* part : { p.root->findByClass<UIWidget>( "pane_status_bar" ),
							 p.root->findByClass<UIWidget>( "pane_transfer" ),
							 static_cast<UIWidget*>( p.status ) } ) {
		part->on( Event::MouseClick, [this, index]( const Event* event ) {
			if ( !( static_cast<const MouseEvent*>( event )->getFlags() & EE_BUTTON_RMASK ) )
				return;
			focusPane( index );
			if ( auto* tab = currentTab( pane( index ) ) )
				mApp.fileOps().showContextMenu( tab, true );
		} );
	}
	p.transferBox = p.root->findByClass( "pane_transfer" );
	p.transferBar = p.root->findByClass<UIProgressBar>( "transfer_bar" );
	p.transferText = p.root->findByClass<UIPushButton>( "transfer_text" );
	p.operationLoader = p.root->findByClass( "operation_loader" );
	p.operationCancel = p.root->findByClass( "transfer_cancel" );
	p.filterBar = p.root->findByClass( "pane_filter_bar" );
	p.filterInput = p.root->findByClass<UITextInput>( "filter_input" );
	p.filterLock = p.root->findByClass<UIPushButton>( "filter_lock" );
	p.filterCase = p.root->findByClass<UIPushButton>( "filter_case" );
	p.filterMode = p.root->findByClass<UIDropDownList>( "filter_mode" );
	p.location.box = mUI->find<UIWidget>( "location_" + String::toString( index ) );
	p.location.input = p.location.box->findByClass<UITextInput>( "location_input" );

	p.tabs->setTabsClosable( true );
	p.tabs->setHideTabBarOnSingleTab( false );
	p.tabs->setAllowRearrangeTabs( true );
	// Tabs can be dragged to the other pane (dragged off the tab bar, then dropped there).
	p.tabs->setAllowDragAndDropTabs( true );
	p.tabs->setAcceptsDropOfWidgetFn( [this, index]( const UIWidget* widget ) {
		const auto* tab = widget->asConstType<UITab>();
		return mApp.isSplit() && tab->getTabWidget() == this->pane( 1 - index ).tabs;
	} );
	p.tabs->on( Event::OnTabSelected, [this, index]( const Event* ) {
		Pane& pane = this->pane( index );
		updateChrome( pane );
		if ( auto* tab = currentTab( pane ) ) {
			auto* filter = pane.filterInput;
			if ( filter->getText().toUtf8() != tab->filter )
				filter->setText( String::fromUtf8( tab->filter ) );
		}
	} );
	p.tabs->on( Event::OnTabClosed, [this, index]( const Event* event ) {
		Pane& pane = this->pane( index );
		const auto* tabEvent = static_cast<const TabEvent*>( event );
		auto it = std::find_if( pane.tabList.begin(), pane.tabList.end(),
								[&]( const auto& tab ) { return tab->tab == tabEvent->getTab(); } );
		// A tab that is not closing moves to the other pane: it is kept for OnTabAdded there.
		bool moving = it != pane.tabList.end() && !tabEvent->getTab()->isClosing();
		if ( moving )
			mMovingTab = std::move( *it );
		else if ( it != pane.tabList.end() ) {
			mRecentClosedTabs.push_back( ( *it )->model->uri() );
			// The view closes at the end of the frame, and until then its pending updates and
			// callbacks still use the tab: its listener owns the tab from here.
			std::shared_ptr<FileTab> closed( std::move( *it ) );
			auto* view = closed->view;
			view->on( Event::OnClose, [closed = std::move( closed )]( const Event* ) {} );
		}
		if ( it != pane.tabList.end() )
			pane.tabList.erase( it );
		positionNewTabButton( pane );
		if ( !pane.tabList.empty() )
			return;
		// Moving its last tab out leaves the pane on the same folder, in a new tab.
		if ( moving ) {
			openTab( pane, mMovingTab->model->uri(), true );
			return;
		}
		// The last tab of a pane closes the pane (or the window when it is the only one).
		if ( index == 1 ) {
			openTab( pane, URI::fromFSPath( Sys::getUserDirectory() ), true );
			// Selecting the replacement tab takes focus; hide its pane afterwards so focus
			// returns to the visible pane rather than staying in the parked tab.
			mApp.setSplit( false );
		} else if ( mApp.isSplit() ) {
			Pane& right = this->pane( 1 );
			for ( auto& tab : right.tabList )
				openTab( pane, tab->model->uri(), false );
			mApp.setSplit( false );
			if ( pane.tabs->getTabCount() > 0 )
				pane.tabs->setTabSelected( 0u );
		} else {
			mApp.quit();
		}
	} );
	p.tabs->on( Event::OnTabAdded, [this, index]( const Event* event ) {
		Pane& pane = this->pane( index );
		const auto* tabEvent = static_cast<const TabEvent*>( event );
		if ( mMovingTab && mMovingTab->tab == tabEvent->getTab() ) {
			mMovingTab->pane = &pane;
			pane.tabList.push_back( std::move( mMovingTab ) );
			focusPane( index );
		}
		positionNewTabButton( pane );
	} );
	for ( auto event : { Event::OnSizeChange, Event::OnDirectionChange } ) {
		p.tabs->getTabBar()->on(
			event, [this, index]( const Event* ) { positionNewTabButton( this->pane( index ) ); } );
	}
	// Dolphin opens a tab with a double click on the empty tab bar.
	p.tabs->getTabBar()->on( Event::MouseDoubleClick, [this, index]( const Event* ) {
		Pane& pane = this->pane( index );
		auto* tab = currentTab( pane );
		openTab( pane, tab ? tab->model->uri() : URI::fromFSPath( Sys::getUserDirectory() ) );
	} );
	p.newTabButton = UIPushButton::New();
	p.newTabButton->setParent( p.tabs->getTabBar() );
	p.newTabButton->addClass( "new_tab" );
	p.newTabButton->setIcon( mApp.icon( "action-new-tab" ) );
	p.newTabButton->on( Event::OnSizeChange, [this, index]( const Event* ) {
		positionNewTabButton( pane( index ) );
	} );
	// App::updateShortcutLabels() sets the tooltip once the panes exist.
	p.newTabButton->onClick( [this, index]( const MouseEvent* ) {
		Pane& pane = this->pane( index );
		focusPane( index );
		auto* tab = currentTab( pane );
		openTab( pane, tab ? tab->model->uri() : URI::fromFSPath( Sys::getUserDirectory() ) );
	} );

	// Location bar
	auto* frame = p.location.box->findByClass( "location_frame" );
	if ( auto* image = frame->findByClass<UIImage>( "location_icon" ) )
		image->setDrawable( mApp.icon( "mime-folder", 14 ) );
	p.location.input->on( Event::OnPressEnter, [this, index]( const Event* ) {
		Pane& pane = this->pane( index );
		if ( auto* tab = currentTab( pane ) ) {
			navigate( tab, Location::parse( pane.location.input->getText().toUtf8() ) );
			tab->view->setFocus();
		}
	} );
	frame->findByClass( "location_clear" )->onClick( [this, index]( const MouseEvent* ) {
		auto* input = this->pane( index ).location.input;
		input->setText( "" );
		input->setFocus();
	} );
	frame->findByClass( "location_history" )->onClick( [this, index]( const MouseEvent* ) {
		showLocationHistory( this->pane( index ) );
	} );
	auto* accept = UIPushButton::New();
	accept->setParent( p.location.box );
	accept->addClass( "tool" );
	accept->setIcon( mApp.icon( "action-accept" ) );
	accept->setTooltipText( mUI->i18n( "eefm_go", "Go" ) );
	accept->setLayoutGravity( UI_VALIGN_CENTER );
	accept->onClick( [this, index]( const MouseEvent* ) {
		Pane& pane = this->pane( index );
		if ( auto* tab = currentTab( pane ) )
			navigate( tab, Location::parse( pane.location.input->getText().toUtf8() ) );
	} );

	// The label is a keyboard-accessible trigger; the indicators open the same popup.
	for ( UIWidget* trigger : { static_cast<UIWidget*>( p.transferText ),
								static_cast<UIWidget*>( p.transferBar ), p.operationLoader } ) {
		trigger->onClick(
			[this, index]( const MouseEvent* ) { mApp.fileOps().showOperations( index ); } );
	}
	p.operationCancel->onClick(
		[this, index]( const MouseEvent* ) { mApp.fileOps().cancelPaneOperations( index ); } );

	// Filter bar
	p.filterMode->getListBox()->addListBoxItems(
		{ mUI->i18n( "eefm_filter_text_short", "Text" ),
		  mUI->i18n( "eefm_filter_glob_short", "Glob" ),
		  mUI->i18n( "eefm_filter_regex_short", "Regex" ) } );
	p.filterMode->getListBox()->setSelected( static_cast<Uint32>( mFilterMode ) );
	p.filterMode->on( Event::OnItemSelected, [this, index]( const Event* ) {
		Uint32 selected = this->pane( index ).filterMode->getListBox()->getItemSelectedIndex();
		if ( selected > 2 )
			return;
		mFilterMode = static_cast<VFSDirectoryModel::NameFilterMode>( selected );
		for ( auto& pane : mPanes ) {
			if ( pane->filterMode->getListBox()->getItemSelectedIndex() != selected )
				pane->filterMode->getListBox()->setSelected( selected );
			for ( auto& tab : pane->tabList )
				applyFilter( tab.get() );
		}
	} );
	static_cast<UISelectButton*>( p.filterCase )->setSelected( mFilterCaseSensitive );
	p.filterCase->onClick( [this]( const MouseEvent* ) {
		mFilterCaseSensitive = !mFilterCaseSensitive;
		for ( auto& pane : mPanes ) {
			static_cast<UISelectButton*>( pane->filterCase )->setSelected( mFilterCaseSensitive );
			for ( auto& tab : pane->tabList )
				applyFilter( tab.get() );
		}
	} );
	p.filterLock->onClick( [this, index]( const MouseEvent* ) {
		Pane& pane = this->pane( index );
		pane.filterLocked = !pane.filterLocked;
		static_cast<UISelectButton*>( pane.filterLock )->setSelected( pane.filterLocked );
		pane.filterLock->setIcon(
			mApp.icon( pane.filterLocked ? "filter-lock" : "filter-unlock" ) );
	} );
	p.filterInput->on( Event::OnTextChanged, [this, index]( const Event* ) {
		Pane& pane = this->pane( index );
		if ( auto* tab = currentTab( pane ) ) {
			tab->filter = pane.filterInput->getText().toUtf8();
			applyFilter( tab );
		}
	} );
	// Escape returns to the files (the filter and the selection stay).
	p.filterInput->on( Event::KeyDown, [this, index]( const Event* event ) {
		if ( event->asKeyEvent()->getKeyCode() != KEY_ESCAPE )
			return;
		if ( auto* tab = currentTab( pane( index ) ) )
			tab->view->setFocus();
	} );
	p.root->findByClass( "filter_close" )->onClick( [this]( const MouseEvent* ) {
		mApp.setFilterBarVisible( false );
	} );

	mPanes[index] = std::move( owned );
}

FileTab* PaneManager::currentTab( Pane& pane ) {
	UITab* selected = pane.tabs->getTabSelected();
	for ( auto& tab : pane.tabList ) {
		if ( tab->tab == selected )
			return tab.get();
	}
	return nullptr;
}

FileTab* PaneManager::currentTab() {
	auto* owner = mPanes[activeIndex()].get();
	return owner ? currentTab( *owner ) : nullptr;
}

FileTab* PaneManager::findTab( UITab* uitab ) {
	for ( auto& pane : mPanes ) {
		for ( auto& tab : pane->tabList ) {
			if ( tab->tab == uitab )
				return tab.get();
		}
	}
	return nullptr;
}

Pane* PaneManager::paneForNode( const Node* node ) const {
	if ( !node )
		return nullptr;
	for ( const auto& pane : mPanes ) {
		if ( !pane )
			continue;
		for ( auto* root : { pane->root, pane->location.box } ) {
			if ( root && ( root == node || root->isParentOf( node ) ) )
				return pane.get();
		}
	}
	return nullptr;
}

void PaneManager::focusPane( int index ) {
	if ( index == 1 && !mApp.isSplit() )
		index = 0;
	Pane& target = pane( index );
	if ( paneForNode( mUI->getEventDispatcher()->getFocusNode() ) != &target ) {
		if ( auto* tab = currentTab( target ) )
			tab->view->setFocus();
	}
	// Startup and tab restoration can already have placed focus here before the tab was ready.
	onFocusChange();
}

void PaneManager::onFocusChange() {
	Pane* focused = paneForNode( mUI->getEventDispatcher()->getFocusNode() );
	if ( !focused || ( mLastFocusedPane == focused->index && focused->root->hasClass( "active" ) ) )
		return;
	mLastFocusedPane = focused->index;
	for ( int i = 0; i < 2; ++i ) {
		Pane& p = pane( i );
		if ( &p == focused ) {
			p.root->addClass( "active" );
			p.location.box->addClass( "active" );
		} else {
			p.root->removeClass( "active" );
			p.location.box->removeClass( "active" );
		}
	}
	updateChrome( *focused );
}

void PaneManager::positionNewTabButton( Pane& target ) {
	if ( !target.newTabButton )
		return;
	// Deferred: tabs are laid out after the event that triggered this.
	target.newTabButton->runOnMainThread( [this, index = target.index] {
		Pane& p = pane( index );
		// After the last tab, which is the leftmost one in RTL.
		const bool rtl = p.tabs->isRTL();
		const Float gap = PixelDensity::dpToPx( 2 );
		Float x = rtl ? p.tabs->getTabBar()->getPixelsSize().getWidth() : 0;
		for ( Uint32 i = 0; i < p.tabs->getTabCount(); ++i ) {
			const UITab* tab = p.tabs->getTab( i );
			const Float left = tab->getPixelsPosition().x;
			x = rtl ? std::min( x, left ) : std::max( x, left + tab->getPixelsSize().getWidth() );
		}
		x = rtl ? std::floor( x - gap - p.newTabButton->getPixelsSize().getWidth() )
				: std::ceil( x + gap );
		Float barHeight = p.tabs->getTabBar()->getPixelsSize().getHeight();
		Float height = p.newTabButton->getPixelsSize().getHeight();
		p.newTabButton->setPixelsPosition(
			x, std::floor( std::max( 0.f, ( barHeight - height ) * 0.5f ) ) );
		p.newTabButton->toFront();
	} );
}

// ---------------------------------------------------------------------------------------------
// Tabs
// ---------------------------------------------------------------------------------------------

FileTab* PaneManager::openTab( Pane& pane, const URI& uri, bool select ) {
	// New tabs inherit the columns, widths and sorting of the tab they were opened from.
	if ( auto* current = currentTab( pane ) )
		rememberViewState( current );
	auto tab = std::make_unique<FileTab>();
	FileTab* raw = tab.get();
	raw->pane = &pane;
	VFSDirectoryModel::Config config;
	config.naturalSort = true;
	config.vfs = mApp.vfs();
	config.showHidden = mApp.showHidden();
	config.updateInterval = mApp.config().files.updateInterval();
	config.runAfter = [ui = mUI]( const Time& delay, auto function ) {
		ui->setTimeout( std::move( function ), delay );
	};
	raw->model = std::make_shared<FileDirectoryModel>( mApp.executor(), config, *mUI );
	raw->model->setIconProvider( [this, raw]( const VFSFileInfo& info ) -> Variant {
		if ( auto thumbnail = mApp.thumbnails().icon( raw, info ) )
			return Variant( std::move( thumbnail ) );
		UIIcon* icon = mApp.fileIcon( info );
		return icon ? Variant( icon ) : Variant();
	} );
	raw->model->setTypeProvider( [this]( const VFSFileInfo& info ) {
		return MimeDatabase::instance().describe( info, &mUI->getTranslator() );
	} );
	raw->model->setTimeFormatter( [this]( Int64 seconds ) { return formatTime( mUI, seconds ); } );
	raw->model->setItemCountFormatter( [this]( Uint64 count ) { return itemCount( mUI, count ); } );
	raw->model->setOnStateChanged( [this, raw] { onTabStateChanged( raw ); } );
	raw->model->setOnRename( [this, raw]( const VFSFileInfo& entry, const std::string& name ) {
		mApp.fileOps().renameEntry( raw, entry, name );
	} );

	raw->view = FileTableView::New();
	auto* view = raw->view;
	view->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	view->setModel( raw->model );
	view->setSelectionType( UIAbstractView::SelectionType::Row );
	view->setSelectionKind( UIAbstractView::SelectionKind::Multiple );
	view->setAutoColumnsWidth( true );
	view->setMainColumn( VFSDirectoryModel::Name );
	view->setFitAllColumnsToWidget( true );
	view->setRowSearchByName( true );
	view->setSingleClickNavigation( mApp.config().files.singleClick );
	// Dragging from the empty area selects with a rectangle, as Dolphin.
	view->setRubberBandSelection( true );
	// Same size as the other icons: glyphs are not scaled to fit (see the stylesheet).
	view->setIconSize( PixelDensity::dpToPxI( 16 ) );
	mApp.thumbnails().attach( raw );
	view->setColumnReorderingEnabled( true );
	view->setColumnWidthModeMenuEnabled( true );
	view->onModelEvent( [this, raw]( const ModelEvent* event ) {
		focusPane( raw->pane->index );
		if ( event->getModelEventType() == ModelEventType::Open ) {
			mApp.fileOps().openRow( raw, event->getModelIndex().row() );
		} else if ( event->getModelEventType() == ModelEventType::OpenMenu ) {
			// Right-clicking an unselected row selects it first.
			if ( !raw->view->getSelection().contains( event->getModelIndex() ) )
				raw->view->getSelection().set( event->getModelIndex() );
			mApp.fileOps().showContextMenu( raw, false );
		}
	} );
	// Middle click opens a folder in a new tab, in the background (as Dolphin and browsers);
	// with the modifier (Ctrl, Cmd on macOS) the new tab is selected and focused.
	view->onRowMiddleClick = [this, raw]( size_t row ) {
		if ( row >= raw->model->rowCount() || !raw->model->entry( row ).isDirectory() )
			return;
		bool select =
			mApp.window()->getInput()->getSanitizedModState() & KeyMod::getDefaultModifier();
		FileTab* tab = openTab( *raw->pane, raw->model->entryURI( row ), select );
		if ( select && tab )
			tab->view->setFocus();
	};
	view->setOnSelectionChange( [this, raw] {
		if ( raw->pane && raw == currentTab( *raw->pane ) )
			updateStatus( *raw->pane );
	} );
	view->onBackgroundMenu = [this, raw] {
		focusPane( raw->pane->index );
		mApp.fileOps().showContextMenu( raw, true );
	};
	view->dragPayload = [raw] { return raw->selectedURIs(); };
	view->onDragStarted = [this] {
		if ( auto* panel = mApp.places().panel() )
			panel->trackDrag();
	};
	view->isFolderRow = [raw]( size_t row ) {
		return row < raw->model->rowCount() && raw->model->entry( row ).isDirectory();
	};
	view->onFilesDropped = [this, raw]( std::optional<size_t> row ) {
		URI destination = raw->model->uri();
		if ( row && *row < raw->model->rowCount() && raw->model->entry( *row ).isDirectory() )
			destination = raw->model->entryURI( *row );
		mApp.fileOps().dropInternalFiles( destination, raw->pane->index );
	};
	raw->tab = pane.tabs->add( Location::displayName( uri ), view, mApp.icon( "mime-folder" ) );
	// The new tab button would sit over a dragged tab: hidden while one moves (a press alone
	// starts a drag, so it waits for the movement), back in place after.
	raw->tab->on( Event::OnPositionChange, [raw]( const Event* ) {
		if ( raw->tab->isDragging() && raw->pane->newTabButton )
			raw->pane->newTabButton->setVisible( false );
	} );
	raw->tab->on( Event::OnDragStop, [this, raw]( const Event* ) {
		if ( !raw->pane->newTabButton )
			return;
		raw->pane->newTabButton->setVisible( true );
		positionNewTabButton( *raw->pane );
	} );
	// Files can be dropped on a tab: they go to that tab's folder.
	raw->tab->on( Event::OnNodeDropped, [this, raw]( const Event* event ) {
		const auto* drop = static_cast<const DropEvent*>( event );
		if ( drop->getDroppedNode() && drop->getDroppedNode()->isType( FileTableView::CellType ) ) {
			mApp.fileOps().dropInternalFiles( raw->model->uri(), raw->pane->index );
		}
	} );
	pane.tabList.push_back( std::move( tab ) );
	applyViewState( raw );
	if ( select || pane.tabs->getTabCount() == 1 )
		pane.tabs->setTabSelected( raw->tab );
	navigate( raw, uri );
	return raw;
}

void PaneManager::closeTab( FileTab* tab ) {
	if ( tab && tab->pane )
		tab->pane->tabs->removeTab( tab->tab );
}

void PaneManager::reopenClosedTab() {
	if ( mRecentClosedTabs.empty() )
		return;

	URI uri = std::move( mRecentClosedTabs.back() );
	mRecentClosedTabs.pop_back();
	openTab( activePane(), uri )->view->setFocus();
}

void PaneManager::updateTabTitle( FileTab* tab ) {
	tab->tab->setText( Location::displayName( tab->model->uri() ) );
	tab->tab->setTooltipText( Location::text( tab->model->uri() ) );
	positionNewTabButton( *tab->pane );
}

// ---------------------------------------------------------------------------------------------
// Navigation
// ---------------------------------------------------------------------------------------------

void PaneManager::navigate( FileTab* tab, URI uri, bool recordHistory ) {
	if ( uri.getPath().empty() )
		uri.setRawPath( "/" );
	if ( recordHistory ) {
		if ( !tab->history.empty() && tab->history[tab->historyIndex] == uri ) {
			tab->model->refresh();
			return;
		}
		if ( !tab->history.empty() )
			tab->history.resize( tab->historyIndex + 1 );
		tab->history.push_back( uri );
		tab->historyIndex = tab->history.size() - 1;
	}
	// Folder item counts list every subfolder: only where that is cheap.
	tab->model->setCountDirectoryItems( mApp.config().files.countFolderItems &&
										uri.getScheme() == "file" );
	if ( !tab->pane->filterLocked && !tab->filter.empty() ) {
		tab->filter.clear();
		if ( tab == currentTab( *tab->pane ) )
			tab->pane->filterInput->setText( "" );
	}
	applyFilter( tab );
	tab->view->beginNavigation();
	tab->model->setURI( uri );
	updateTabTitle( tab );
	if ( tab == currentTab( *tab->pane ) )
		updateChrome( *tab->pane );
}

void PaneManager::onEntryRenamed( const URI& from, const URI& to ) {
	for ( const auto& pane : mPanes ) {
		if ( !pane )
			continue;
		for ( const auto& tab : pane->tabList ) {
			// Rewrite every history entry, including inactive Back/Forward destinations.
			for ( auto& uri : tab->history )
				mApp.vfs()->relocateURI( uri, from, to );
			URI current = tab->model->uri();
			if ( mApp.vfs()->relocateURI( current, from, to ) )
				navigate( tab.get(), std::move( current ), false );
		}
	}
}

void PaneManager::goBack( bool newTab ) {
	auto* tab = currentTab();
	if ( tab && tab->historyIndex > 0 ) {
		if ( newTab ) {
			openTab( *tab->pane, tab->history[tab->historyIndex - 1], false );
		} else {
			tab->selectLater( Location::entryName( tab->model->uri() ) );
			--tab->historyIndex;
			navigate( tab, tab->history[tab->historyIndex], false );
		}
	}
}

void PaneManager::goForward( bool newTab ) {
	auto* tab = currentTab();
	if ( tab && tab->historyIndex + 1 < tab->history.size() ) {
		if ( newTab ) {
			openTab( *tab->pane, tab->history[tab->historyIndex + 1], false );
		} else {
			++tab->historyIndex;
			navigate( tab, tab->history[tab->historyIndex], false );
		}
	}
}

void PaneManager::goUp( UpTarget target ) {
	auto* tab = currentTab();
	if ( !tab )
		return;
	const auto& uri = tab->model->uri();
	URI parent = Location::parent( uri );
	if ( parent == uri )
		return;
	if ( target == UpTarget::BackgroundTab ) {
		openTab( *tab->pane, parent, false );
		return;
	}
	// Like Dolphin, the folder we leave stays selected in its parent.
	if ( target == UpTarget::ForegroundTab ) {
		auto* opened = openTab( *tab->pane, parent );
		opened->selectLater( Location::entryName( uri ) );
		opened->view->setFocus();
	} else {
		tab->selectLater( Location::entryName( uri ) );
		navigate( tab, std::move( parent ) );
	}
}

void PaneManager::goHome() {
	if ( auto* tab = currentTab() )
		navigate( tab, URI::fromFSPath( Sys::getUserDirectory() ) );
}

void PaneManager::showLocationHistory( Pane& pane ) {
	auto* tab = currentTab( pane );
	if ( !tab || tab->history.empty() )
		return;
	UIPopUpMenu* menu = UIPopUpMenu::New();
	// Most recent first, without duplicates.
	std::vector<size_t> shown;
	for ( size_t i = tab->history.size(); i-- > 0; ) {
		bool duplicate = false;
		for ( size_t other : shown )
			duplicate = duplicate || tab->history[other] == tab->history[i];
		if ( duplicate )
			continue;
		shown.push_back( i );
		auto* item = menu->add( Location::text( tab->history[i] ), mApp.icon( "mime-folder" ) );
		item->setData( i );
		if ( i == tab->historyIndex )
			item->addClass( "current" );
		if ( shown.size() >= 20 )
			break;
	}
	menu->on( Event::OnItemClicked, [this, tab]( const Event* event ) {
		size_t index = static_cast<size_t>( event->getNode()->getData() );
		if ( index < tab->history.size() ) {
			tab->historyIndex = index;
			navigate( tab, tab->history[index], false );
		}
	} );
	UIWidget* box = pane.location.box;
	Vector2f pos = box->getScreenPos();
	pos.y += box->getPixelsSize().getHeight();
	menu->showAtScreenPosition( pos );
}

// ---------------------------------------------------------------------------------------------
// Chrome, status and filter
// ---------------------------------------------------------------------------------------------

void PaneManager::updateChrome( Pane& pane ) {
	auto* tab = currentTab( pane );
	if ( !tab )
		return;
	const URI& uri = tab->model->uri();
	if ( !pane.location.input->hasFocus() )
		pane.location.input->setText( Location::text( uri ) );
	updateStatus( pane );
	if ( pane.index != activeIndex() )
		return;
	mUI->find<UIWidget>( "back" )->setEnabled( tab->historyIndex > 0 );
	mUI->find<UIWidget>( "forward" )->setEnabled( tab->historyIndex + 1 < tab->history.size() );
	mUI->find<UIWidget>( "up" )->setEnabled( Location::parent( uri ) != uri );
	mApp.window()->setTitle( String::format( mUI->i18n( "eefm_window_title", "%s — eefm" ).toUtf8(),
											 Location::text( uri ).toUtf8() ) );
	if ( auto* panel = mApp.places().panel() )
		panel->setCurrent( uri );
	mApp.terminal().syncDirectory();
}

void PaneManager::onTabStateChanged( FileTab* tab ) {
	if ( tab->model->loadState() != VFSDirectoryModel::LoadState::Loading )
		tab->view->endNavigation();
	if ( !tab->selectWhenListed.empty() ) {
		if ( tab->selectWhenListed.size() == 1 ) {
			if ( auto row = tab->model->rowOf( tab->selectWhenListed.front() ) ) {
				tab->view->setSelection( tab->model->index( *row ) );
				tab->selectWhenListed.clear();
			}
		} else if ( tab->model->loadState() != VFSDirectoryModel::LoadState::Loading ) {
			std::vector<ModelIndex> indexes;
			indexes.reserve( tab->selectWhenListed.size() );
			for ( size_t row = 0; row < tab->model->rowCount(); ++row ) {
				if ( std::binary_search( tab->selectWhenListed.begin(), tab->selectWhenListed.end(),
										 tab->model->entry( row ).name ) ) {
					indexes.push_back( tab->model->index( row ) );
				}
			}
			if ( !indexes.empty() ) {
				tab->view->getSelection().set( indexes );
				tab->view->scrollToIndex( indexes.front() );
			}
			if ( indexes.size() == tab->selectWhenListed.size() )
				tab->selectWhenListed.clear();
		}
		if ( tab->model->loadState() != VFSDirectoryModel::LoadState::Loading &&
			 tab->selectWhenListedSince.getElapsedTime() > Seconds( 5 ) ) {
			tab->selectWhenListed.clear();
		}
	}
	if ( tab == currentTab( *tab->pane ) )
		updateStatus( *tab->pane );
}

void PaneManager::applyFilter( FileTab* tab ) {
	bool changed = tab->filter != tab->model->nameFilter() ||
				   mFilterMode != tab->model->nameFilterMode() ||
				   mFilterCaseSensitive != tab->model->nameFilterCaseSensitive();
	// The view keeps the selection by row, which shifts when the filter changes: remember the
	// selected entries by name and select those that are still listed.
	std::vector<std::string> selected;
	if ( changed ) {
		for ( size_t row : tab->selectedRows() )
			selected.push_back( tab->model->entry( row ).name );
		tab->view->getSelection().clear();
	}
	tab->model->setNameFilter( tab->filter, mFilterMode, mFilterCaseSensitive );
	std::vector<ModelIndex> visible;
	for ( const auto& name : selected ) {
		if ( auto row = tab->model->rowOf( name ) )
			visible.push_back( tab->model->index( static_cast<int>( *row ) ) );
	}
	if ( !visible.empty() )
		tab->view->getSelection().set( visible );
	if ( tab == currentTab( *tab->pane ) ) {
		// The frame around the input draws the border.
		auto* frame = tab->pane->filterInput->getParent()->asType<UIWidget>();
		if ( tab->model->isNameFilterValid() )
			frame->removeClass( "invalid" );
		else
			frame->addClass( "invalid" );
		updateStatus( *tab->pane );
	}
}

void PaneManager::updateStatus( Pane& pane ) {
	auto* tab = currentTab( pane );
	if ( !tab )
		return;
	auto& model = *tab->model;
	String status;
	if ( model.loadState() == VFSDirectoryModel::LoadState::Error ) {
		const VFSError& error = *model.error();
		std::string text = error.message.empty() ? error.toString() : error.message;
		const bool mtpBusy = model.uri().getScheme() == "mtp" && error.is( VFSErrorCode::IO ) &&
							 error.nativeCode == EBUSY;
		if ( error.is( VFSErrorCode::ConnectionLost ) && model.uri().getScheme() == "mtp" )
			text =
				mUI->i18n( "eefm_mtp_disconnected",
						   "MTP device disconnected. Reopen it from Devices after reconnecting." )
					.toUtf8();
		else if ( mtpBusy || error.is( VFSErrorCode::TimedOut ) ||
				  error.is( VFSErrorCode::ConnectionLost ) )
			text = String::format( mUI->i18n( "eefm_retry_status", "%s (F5 to retry)" ).toUtf8(),
								   text );
		status = String::fromUtf8( text );
	} else {
		Uint64 folders = 0, files = 0, bytes = 0;
		Uint64 selectedFolders = 0, selectedFiles = 0, selectedBytes = 0;
		for ( size_t row = 0; row < model.rowCount(); ++row ) {
			const VFSFileInfo& info = model.entry( row );
			bool selected = tab->view->getSelection().containsRow( static_cast<int>( row ) );
			if ( info.isDirectory() ) {
				++folders;
				selectedFolders += selected;
			} else {
				++files;
				bytes += info.size().value_or( 0 );
				if ( selected ) {
					++selectedFiles;
					selectedBytes += info.size().value_or( 0 );
				}
			}
		}
		auto describe = [this]( Uint64 dirs, Uint64 regular ) {
			std::string text;
			if ( dirs )
				text =
					String::format( ( dirs == 1 ? mUI->i18n( "eefm_folder_one", "%llu folder" )
												: mUI->i18n( "eefm_folder_many", "%llu folders" ) )
										.toUtf8(),
									static_cast<unsigned long long>( dirs ) );
			if ( regular ) {
				const auto files =
					String::format( ( regular == 1 ? mUI->i18n( "eefm_file_one", "%llu file" )
												   : mUI->i18n( "eefm_file_many", "%llu files" ) )
										.toUtf8(),
									static_cast<unsigned long long>( regular ) );
				text =
					text.empty()
						? files
						: String::format( mUI->i18n( "eefm_folder_file_counts", "%s, %s" ).toUtf8(),
										  text, files );
			}
			return text.empty() ? mUI->i18n( "eefm_empty_folder", "Empty folder" ).toUtf8() : text;
		};
		std::string text;
		if ( selectedFolders + selectedFiles > 0 ) {
			text = String::format( mUI->i18n( "eefm_selected_count", "%s selected" ).toUtf8(),
								   describe( selectedFolders, selectedFiles ) );
			if ( selectedFiles ) {
				text += " (";
				text += FileSystem::sizeToString( static_cast<Int64>( selectedBytes ), true );
				text += ')';
			}
		} else {
			text = describe( folders, files );
			if ( files ) {
				text += " (";
				text += FileSystem::sizeToString( static_cast<Int64>( bytes ), true );
				text += ')';
			}
		}
		if ( model.loadState() == VFSDirectoryModel::LoadState::Loading )
			text = String::format( mUI->i18n( "eefm_loading_status", "Loading... %s" ).toUtf8(),
								   text );
		size_t filtered = model.filteredOutCount();
		if ( filtered )
			text = String::format(
				mUI->i18n( "eefm_filtered_status", "%s, %zu hidden by the filter" ).toUtf8(), text,
				filtered );
		auto watch = model.watchStatus();
		if ( watch && *watch == WatchStatus::Polling )
			text = String::format(
				mUI->i18n( "eefm_polling_status", "%s - polling for changes" ).toUtf8(), text );
		else if ( watch && *watch == WatchStatus::Reconnecting )
			text = String::format(
				mUI->i18n( "eefm_reconnecting_status", "%s - reconnecting watcher" ).toUtf8(),
				text );
		status = String::fromUtf8( text );
	}
	pane.status->setText( status );
	if ( pane.index == activeIndex() ) {
		mApp.preview().syncSelection();
		mApp.quickPreview().syncSelection();
	}
}

void PaneManager::rememberViewState( FileTab* tab ) {
	if ( !tab )
		return;
	nlohmann::json view = nlohmann::json::object();
	// Automatic widths follow the view size; only widths set by the user are remembered.
	if ( !tab->view->getAutoColumnsWidth() )
		view["columns"] = tab->view->serializeColumnWidths();
	nlohmann::json hidden = nlohmann::json::array();
	for ( size_t col = 0; col < VFSDirectoryModel::ColumnCount; ++col ) {
		if ( tab->view->isColumnHidden( col ) )
			hidden.push_back( col );
	}
	view["hidden"] = hidden;
	view["main_column"] = tab->view->getMainColumn();
	view["order"] = tab->view->getColumnOrder();
	view["sort_column"] = tab->model->keyColumn();
	view["sort_order"] = sortOrderName( tab->model->sortOrder() );
	mViewState = std::move( view );
}

void PaneManager::applyViewState( FileTab* tab ) {
	auto* view = tab->view;
	view->setColumnsVisible( { VFSDirectoryModel::Name, VFSDirectoryModel::Size,
							   VFSDirectoryModel::Modified, VFSDirectoryModel::Type } );
	if ( !mViewState.is_object() || mViewState.empty() )
		return;
	if ( mViewState.contains( "hidden" ) && mViewState["hidden"].is_array() ) {
		for ( size_t col = 0; col < VFSDirectoryModel::ColumnCount; ++col ) {
			bool hidden = false;
			for ( const auto& value : mViewState["hidden"] )
				hidden = hidden || ( value.is_number() && value.get<size_t>() == col );
			view->setColumnHidden( col, hidden );
		}
	}
	if ( mViewState.contains( "order" ) && mViewState["order"].is_array() ) {
		std::vector<size_t> order;
		for ( const auto& value : mViewState["order"] ) {
			if ( value.is_number() )
				order.push_back( value.get<size_t>() );
		}
		view->setColumnOrder( std::move( order ) );
	}
	size_t mainColumn = mViewState.value( "main_column", size_t( VFSDirectoryModel::Name ) );
	if ( mainColumn < VFSDirectoryModel::ColumnCount && !view->isColumnHidden( mainColumn ) ) {
		view->setMainColumn( mainColumn );
	} else {
		for ( size_t col : view->getColumnOrder() ) {
			if ( !view->isColumnHidden( col ) ) {
				view->setMainColumn( col );
				break;
			}
		}
	}
	if ( mViewState.contains( "columns" ) ) {
		view->setAutoColumnsWidth( false );
		if ( !view->unserializeColumnWidths( mViewState["columns"] ) )
			view->setAutoColumnsWidth( true );
	}
	size_t column = mViewState.value( "sort_column", 0 );
	if ( column < VFSDirectoryModel::ColumnCount ) {
		view->sortByColumn( column, mViewState.value( "sort_order", "ascending" ) == "descending"
										? SortOrder::Descending
										: SortOrder::Ascending );
	}
}

void PaneManager::restoreTabs( const nlohmann::json& state,
							   const std::vector<std::string>& locations, bool forceSplit ) {
	URI home = URI::fromFSPath( Sys::getUserDirectory() );
	bool split = mApp.isSplit();
	if ( !locations.empty() ) {
		if ( forceSplit && locations.size() >= 2 ) {
			openTab( pane( 0 ), Location::parse( locations[0] ) );
			for ( size_t i = 1; i < locations.size(); ++i )
				openTab( pane( 1 ), Location::parse( locations[i] ) );
			split = true;
		} else {
			for ( const auto& location : locations )
				openTab( pane( 0 ), Location::parse( location ) );
			openTab( pane( 1 ), Location::parse( locations.back() ) );
			split = forceSplit || split;
		}
	} else if ( state.contains( "panes" ) && state["panes"].is_array() ) {
		for ( int i = 0; i < 2 && i < static_cast<int>( state["panes"].size() ); ++i ) {
			const auto& saved = state["panes"][i];
			if ( !saved.contains( "tabs" ) || !saved["tabs"].is_array() )
				continue;
			for ( const auto& uri : saved["tabs"] ) {
				if ( uri.is_string() )
					openTab( pane( i ), URI( uri.get<std::string>() ), false );
			}
			Uint32 current = saved.value( "current", 0u );
			if ( current < pane( i ).tabs->getTabCount() )
				pane( i ).tabs->setTabSelected( current );
		}
	}
	for ( int i = 0; i < 2; ++i ) {
		if ( pane( i ).tabList.empty() )
			openTab( pane( i ), home );
	}
	mApp.setSplit( split );
	// Start on the left pane, with the keyboard there too: restoring tabs focuses the views it
	// selects (the right pane's last).
	focusPane( 0 );
}

} // namespace eefm
