#include <eepp/systray/trayicon.hpp>

#include "traybackend.hpp"
#include <eepp/core/containers.hpp>
#include <eepp/core/debug.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/system/log.hpp>
#include <mutex>

namespace EE::System::SystemTray {

using namespace Private;

namespace {

/** IDs of live icons; duplicates would make hosts confuse their placement. */
class LiveIds {
  public:
	static bool acquire( const std::string& id ) {
		std::lock_guard lock( sMutex );
		return sIds.insert( id ).second;
	}

	static void release( const std::string& id ) {
		std::lock_guard lock( sMutex );
		sIds.erase( id );
	}

  private:
	static inline std::mutex sMutex;
	static inline UnorderedSet<std::string> sIds;
};

bool validId( const std::string& id ) {
	if ( id.empty() || id.size() > 255 )
		return false;
	return std::all_of( id.begin(), id.end(), []( char c ) {
		return ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) ||
			   c == '.' || c == '_' || c == '-';
	} );
}

bool convert( const Graphics::Image& image, ImageData& out ) {
	const auto width = image.getWidth();
	const auto height = image.getHeight();
	const auto channels = image.getChannels();
	const Uint8* pixels = image.getPixelsPtr();
	if ( !pixels || !width || !height || width > TrayIcon::MaxImageSize ||
		 height > TrayIcon::MaxImageSize || channels < 1 || channels > 4 )
		return false;
	const size_t count = static_cast<size_t>( width ) * height;
	out.width = width;
	out.height = height;
	out.rgba.resize( count * 4 );
	Uint8* rgba = out.rgba.data();
	for ( size_t i = 0; i < count; ++i, pixels += channels, rgba += 4 ) {
		switch ( channels ) {
			case 1:
				rgba[0] = rgba[1] = rgba[2] = pixels[0];
				rgba[3] = 255;
				break;
			case 2:
				rgba[0] = rgba[1] = rgba[2] = pixels[0];
				rgba[3] = pixels[1];
				break;
			case 3:
				rgba[0] = pixels[0];
				rgba[1] = pixels[1];
				rgba[2] = pixels[2];
				rgba[3] = 255;
				break;
			default:
				rgba[0] = pixels[0];
				rgba[1] = pixels[1];
				rgba[2] = pixels[2];
				rgba[3] = pixels[3];
				break;
		}
	}
	return true;
}

} // namespace

/** Makes an interaction's activation token available to its callbacks, then clears it unless a
 * callback destroyed the icon. */
class TrayIcon::ActivationScope {
  public:
	ActivationScope( TrayIcon& icon, const std::string& token ) :
		mIcon( icon ), mLink( icon.mLink ) {
		icon.mActivationToken = token;
	}

	~ActivationScope() {
		if ( mLink->isAttached() )
			mIcon.mActivationToken.clear();
	}

  private:
	TrayIcon& mIcon;
	std::shared_ptr<IconLink> mLink;
};

std::unique_ptr<TrayIcon> TrayIcon::create( Executor& executor, TrayOptions options ) {
	if ( !validId( options.id ) ) {
		Log::error( "TrayIcon: invalid ID \"%s\"", options.id );
		return nullptr;
	}
	if ( !LiveIds::acquire( options.id ) ) {
		Log::error( "TrayIcon: an icon with ID \"%s\" already exists", options.id );
		return nullptr;
	}
	return std::unique_ptr<TrayIcon>( new TrayIcon( executor, std::move( options ) ) );
}

TrayIcon::TrayIcon( Executor& executor, TrayOptions options ) :
	mId( std::move( options.id ) ),
	mExecutor( executor ),
	mThread( std::this_thread::get_id() ),
	mPreference( options.backend ),
	mInteraction( options.interaction ) {
	mLink = std::make_shared<IconLink>( executor, *this );
	mMenu.mOwner = this;
}

TrayIcon::~TrayIcon() {
	assertThread();
	// No callback may start once destruction begins; the sessions then withdraw the icon.
	mLink->detach();
	mStandby.reset();
	mSession.reset();
	mMenu.mOwner = nullptr;
	LiveIds::release( mId );
}

void TrayIcon::assertThread() const {
	eeASSERTM( std::this_thread::get_id() == mThread,
			   "TrayIcon must be used on the thread that created it" );
}

