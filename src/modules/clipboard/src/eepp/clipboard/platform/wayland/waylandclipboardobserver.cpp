#include <eepp/config.hpp>

#ifdef EE_CLIPBOARD_WAYLAND

#include <eepp/clipboard/platform/wayland/datacontrolprotocol.hpp>
#include <eepp/clipboard/platform/wayland/waylandclientapi.hpp>
#include <eepp/clipboard/platform/wayland/waylandclipboardobserver.hpp>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <list>
#include <memory>
#include <poll.h>
#include <random>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace EE::System::Clipboard::Private {

namespace {

using SteadyClock = std::chrono::steady_clock;
using TimePoint = SteadyClock::time_point;

/** Offered with every publication to recognize it: offers do not tell who made them. */
constexpr std::string_view PublicationPrefix{ "application/x-eepp-publication-" };
constexpr size_t MaxTransfers = 64;
constexpr size_t ReadChunk = 64 * 1024;
/** A client that stops reading a publication for this long does not get the rest of it. */
constexpr auto TransferTimeout = std::chrono::seconds( 30 );
constexpr auto PublishTimeout = std::chrono::seconds( 2 );

// Indices and opcodes of the core protocol, which is stable.
constexpr Uint32 DisplaySync = 0;
constexpr Uint32 DisplayGetRegistry = 1;
constexpr Uint32 RegistryBind = 0;

class FileDescriptor {
  public:
	explicit FileDescriptor( int fd = -1 ) : mFd( fd ) {}

	FileDescriptor( FileDescriptor&& other ) noexcept : mFd( other.release() ) {}

	FileDescriptor& operator=( FileDescriptor&& other ) noexcept {
		reset( other.release() );
		return *this;
	}

	~FileDescriptor() { reset(); }

	void reset( int fd = -1 ) {
		if ( mFd >= 0 )
			::close( mFd );
		mFd = fd;
	}

	int release() { return std::exchange( mFd, -1 ); }

	int get() const { return mFd; }

	explicit operator bool() const { return mFd >= 0; }

  private:
	int mFd;
};

bool setNonBlocking( int fd ) {
	const int flags = fcntl( fd, F_GETFL );
	return flags >= 0 && fcntl( fd, F_SETFL, flags | O_NONBLOCK ) >= 0;
}

/** wl_display_connect() would use up WAYLAND_SOCKET, which belongs to the windows.
 * @return Zero, or the error code. */
int connectTo( const std::string& path, FileDescriptor& connection ) {
	sockaddr_un address{};
	address.sun_family = AF_UNIX;
	if ( path.size() >= sizeof( address.sun_path ) )
		return ENAMETOOLONG;
	std::memcpy( address.sun_path, path.c_str(), path.size() + 1 );
	FileDescriptor fd( ::socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 ) );
	if ( !fd || ::connect( fd.get(), reinterpret_cast<const sockaddr*>( &address ),
						   sizeof( address ) ) < 0 )
		return errno;
	connection = std::move( fd );
	return 0;
}

} // namespace

class WaylandClipboardObserver::Monitor {
  public:
	Monitor( WaylandClipboardObserver& worker, const WaylandClientApi& api,
			 const Observer::ChangeCallback& onChange, const Observer::StatusCallback& onStatus ) :
		mWorker( worker ),
		mApi( api ),
		mOnChange( onChange ),
		mOnStatus( onStatus ),
		mExt( DataControlProtocol::ext( api.seatInterface ) ),
		mWlr( DataControlProtocol::wlr( api.seatInterface ) ),
		mDisplay( nullptr, api.display_disconnect ) {}

	~Monitor() {
		mRead.reset();
		mPublications = {};
		mSources.clear();
		mSeats.clear();
		for ( auto* proxy : { mManager, mSetup, mRegistry } ) {
			if ( proxy )
				mApi.proxy_destroy( proxy );
		}
	}

	ObserverStatus run( FileDescriptor connection ) {
		mDisplay.reset( mApi.display_connect_to_fd( connection.release() ) );
		if ( !mDisplay )
			return { ObserverState::DisplayUnavailable, errno };

		static constexpr struct {
			void ( *global )( void*, wl_proxy*, uint32_t name, const char* interface,
							  uint32_t version );
			void ( *globalRemove )( void*, wl_proxy*, uint32_t name );
		} listener{
			[]( void* data, wl_proxy*, uint32_t name, const char* interface, uint32_t version ) {
				static_cast<Monitor*>( data )->addGlobal( name, interface, version );
			},
			[]( void* data, wl_proxy*, uint32_t name ) {
				auto& self = *static_cast<Monitor*>( data );
				if ( const auto seat = std::ranges::find( self.mSeats, name, &Seat::name );
					 seat != self.mSeats.end() )
					self.removeSeat( *seat );
			},
		};
		mRegistry = mApi.proxy_marshal_flags( display(), DisplayGetRegistry, mApi.registryInterface,
											  mApi.proxy_get_version( display() ), 0, nullptr );
		if ( !mRegistry || !listen( mRegistry, listener, this ) )
			return failure();
		synchronize();

		while ( !mWorker.isStopping() ) {
			startOperations();
			updateRead();
			updatePublications();
			if ( mStatus )
				return *mStatus;
			if ( !wait() )
				return failure();
		}
		if ( mRead )
			finishRead( Err( ReadError::Cancelled ) );
		return { ObserverState::Disconnected };
	}

	/** Completes the operations in progress. */
	void finish() {
		const bool stopping = mWorker.isStopping();
		if ( mRead )
			finishRead( Err( stopping ? ReadError::Cancelled : ReadError::Unavailable ) );
		for ( auto& publication : mPublications ) {
			if ( publication ) {
				publication->operation.complete(
					Err( stopping ? PublishError::Cancelled : PublishError::Unavailable ) );
				publication.reset();
			}
		}
	}

  private:
	struct OfferData {
		OfferData( const WaylandClientApi& api, wl_proxy* proxy ) : api( api ), proxy( proxy ) {}

		OfferData( const OfferData& ) = delete;

		~OfferData() { destroy( api, proxy, DataControlProtocol::Offer::Destroy ); }

		const WaylandClientApi& api;
		wl_proxy* proxy;
		std::vector<std::string> formats;
		std::string publication; // The format that identifies it, if eepp published it.
		bool tooLarge{ false };
	};

	struct Seat {
		Seat( Monitor& monitor, Uint32 name ) : monitor( monitor ), name( name ) {}

		Seat( const Seat& ) = delete;

		~Seat() {
			introduced.clear();
			offers = {};
			destroy( monitor.mApi, device, DataControlProtocol::Device::Destroy );
			if ( proxy )
				monitor.mApi.proxy_destroy( proxy );
		}

		Monitor& monitor;
		Uint32 name;
		wl_proxy* proxy{ nullptr };
		wl_proxy* device{ nullptr };
		std::list<std::unique_ptr<OfferData>> introduced; // Not yet assigned to a selection.
		std::array<std::unique_ptr<OfferData>, 2> offers; // By Selection.
		std::array<bool, 2> supported{};				  // By Selection.
	};

	/** The seats share one state for each selection: the one of the seat that changed it last. */
	struct TrackedSelection {
		Seat* seat{ nullptr };
		Uint64 generation{ 0 };
	};

	/** Content offered to a seat, until another client replaces it. */
	struct Source {
		Source( Monitor& monitor, std::shared_ptr<const PublishedContent> content ) :
			monitor( monitor ), content( std::move( content ) ) {}

		Source( const Source& ) = delete;

		~Source() { destroy( monitor.mApi, proxy, DataControlProtocol::Source::Destroy ); }

		Monitor& monitor;
		wl_proxy* proxy{ nullptr };
		std::shared_ptr<const PublishedContent> content;
	};

	/** A publication whose selection event has not arrived yet. */
	struct Publication {
		ClipboardPublication operation;
		std::string identifier;
		Source* source; // Null once it is cancelled.
		TimePoint deadline;
		Uint64 generation{ 0 }; // Set by the event.
	};

	struct Read {
		explicit Read( ClipboardRead&& operation ) : operation( std::move( operation ) ) {}