bool TrayIcon::setIcon( const Graphics::Image& image ) {
	const Graphics::Image* images[] = { &image };
	return setIcon( images );
}

bool TrayIcon::setIcon( std::span<const Graphics::Image* const> images ) {
	assertThread();
	if ( images.empty() )
		return false;
	auto converted = std::make_shared<std::vector<ImageData>>( images.size() );
	for ( size_t i = 0; i < images.size(); ++i ) {
		if ( !images[i] || !convert( *images[i], ( *converted )[i] ) )
			return false;
	}
	mImages = std::move( converted );
	changed();
	return true;
}

void TrayIcon::setIconName( std::string name ) {
	assertThread();
	if ( mIconName == name )
		return;
	mIconName = std::move( name );
	changed();
}

void TrayIcon::setIconTemplate( bool templateImage ) {
	assertThread();
	if ( mTemplateImage == templateImage )
		return;
	mTemplateImage = templateImage;
	changed();
}

void TrayIcon::setTitle( std::string title ) {
	assertThread();
	if ( mTitle == title )
		return;
	mTitle = std::move( title );
	changed();
}

void TrayIcon::setToolTip( std::string toolTip ) {
	assertThread();
	if ( mToolTip == toolTip )
		return;
	mToolTip = std::move( toolTip );
	changed();
}

void TrayIcon::setInteraction( TrayInteraction interaction ) {
	assertThread();
	if ( mInteraction == interaction )
		return;
	mInteraction = interaction;
	changed();
}

void TrayIcon::setMenu( TrayMenu menu ) {
	assertThread();
	// Assignment keeps the owner link of this icon's menu slot and notifies it.
	mMenu = std::move( menu );
}

void TrayIcon::clearMenu() {
	assertThread();
	mMenu.clear();
}

void TrayIcon::show() {
	assertThread();
	if ( mVisible && mState != TrayState::Error )
		return;
	mVisible = true;
	startSession();
}

void TrayIcon::hide() {
	assertThread();
	if ( !mVisible )
		return;
	mVisible = false;
	mDeferredDiagnostic.reset();
	mStandby.reset();
	mSession.reset();
	mEpoch = ++mNextEpoch;
	setStatus( TrayBackend::None, TrayState::Hidden, 0, {} );
}

void TrayIcon::setOnEvent( EventCallback callback ) {
	assertThread();
	mOnEvent = std::move( callback );
}

void TrayIcon::setOnActivate( std::function<void()> callback ) {
	assertThread();
	mOnActivate = std::move( callback );
}

void TrayIcon::setOnStateChanged( StateCallback callback ) {
	assertThread();
	mOnStateChanged = std::move( callback );
}

void TrayIcon::setMenuPresenter( MenuPresenter presenter ) {
	assertThread();
	if ( !closeMenu() )
		return;
	mMenuPresenter = std::move( presenter );
}

void TrayIcon::selectMenuItem( TrayMenuItemId id ) {
	assertThread();
	// Rejects a menu shown for a registration that ended, or never shown.
	if ( mMenuShown )
		handleMenuAction( id );
}

void TrayIcon::setToolTipPresenter( ToolTipPresenter presenter ) {
	assertThread();
	if ( !hideToolTip() )
		return;
	mToolTipPresenter = std::move( presenter );
}

TrayCapabilities TrayIcon::getCapabilities() const {
	auto capabilities = mCapabilities;
	// Presenters only serve backends without a native menu and tooltip.
	if ( mBackend == TrayBackend::XEmbed && mToolTipPresenter )
		capabilities |= TrayCapability::ToolTip;
	return capabilities;
}

bool TrayIcon::dismissPresented() {
	return hideToolTip() && closeMenu();
}

bool TrayIcon::hideToolTip() {
	if ( !mToolTipShown )
		return true;
	mToolTipShown = false;
	if ( !mToolTipPresenter )
		return true;
	// Copies: the presenter may replace itself or destroy this icon, detaching the link.
	auto link = mLink;
	auto presenter = mToolTipPresenter;
	presenter( *this, std::nullopt );
	return link->isAttached();
}