		ClipboardRead operation;
		FileDescriptor pipe;
		ClipboardData data;
		CancellationRegistration cancellation;
		/** Set after the end of the data, to handle a change that caused it before trusting it. */
		wl_proxy* fence{ nullptr };
		bool complete{ false };
	};

	struct Transfer {
		FileDescriptor pipe;
		std::shared_ptr<const PublishedContent> content; // Keeps the bytes.
		std::string_view remaining;
		TimePoint deadline;
	};

	static void destroy( const WaylandClientApi& api, wl_proxy* proxy, Uint32 opcode ) {
		if ( proxy ) {
			api.proxy_marshal_flags( proxy, opcode, nullptr, api.proxy_get_version( proxy ),
									 WL_MARSHAL_FLAG_DESTROY );
		}
	}

	wl_proxy* display() const { return reinterpret_cast<wl_proxy*>( mDisplay.get() ); }

	template <typename Listener>
	bool listen( wl_proxy* proxy, const Listener& listener, void* data ) const {
		return mApi.proxy_add_listener(
				   proxy, reinterpret_cast<void ( ** )()>( const_cast<Listener*>( &listener ) ),
				   data ) == 0;
	}

	/** @return A callback that sets done once the server handled every earlier request. */
	template <auto Done> wl_proxy* sync() {
		static constexpr struct {
			void ( *done )( void*, wl_proxy*, uint32_t );
		} listener{
			[]( void* data, wl_proxy*, uint32_t ) { ( static_cast<Monitor*>( data )->*Done )(); } };
		auto* callback =
			mApi.proxy_marshal_flags( display(), DisplaySync, mApi.callbackInterface,
									  mApi.proxy_get_version( display() ), 0, nullptr );
		if ( callback )
			listen( callback, listener, this );
		return callback;
	}

	void release( wl_proxy*& callback ) {
		if ( callback )
			mApi.proxy_destroy( std::exchange( callback, nullptr ) );
	}

	void synchronize() {
		release( mSetup );
		mSetup = sync<&Monitor::synchronized>();
	}

	/** The first time, the globals are known. Later, the initial selections of new seats are. */
	void synchronized() {
		release( mSetup );
		if ( !mManager ) {
			const auto& global = mExtGlobal.version ? mExtGlobal : mWlrGlobal;
			if ( !global.version ) {
				mStatus = { ObserverState::WaylandUnsupported };
				return;
			}
			mProtocol = mExtGlobal.version ? &mExt : &mWlr;
			mManager = bind( global.name, mProtocol->manager,
							 std::min<Uint32>( global.version, mProtocol->manager.version ) );
			if ( !mManager ) {
				mStatus = failure();
				return;
			}
			for ( auto& seat : mSeats )
				addDevice( seat );
			synchronize();
		} else if ( !mReady ) {
			updateState();
		}
	}

	wl_proxy* bind( Uint32 name, const wl_interface& interface, Uint32 version ) const {
		return mApi.proxy_marshal_flags( mRegistry, RegistryBind, &interface, version, 0, name,
										 interface.name, version, nullptr );
	}

	void addGlobal( Uint32 name, std::string_view interface, Uint32 version ) {
		if ( interface == mExt.manager.name ) {
			mExtGlobal = { name, version };
		} else if ( interface == mWlr.manager.name ) {
			mWlrGlobal = { name, version };
		} else if ( interface == mApi.seatInterface->name ) {
			auto& seat = mSeats.emplace_back( *this, name );
			if ( mManager ) {
				addDevice( seat );
				synchronize();
			}
		}
	}