bool TrayIcon::closeMenu() {
	if ( !mMenuShown )
		return true;
	mMenuShown = false;
	if ( !mMenuPresenter )
		return true;
	auto link = mLink;
	auto presenter = mMenuPresenter;
	presenter( *this, std::nullopt );
	return link->isAttached();
}

void TrayIcon::handleHover( bool entered, Math::Vector2i position ) {
	if ( !entered ) {
		static_cast<void>( hideToolTip() );
		return;
	}
	if ( !mToolTipPresenter || ( mToolTip.empty() && mTitle.empty() ) )
		return;
	mToolTipShown = true;
	auto presenter = mToolTipPresenter;
	presenter( *this, position );
}

void TrayIcon::menuChanged() {
	changed();
}

void TrayIcon::changed() {
	if ( !mSession || mPublishQueued )
		return;
	mPublishQueued = true;
	mLink->schedulePublish();
}

void TrayIcon::publish() {
	mPublishQueued = false;
	if ( !mSession )
		return;
	auto icon = snapshot();
	if ( mStandby )
		mStandby->update( icon );
	mSession->update( std::move( icon ) );
}

std::shared_ptr<const IconSnapshot> TrayIcon::snapshot() const {
	auto snapshot = std::make_shared<IconSnapshot>();
	snapshot->id = mId;
	snapshot->title = mTitle;
	snapshot->toolTip = mToolTip;
	snapshot->iconName = mIconName;
	snapshot->images = mImages;
	if ( !mMenu.empty() )
		snapshot->menu = mMenu.snapshot();
	snapshot->interaction = mInteraction;
	snapshot->templateImage = mTemplateImage;
	return snapshot;
}

void TrayIcon::startSession() {
	mDeferredDiagnostic.reset();
	mStandby.reset();
	mSession.reset();
	mEpoch = ++mNextEpoch;
	mPublishQueued = false;
	const auto candidates = TrayBackends::candidates( mPreference );
	if ( candidates.empty() ) {
		setStatus( TrayBackend::None, TrayState::Unavailable, 0,
				   { TrayErrorCode::Unsupported, "No system tray backend in this build" } );
		return;
	}
	mCandidate = 0;
	// The session starts from the current state; publish() sends later changes.
	mSession = TrayBackends::create( candidates.front(), mLink, mEpoch, snapshot() );
	if ( !mSession ) {
		setStatus( TrayBackend::None, TrayState::Unavailable, 0,
				   { TrayErrorCode::Unsupported, "System tray backend unavailable" } );
		return;
	}
	setStatus( candidates.front(), TrayState::Registering, 0, {} );
}

void TrayIcon::startStandby() {
	if ( mStandby || mPreference != TrayBackendPreference::Auto )
		return;
	const auto candidates = TrayBackends::candidates( mPreference );
	for ( size_t i = 0; i < candidates.size(); ++i ) {
		if ( i == mCandidate )
			continue;
		mStandbyEpoch = ++mNextEpoch;
		mStandbyCandidate = static_cast<Uint8>( i );
		mStandby = TrayBackends::create( candidates[i], mLink, mStandbyEpoch, snapshot() );
		if ( mStandby )
			return;
	}
}

void TrayIcon::setStatus( TrayBackend backend, TrayState state, TrayCapabilities capabilities,
						  TrayDiagnostic diagnostic ) {
	if ( mBackend == backend && mState == state && mCapabilities == capabilities &&
		 mDiagnostic.code == diagnostic.code && mDiagnostic.message == diagnostic.message )
		return;
	// What the presenters show belongs to a registration that ends here.
	if ( state != TrayState::Registered || backend != mBackend ) {
		const auto epoch = mEpoch;
		const bool visible = mVisible;
		if ( !dismissPresented() )
			return;
		// A presenter may have hidden or shown the icon again: that status stands.
		if ( mEpoch != epoch || mVisible != visible )
			return;
	}
	if ( diagnostic.code != TrayErrorCode::None && diagnostic.code != mDiagnostic.code )
		Log::info( "TrayIcon \"%s\": %s", mId, diagnostic.message );
	mBackend = backend;
	mState = state;
	mCapabilities = capabilities;
	mDiagnostic = std::move( diagnostic );
	if ( mOnStateChanged ) {
		// The callback may replace itself or destroy this icon.
		auto callback = mOnStateChanged;
		callback( state );
	}
}

void TrayIcon::handleStatus( Uint64 epoch, TrayBackend backend, TrayState state,
							 TrayCapabilities capabilities, TrayDiagnostic diagnostic ) {
	if ( !mVisible )
		return;
	if ( mStandby && epoch == mStandbyEpoch ) {
		if ( state == TrayState::Registered ) {
			// The standby found a host first: it becomes the presentation, the other one goes.
			Log::info( "TrayIcon \"%s\": registered through another backend", mId );
			mSession = std::move( mStandby );
			mEpoch = mStandbyEpoch;
			mCandidate = mStandbyCandidate;
			mDeferredDiagnostic.reset();
			setStatus( backend, state, capabilities, std::move( diagnostic ) );
			return;
		}
		if ( ( state == TrayState::Error ||
			   diagnostic.code == TrayErrorCode::RuntimeUnavailable ) &&
			 !TrayBackends::recovers( backend ) ) {
			// It cannot recover by itself: no reason to keep it watching.
			mStandby.reset();
		}
		// The standby found no host either: the active backend's failure stands now.
		if ( mDeferredDiagnostic && state != TrayState::Registering ) {
			auto deferred = std::move( *mDeferredDiagnostic );
			mDeferredDiagnostic.reset();
			setStatus( mDeferredBackend, mDeferredState, 0, std::move( deferred ) );
		}
		return;
	}
	if ( epoch != mEpoch )
		return;
	if ( state == TrayState::Registered ) {
		mStandby.reset();
		mDeferredDiagnostic.reset();
	} else if ( state == TrayState::Unavailable || state == TrayState::Error ) {
		const bool watching = mStandby != nullptr;
		startStandby();
		if ( !watching && mStandby ) {
			// The other protocol may still find a host: report the failure only if it does not.
			mDeferredBackend = backend;
			mDeferredState = state;
			mDeferredDiagnostic = std::move( diagnostic );
			setStatus( backend, TrayState::Registering, 0, {} );
			return;
		}
	}
	setStatus( backend, state, capabilities, std::move( diagnostic ) );
}

void TrayIcon::handleEvent( const TrayEvent& event ) {
	// Like native tooltips, a presented one goes away on any interaction.
	if ( !hideToolTip() )
		return;
	// A presented menu stands in for the missing native one, also on primary clicks in menu
	// mode. Other backends' hosts own their menus: their requests reach the callbacks.
	const bool menuRequest =
		event.type == TrayEventType::ContextMenu ||
		( event.type == TrayEventType::Activate && mInteraction == TrayInteraction::Menu );
	if ( menuRequest && mBackend == TrayBackend::XEmbed && mMenuPresenter && !mMenu.empty() ) {
		mMenuShown = true;
		auto presenter = mMenuPresenter;
		presenter( *this, event.position );
		return;
	}
	// Copies: a callback may replace callbacks or destroy this icon, detaching the link.
	auto link = mLink;
	const ActivationScope scope( *this, event.activationToken );
	if ( mOnEvent ) {
		auto callback = mOnEvent;
		callback( event );
	}
	if ( event.type == TrayEventType::Activate && link->isAttached() && mOnActivate ) {
		auto callback = mOnActivate;
		callback();
	}
}

void TrayIcon::handleMenuAction( TrayMenuItemId id, const std::string& activationToken ) {
	auto* item = mMenu.find( id );
	// Revalidate against the canonical menu: the native menu may show an older snapshot.
	if ( !item || !mMenu.isSelectable( *item ) )
		return;
	const ActivationScope scope( *this, activationToken );
	switch ( item->type ) {
		case TrayMenuItemType::CheckBox: {
			auto callback = item->onToggle;
			const bool checked = !item->checked;
			item->checked = checked;
			mMenu.changed();
			if ( callback )
				callback( checked );
			break;
		}
		case TrayMenuItemType::Radio: {
			if ( item->checked )
				return;
			auto callback = item->onAction;
			item->checked = true;
			mMenu.uncheckGroup( *item );
			mMenu.changed();
			if ( callback )
				callback();
			break;
		}
		default: {
			auto callback = item->onAction;
			if ( callback )
				callback();
			break;
		}
	}
}

} // namespace EE::System::SystemTray