	void addDevice( Seat& seat ) {
		static constexpr DataControlProtocol::Device::Listener listener{
			[]( void* data, wl_proxy*, wl_proxy* offer ) {
				if ( offer )
					static_cast<Seat*>( data )->monitor.introduce( *static_cast<Seat*>( data ),
																   offer );
			},
			[]( void* data, wl_proxy*, wl_proxy* offer ) {
				static_cast<Seat*>( data )->monitor.select( *static_cast<Seat*>( data ),
															Selection::Clipboard, offer );
			},
			[]( void* data, wl_proxy* ) {
				static_cast<Seat*>( data )->monitor.removeSeat( *static_cast<Seat*>( data ) );
			},
			[]( void* data, wl_proxy*, wl_proxy* offer ) {
				static_cast<Seat*>( data )->monitor.select( *static_cast<Seat*>( data ),
															Selection::Primary, offer );
			},
		};
		seat.proxy = bind( seat.name, *mApi.seatInterface, 1 );
		if ( !seat.proxy )
			return;
		seat.device = mApi.proxy_marshal_flags(
			mManager, DataControlProtocol::Manager::GetDataDevice, &mProtocol->device,
			mApi.proxy_get_version( mManager ), 0, nullptr, seat.proxy );
		if ( seat.device )
			listen( seat.device, listener, &seat );
	}

	/** The seat is gone, or the compositor withdrew the access to it. */
	void removeSeat( Seat& seat ) {
		std::array<bool, 2> lost{};
		for ( size_t i = 0; i < mSelections.size(); ++i ) {
			if ( mSelections[i].seat == &seat ) {
				lost[i] = seat.offers[i] != nullptr;
				mSelections[i].seat = nullptr;
			}
		}
		mSeats.remove_if( [&seat]( const Seat& other ) { return &other == &seat; } );
		if ( !mReady )
			return;
		for ( size_t i = 0; i < lost.size(); ++i ) {
			if ( lost[i] )
				emit( static_cast<Selection>( i ), ChangeReason::OwnerDisconnected );
		}
		updateState();
	}

	void reportReady() {
		mManagerRequested = mWorker.isManagerRequested();
		mOnStatus( { ObserverState::Ready, 0, mPrimary,
					 mManagerRequested ? ManagerState::Unsupported : ManagerState::Off } );
	}

	void updateState() {
		const auto connected = std::ranges::count_if(
			mSeats, []( const Seat& seat ) { return seat.device != nullptr; } );
		if ( !connected ) {
			mReady = false;
			finish();
			mOnStatus( { ObserverState::SeatUnavailable } );
			return;
		}
		if ( mReady )
			return;
		mReady = true;
		mWorker.accept();
		const bool primary =
			std::ranges::any_of( mSeats, []( const Seat& seat ) { return seat.supported[1]; } );
		mPrimary = primary;
		reportReady();
		for ( const auto kind : { Selection::Clipboard, Selection::Primary } ) {
			if ( kind == Selection::Primary && !primary )
				continue;
			const auto index = static_cast<size_t>( kind );
			const auto owner = std::ranges::find_if(
				mSeats, [index]( const Seat& seat ) { return seat.offers[index] != nullptr; } );
			mSelections[index].seat = owner != mSeats.end() ? &*owner : nullptr;
			emit( kind, ChangeReason::Initial );
		}
	}

	void introduce( Seat& seat, wl_proxy* proxy ) {
		static constexpr DataControlProtocol::Offer::Listener listener{
			[]( void* data, wl_proxy*, const char* mimeType ) {
				auto& offer = *static_cast<OfferData*>( data );
				const std::string_view format( mimeType );
				if ( format.starts_with( PublicationPrefix ) ) {
					offer.publication = format;
				} else if ( offer.formats.size() == MaxFormats || format.size() > MaxFormatName ) {
					offer.tooLarge = true;
				} else if ( !format.empty() &&
							std::ranges::find( offer.formats, format ) == offer.formats.end() ) {
					offer.formats.emplace_back( format );
				}
			} };
		auto offer = std::make_unique<OfferData>( mApi, proxy );
		listen( proxy, listener, offer.get() );
		seat.introduced.push_back( std::move( offer ) );
	}

	void select( Seat& seat, Selection kind, wl_proxy* proxy ) {
		const auto index = static_cast<size_t>( kind );
		seat.supported[index] = true;
		const bool hadOffer = seat.offers[index] != nullptr;
		seat.offers[index].reset();
		if ( proxy ) {
			const auto offer = std::ranges::find_if(
				seat.introduced, [proxy]( const auto& offer ) { return offer->proxy == proxy; } );
			if ( offer != seat.introduced.end() ) {
				seat.offers[index] = std::move( *offer );
				seat.introduced.erase( offer );
			}
		}
		if ( !mReady )
			return;

		auto& selection = mSelections[index];
		if ( !seat.offers[index] ) {
			// Another seat may still have the selection that was reported.
			if ( selection.seat == &seat && hadOffer )
				emit( kind, ChangeReason::Cleared );
			return;
		}
		selection.seat = &seat;
		auto& publication = mPublications[index];
		const bool self = publication && !publication->generation &&
						  seat.offers[index]->publication == publication->identifier;
		if ( self )
			publication->generation = selection.generation + 1;
		emit( kind, ChangeReason::OwnerSet, self );
	}

	OfferData* offer( Selection kind ) const {
		const auto index = static_cast<size_t>( kind );
		const auto* seat = mSelections[index].seat;
		return seat ? seat->offers[index].get() : nullptr;
	}

	void emit( Selection kind, ChangeReason reason, bool self = false ) {
		mOnChange( { ++mSelections[static_cast<size_t>( kind )].generation, kind, reason,
					 offer( kind ) != nullptr, self } );
	}

	void startOperations() {
		if ( mReady && mManagerRequested != mWorker.isManagerRequested() )
			reportReady();
		if ( !mRead ) {
			if ( auto operation = mWorker.takeRead() )
				startRead( std::move( *operation ) );
		}
		while ( auto operation = mWorker.takePublication() )
			startPublication( std::move( *operation ) );
	}

	std::optional<ReadError> interrupted( const ClipboardRead& operation ) const {
		if ( operation.cancel.isCancellationRequested() )
			return ReadError::Cancelled;
		if ( !mReady )
			return ReadError::Unavailable;
		if ( operation.generation !=
			 mSelections[static_cast<size_t>( operation.selection )].generation )
			return ReadError::Stale;
		if ( SteadyClock::now() >= operation.deadline )
			return ReadError::Timeout;
		return {};
	}

	void startRead( ClipboardRead&& operation ) {
		if ( const auto error = interrupted( operation ) ) {
			operation.complete( Err( *error ) );
			return;
		}
		const auto* source = offer( operation.selection );
		if ( !source ) {
			operation.complete( Err( ReadError::NoSelection ) );
			return;
		}
		if ( operation.format.empty() ) {
			if ( source->tooLarge )
				operation.complete( Err( ReadError::TooLarge ) );
			else
				operation.complete(
					Ok( Offer{ operation.generation, operation.selection, source->formats } ) );
			return;
		}
		if ( std::ranges::find( source->formats, operation.format ) == source->formats.end() ) {
			operation.complete( Err( ReadError::UnsupportedFormat ) );
			return;
		}

		int ends[2];
		if ( pipe2( ends, O_CLOEXEC ) < 0 ) {
			operation.complete( Err( ReadError::NativeFailure ) );
			return;
		}
		mRead.emplace( std::move( operation ) );
		mRead->pipe.reset( ends[0] );
		const FileDescriptor writeEnd( ends[1] );
		// The other client gets the write end, and may not expect it to be non-blocking.
		if ( !setNonBlocking( ends[0] ) ) {
			finishRead( Err( ReadError::NativeFailure ) );
			return;
		}
		mApi.proxy_marshal_flags( source->proxy, DataControlProtocol::Offer::Receive, nullptr,
								  mApi.proxy_get_version( source->proxy ), 0,
								  mRead->operation.format.c_str(), writeEnd.get() );
		mRead->cancellation =
			mRead->operation.cancel.onCancel( [&worker = mWorker] { worker.wake(); } );
	}

	void receive() {
		std::array<Uint8, ReadChunk> chunk;
		// Leave the loop now and then: a fast client could keep the pipe full.
		for ( int i = 0; i < 16; ++i ) {
			const auto size = ::read( mRead->pipe.get(), chunk.data(), chunk.size() );
			if ( size < 0 ) {
				if ( errno == EINTR )
					continue;
				if ( errno != EAGAIN && errno != EWOULDBLOCK )
					finishRead( Err( ReadError::NativeFailure ) );
				return;
			}
			if ( size == 0 ) {
				mRead->pipe.reset();
				mRead->fence = sync<&Monitor::fenced>();
				if ( !mRead->fence )
					finishRead( Err( ReadError::NativeFailure ) );
				return;
			}
			auto& data = mRead->data;
			if ( static_cast<size_t>( size ) > mRead->operation.maxBytes - data.size() ) {
				finishRead( Err( ReadError::TooLarge ) );
				return;
			}
			data.insert( data.end(), chunk.begin(), chunk.begin() + size );
		}
	}

	void fenced() {
		if ( mRead ) {
			release( mRead->fence );
			mRead->complete = true;
		}
	}

	void updateRead() {
		if ( !mRead )
			return;
		if ( const auto error = interrupted( mRead->operation ) )
			finishRead( Err( *error ) );
		else if ( mRead->complete )
			finishRead( Ok( std::move( mRead->data ) ) );
	}

	void finishRead( ClipboardRead::Result result ) {
		release( mRead->fence );
		mRead->cancellation.reset();
		auto complete = std::move( mRead->operation.complete );
		mRead.reset();
		complete( std::move( result ) );
	}

	void startPublication( ClipboardPublication&& operation ) {
		const auto index = static_cast<size_t>( operation.selection );
		auto content = PublishedContent::create( std::move( operation.content ) );
		if ( !content ) {
			operation.complete( Err( content.error() ) );
			return;
		}
		const auto usable = [index]( const Seat& seat ) {
			return seat.device && seat.supported[index];
		};
		auto* seat = mSelections[index].seat;
		if ( !seat || !usable( *seat ) ) {
			const auto other = std::ranges::find_if( mSeats, usable );
			seat = other != mSeats.end() ? &*other : nullptr;
		}
		if ( !mReady || !seat ) {
			operation.complete( Err( PublishError::Unavailable ) );
			return;
		}

		static constexpr DataControlProtocol::Source::Listener listener{
			[]( void* data, wl_proxy*, const char* mimeType, int32_t fd ) {
				static_cast<Source*>( data )->monitor.send( *static_cast<Source*>( data ), mimeType,
															FileDescriptor( fd ) );
			},
			[]( void* data, wl_proxy* ) {
				static_cast<Source*>( data )->monitor.cancelled( *static_cast<Source*>( data ) );
			},
		};
		auto& source = mSources.emplace_back( *this, std::move( content ).value() );
		source.proxy = mApi.proxy_marshal_flags(
			mManager, DataControlProtocol::Manager::CreateDataSource, &mProtocol->source,
			mApi.proxy_get_version( mManager ), 0, nullptr );
		if ( !source.proxy ) {
			mSources.pop_back();
			operation.complete( Err( PublishError::NativeFailure ) );
			return;
		}
		listen( source.proxy, listener, &source );
		auto identifier = std::string( PublicationPrefix ) + std::to_string( mIdentity ) + '-' +
						  std::to_string( ++mPublicationCount );
		const auto offer = [&]( const char* format ) {
			mApi.proxy_marshal_flags( source.proxy, DataControlProtocol::Source::Offer, nullptr,
									  mApi.proxy_get_version( source.proxy ), 0, format );
		};
		if ( const auto& text = source.content->text ) {
			// Wayland clients expect UTF-8 in text/plain too.
			for ( const char* format : { "text/plain;charset=utf-8", "text/plain", "UTF8_STRING" } )
				offer( format );
			if ( text->latin1 )
				offer( "STRING" );
		}
		for ( const auto& format : source.content->formats )
			offer( format.name.c_str() );
		offer( identifier.c_str() );
		mApi.proxy_marshal_flags( seat->device,
								  operation.selection == Selection::Primary
									  ? DataControlProtocol::Device::SetPrimarySelection
									  : DataControlProtocol::Device::SetSelection,
								  nullptr, mApi.proxy_get_version( seat->device ), 0,
								  source.proxy );
		mPublications[index].emplace( Publication{ std::move( operation ), std::move( identifier ),
												   &source, SteadyClock::now() + PublishTimeout } );
	}

	void updatePublications() {
		for ( auto& publication : mPublications ) {
			if ( !publication )
				continue;
			const bool replaced = !publication->source;
			if ( !publication->generation && !replaced &&
				 SteadyClock::now() < publication->deadline )
				continue;
			auto complete = std::move( publication->operation.complete );
			const auto generation = publication->generation;
			publication.reset();
			if ( generation && !replaced )
				complete( Ok( generation ) );
			else
				complete( Err( PublishError::NotAcquired ) );
		}
	}

	void cancelled( Source& source ) {
		for ( auto& publication : mPublications ) {
			if ( publication && publication->source == &source )
				publication->source = nullptr;
		}
		mSources.remove_if( [&source]( const Source& other ) { return &other == &source; } );
	}

	void send( const Source& source, std::string_view format, FileDescriptor pipe ) {
		if ( mTransfers.size() == MaxTransfers || !setNonBlocking( pipe.get() ) )
			return;
		const auto& content = *source.content;
		std::string_view bytes;
		if ( const auto offered =
				 std::ranges::find( content.formats, format, &ContentFormat::name );
			 offered != content.formats.end() )
			bytes = viewOf( offered->data );
		else if ( !content.text || format.starts_with( PublicationPrefix ) )
			return;
		else
			bytes = format == "STRING" ? content.text->asLatin1() : content.text->utf8;
		mTransfers.push_back(
			{ std::move( pipe ), source.content, bytes, SteadyClock::now() + TransferTimeout } );
	}

	/** @return Whether there is more to write. */
	static bool write( Transfer& transfer ) {
		for ( ;; ) {
			auto& remaining = transfer.remaining;
			if ( remaining.empty() )
				return false;
			const auto size = ::write( transfer.pipe.get(), remaining.data(), remaining.size() );
			if ( size < 0 ) {
				if ( errno == EINTR )
					continue;
				return errno == EAGAIN || errno == EWOULDBLOCK;
			}
			remaining.remove_prefix( size );
			transfer.deadline = SteadyClock::now() + TransferTimeout;
		}
	}

	int waitTimeout() const {
		auto deadline = TimePoint::max();
		if ( mRead )
			deadline = mRead->operation.deadline;
		for ( const auto& publication : mPublications ) {
			if ( publication )
				deadline = std::min( deadline, publication->deadline );
		}
		for ( const auto& transfer : mTransfers )
			deadline = std::min( deadline, transfer.deadline );
		if ( deadline == TimePoint::max() )
			return -1;
		const auto remaining =
			std::chrono::ceil<std::chrono::milliseconds>( deadline - SteadyClock::now() ).count();
		return static_cast<int>(
			std::clamp<std::chrono::milliseconds::rep>( remaining, 0, INT_MAX ) );
	}

	/** Waits for something to do and does it.
	 * @return False if the connection failed. */
	bool wait() {
		auto* display = mDisplay.get();
		while ( mApi.display_prepare_read( display ) != 0 ) {
			if ( mApi.display_dispatch_pending( display ) < 0 )
				return false;
			// The events may have finished an operation, or stopped the observation.
			mHandled = true;
		}
		short events = POLLIN;
		if ( mApi.display_flush( display ) < 0 ) {
			// After a broken pipe, the events that explain it can still be read.
			if ( errno == EAGAIN )
				events |= POLLOUT;
		}

		mDescriptors.clear();
		mDescriptors.push_back( { mWorker.wakeDescriptor(), POLLIN, 0 } );
		mDescriptors.push_back( { mApi.display_get_fd( display ), events, 0 } );
		mDescriptors.push_back( { mRead ? mRead->pipe.get() : -1, POLLIN, 0 } );
		for ( const auto& transfer : mTransfers )
			mDescriptors.push_back( { transfer.pipe.get(), POLLOUT, 0 } );
		const int timeout = std::exchange( mHandled, false ) ? 0 : waitTimeout();
		if ( ::poll( mDescriptors.data(), mDescriptors.size(), timeout ) < 0 ) {
			const int error = errno;
			mApi.display_cancel_read( display );
			if ( error == EINTR )
				return true;
			mStatus = { ObserverState::NativeFailure, error };
			return true;
		}

		if ( mDescriptors[1].revents & ~POLLOUT ) {
			if ( mApi.display_read_events( display ) < 0 )
				return false;
		} else {
			mApi.display_cancel_read( display );
		}
		if ( mDescriptors[0].revents )
			mWorker.clearWake();
		if ( mDescriptors[2].revents )
			receive();
		const auto now = SteadyClock::now();
		size_t index = 3;
		for ( auto transfer = mTransfers.begin(); transfer != mTransfers.end(); ++index ) {
			const bool active =
				mDescriptors[index].revents ? write( *transfer ) : now < transfer->deadline;
			transfer = active ? std::next( transfer ) : mTransfers.erase( transfer );
		}
		return mApi.display_dispatch_pending( display ) >= 0;
	}

	ObserverStatus failure() const {
		const int error = mDisplay ? mApi.display_get_error( mDisplay.get() ) : 0;
		return { error == EPIPE || error == ECONNRESET ? ObserverState::Disconnected
													   : ObserverState::NativeFailure,
				 error };
	}

	struct Global {
		Uint32 name{ 0 };
		Uint32 version{ 0 }; // Zero if the compositor does not have it.
	};

	WaylandClipboardObserver& mWorker;
	const WaylandClientApi& mApi;
	const Observer::ChangeCallback& mOnChange;
	const Observer::StatusCallback& mOnStatus;
	const DataControlProtocol mExt;
	const DataControlProtocol mWlr;
	const DataControlProtocol* mProtocol{ nullptr };
	std::unique_ptr<wl_display, decltype( WaylandClientApi::display_disconnect )> mDisplay;
	wl_proxy* mRegistry{ nullptr };
	wl_proxy* mSetup{ nullptr };
	wl_proxy* mManager{ nullptr };
	Global mExtGlobal;
	Global mWlrGlobal;
	std::list<Seat> mSeats;
	std::list<Source> mSources;
	std::list<Transfer> mTransfers;
	std::array<TrackedSelection, 2> mSelections;			 // By Selection.
	std::array<std::optional<Publication>, 2> mPublications; // By Selection.
	std::optional<Read> mRead;
	std::vector<pollfd> mDescriptors;
	std::optional<ObserverStatus> mStatus; // Set to end the observation.
	Uint64 mPublicationCount{ 0 };
	Uint32 mIdentity{ std::random_device{}() };
	bool mReady{ false };
	bool mPrimary{ false };
	bool mManagerRequested{ false };
	bool mHandled{ false };
};

WaylandClipboardObserver::WaylandClipboardObserver() {
	// Read here because the environment is not safe to use from the worker.
	const char* display = std::getenv( "WAYLAND_DISPLAY" );
	mSocketPath = display && *display ? display : "wayland-0";
	if ( mSocketPath.front() != '/' ) {
		const char* directory = std::getenv( "XDG_RUNTIME_DIR" );
		mSocketPath = directory && *directory ? std::string( directory ) + '/' + mSocketPath : "";
	}
}

WaylandClipboardObserver::~WaylandClipboardObserver() {
	stop();
}

ObserverStatus WaylandClipboardObserver::run( const Observer::ChangeCallback& onChange,
											  const Observer::StatusCallback& onStatus ) {
	// Clients can close the pipe of a transfer at any time.
	sigset_t signals;
	sigemptyset( &signals );
	sigaddset( &signals, SIGPIPE );
	pthread_sigmask( SIG_BLOCK, &signals, nullptr );

	const auto* api = WaylandClientApi::load();
	if ( !api || mSocketPath.empty() )
		return { ObserverState::DisplayUnavailable };
	FileDescriptor connection;
	if ( const int error = connectTo( mSocketPath, connection ) )
		return { ObserverState::DisplayUnavailable, error };
	Monitor monitor( *this, *api, onChange, onStatus );
	const auto status = monitor.run( std::move( connection ) );
	monitor.finish();
	return status;
}

} // namespace EE::System::Clipboard::Private

#endif
