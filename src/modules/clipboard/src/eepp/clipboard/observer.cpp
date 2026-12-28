#include <eepp/clipboard/observer.hpp>

#ifdef EE_CLIPBOARD_X11
#include <eepp/clipboard/platform/x11/x11clipboardobserver.hpp>
#endif
#ifdef EE_CLIPBOARD_WAYLAND
#include <eepp/clipboard/platform/wayland/waylandclipboardobserver.hpp>
#endif
#if EE_PLATFORM == EE_PLATFORM_WIN
#include <eepp/clipboard/platform/windows/windowsclipboardobserver.hpp>
#elif EE_PLATFORM == EE_PLATFORM_MACOS
#include <eepp/clipboard/platform/macos/cocoaclipboardobserver.hpp>
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
#include <eepp/clipboard/platform/haiku/haikuclipboardobserver.hpp>
#endif
#if defined( EE_CLIPBOARD_X11 ) || defined( EE_CLIPBOARD_WAYLAND ) ||     \
	EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_HAIKU
#define EE_CLIPBOARD_BACKEND
#endif

#include <eepp/clipboard/platform/clipboardworker.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <optional>
#include <string_view>

namespace EE::System::Clipboard {

std::string_view Offer::preferredTextFormat() const {
	constexpr std::string_view preferences[]{ "UTF8_STRING", "text/plain;charset=utf-8",
											  "text/plain", "STRING" };
	for ( const auto format : preferences ) {
		if ( std::find( formats.begin(), formats.end(), format ) != formats.end() )
			return format;
	}
	return {};
}

struct Observer::Impl {
	struct Dispatch : std::enable_shared_from_this<Dispatch> {
		static constexpr size_t Capacity = 64;

		Dispatch( Executor& executor, ChangeCallback onChange, StatusCallback onStatus ) :
			executor( executor ),
			onChange( std::move( onChange ) ),
			onStatus( std::move( onStatus ) ) {}

		void status( ObserverStatus status ) {
			executor.execute( [weak = weak_from_this(), status] {
				if ( const auto self = weak.lock(); self && self->active ) {
					self->ready = status.state == ObserverState::Ready;
					if ( self->onStatus )
						self->onStatus( status );
				}
			} );
		}

		void change( const SelectionChange& change ) {
			generations[static_cast<size_t>( change.selection )].store( change.generation );
			if ( !onChange )
				return;
			{
				std::lock_guard lock( mutex );
				if ( count == pending.size() ) {
					// Even if one selection floods the queue, keep the latest state of both.
					latest[static_cast<size_t>( change.selection )] = change;
				} else {
					pending[count++] = change;
				}
				if ( scheduled )
					return;
				scheduled = true;
			}
			executor.execute( [weak = weak_from_this()] {
				if ( const auto self = weak.lock(); self && self->active )
					self->drain();
			} );
		}

		void drain() {
			std::array<SelectionChange, Capacity> batch;
			std::array<std::optional<SelectionChange>, 2> overflow;
			size_t size;
			{
				std::lock_guard lock( mutex );
				size = count;
				std::copy_n( pending.begin(), size, batch.begin() );
				overflow.swap( latest );
				count = 0;
				scheduled = false;
			}
			for ( size_t i = 0; i < size && active; ++i )
				onChange( batch[i] );
			for ( const auto& change : overflow ) {
				if ( change && active )
					onChange( *change );
			}
		}

		Executor& executor;
		ChangeCallback onChange;
		StatusCallback onStatus;
		std::mutex mutex;
		std::array<SelectionChange, Capacity> pending;
		std::array<std::optional<SelectionChange>, 2> latest;
		std::array<std::atomic<Uint64>, 2> generations{};
		size_t count{ 0 };
		bool scheduled{ false };
		bool active{ true }; // Application thread only.
		bool ready{ false };
		bool reading{ false };
		std::array<bool, 2> publishing{}; // Indexed by Selection.
	};

	Impl( Executor& executor, ChangeCallback onChange, StatusCallback onStatus ) :
		dispatch(
			std::make_shared<Dispatch>( executor, std::move( onChange ), std::move( onStatus ) ) ) {
#ifdef EE_CLIPBOARD_BACKEND
		if ( !( backend = createBackend() ) ) {
			dispatch->status( { ObserverState::Unsupported } );
			return;
		}
		backend->start(
			[state = dispatch.get()]( const SelectionChange& change ) { state->change( change ); },
			[state = dispatch.get()]( const ObserverStatus& status ) { state->status( status ); } );
#else
		dispatch->status( { ObserverState::Unsupported } );
#endif
	}

#ifdef EE_CLIPBOARD_BACKEND
#if EE_PLATFORM == EE_PLATFORM_WIN
	static std::unique_ptr<Private::ClipboardWorker> createBackend() {
		return std::make_unique<Private::WindowsClipboardObserver>();
	}
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	static std::unique_ptr<Private::ClipboardWorker> createBackend() {
		return std::make_unique<Private::CocoaClipboardObserver>();
	}
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	static std::unique_ptr<Private::ClipboardWorker> createBackend() {
		return std::make_unique<Private::HaikuClipboardObserver>();
	}
#else
	static bool isWaylandSession() {
		const auto isSet = []( const char* variable ) {
			const char* value = std::getenv( variable );
			return value && *value;
		};
		const char* sessionType = std::getenv( "XDG_SESSION_TYPE" );
		const std::string_view session = sessionType ? sessionType : "";
		return session == "wayland" ||
			   ( session != "x11" && ( isSet( "WAYLAND_DISPLAY" ) || isSet( "WAYLAND_SOCKET" ) ) );
	}

	/** @return Null if the backend of the session was left out of the build. */
	static std::unique_ptr<Private::ClipboardWorker> createBackend() {
		if ( isWaylandSession() ) {
#ifdef EE_CLIPBOARD_WAYLAND
			return std::make_unique<Private::WaylandClipboardObserver>();
#endif
		} else {
#ifdef EE_CLIPBOARD_X11
			return std::make_unique<Private::X11ClipboardObserver>();
#endif
		}
		return {};
	}
#endif
#endif

	~Impl() { stop(); }

	static bool isValid( Selection selection ) {
		return selection == Selection::Clipboard || selection == Selection::Primary;
	}

	using ReadResult = Private::ClipboardRead::Result;
	using TimePoint = std::chrono::steady_clock::time_point;

	/** @return The deadline of an accepted read. */
	Result<TimePoint, ReadError> checkRead( Selection selection, Uint64 generation,
											const ReadOptions& options,
											const CancellationToken& cancel ) const {
		if ( cancel.isCancellationRequested() || !dispatch )
			return Err( ReadError::Cancelled );
		if ( !dispatch->ready )
			return Err( ReadError::Unavailable );
		if ( dispatch->reading )
			return Err( ReadError::Busy );
		const auto now = std::chrono::steady_clock::now();
		const auto remaining = TimePoint::max() - now;
		if ( !isValid( selection ) || generation == 0 || options.timeout.count() <= 0 ||
			 options.maxBytes > static_cast<size_t>( std::numeric_limits<int>::max() - 3 ) ||
			 options.timeout > std::chrono::duration_cast<std::chrono::milliseconds>( remaining ) )
			return Err( ReadError::InvalidRequest );
		return Ok( now + options.timeout );
	}

	/** Reads one format, or the offer without one. The callback gets the result on the application
	 * thread. No other read is accepted until it returns, and it can start the next one. */
	template <typename Callback>
	void startRead( Selection selection, Uint64 generation, std::string format, size_t maxBytes,
					TimePoint deadline, CancellationToken cancel, Callback callback ) {
		dispatch->reading = true;
#ifdef EE_CLIPBOARD_BACKEND
		auto shared = std::make_shared<Callback>( std::move( callback ) );
		auto complete = [state = dispatch.get(), shared, selection, generation,
						 cancel]( ReadResult result ) mutable {
			state->executor.execute( [weak = state->weak_from_this(), shared = std::move( shared ),
									  selection, generation, cancel = std::move( cancel ),
									  result = std::move( result )]() mutable {
				const auto current = weak.lock();
				if ( current )
					current->reading = false;
				if ( !current || !current->active || cancel.isCancellationRequested() )
					result = Err( ReadError::Cancelled );
				else if ( result && current->generations[static_cast<size_t>( selection )].load() !=
										generation )
					result = Err( ReadError::Stale );
				( *shared )( std::move( result ) );
			} );
		};
		if ( backend->submit( { deadline, std::move( format ), std::move( cancel ),
								std::move( complete ), generation, maxBytes, selection } ) )
			return;
		dispatch->reading = false;
		( *shared )( Err( ReadError::Unavailable ) );
#else
		dispatch->reading = false;
		callback( Err( ReadError::Unavailable ) );
#endif
	}

	template <typename T>
	Task<Result<T, ReadError>> read( Selection selection, Uint64 generation,
									 std::string_view format, ReadOptions options,
									 CancellationToken cancel ) {
		using ReadTask = Task<Result<T, ReadError>>;
		const auto deadline = checkRead( selection, generation, options, cancel );
		if ( !deadline )
			return ReadTask::ready( Err( deadline.error() ) );
		TaskResolver<Result<T, ReadError>> resolve;
		auto task = ReadTask::create( resolve );
		startRead( selection, generation, std::string( format ), options.maxBytes, *deadline,
				   std::move( cancel ), [resolve]( ReadResult result ) mutable {
					   if ( result )
						   resolve( Ok( std::get<T>( std::move( result ).value() ) ) );
					   else
						   resolve( Err( result.error() ) );
				   } );
		return task;
	}

	struct CaptureOperation {
		TaskResolver<Result<Capture, ReadError>> resolve;
		Selection selection;
		Uint64 generation;
		std::vector<std::string> formats;
		size_t next{ 0 };
		size_t remainingBytes;
		TimePoint deadline;
		CancellationToken cancel;
		Capture capture{};
	};

	CaptureTask capture( const Offer& offer, std::vector<std::string> formats, ReadOptions options,
						 CancellationToken cancel ) {
		const auto deadline = checkRead( offer.selection, offer.generation, options, cancel );
		if ( !deadline )
			return CaptureTask::ready( Err( deadline.error() ) );
		TaskResolver<Result<Capture, ReadError>> resolve;
		auto task = CaptureTask::create( resolve );
		captureNext( std::make_shared<CaptureOperation>(
			CaptureOperation{ resolve, offer.selection, offer.generation, std::move( formats ), 0,
							  options.maxBytes, *deadline, std::move( cancel ) } ) );
		return task;
	}

	void captureNext( std::shared_ptr<CaptureOperation> operation ) {
		if ( operation->next == operation->formats.size() ) {
			operation->resolve( Ok( std::move( operation->capture ) ) );
			return;
		}
		auto& name = operation->formats[operation->next++];
		auto& state = *operation;
		// The read only completes with success or Stale while this object exists.
		startRead( state.selection, state.generation, name, state.remainingBytes, state.deadline,
				   state.cancel,
				   [this, operation = std::move( operation ), &name]( ReadResult result ) mutable {
					   if ( result ) {
						   auto data = std::get<ClipboardData>( std::move( result ).value() );
						   operation->remainingBytes -= data.size();
						   operation->capture.formats.push_back(
							   { std::move( name ), std::move( data ) } );
					   } else {
						   switch ( result.error() ) {
							   case ReadError::UnsupportedFormat:
							   case ReadError::InvalidData:
							   case ReadError::TooLarge:
							   case ReadError::Timeout:
							   case ReadError::NativeFailure:
								   operation->capture.skipped.push_back(
									   { std::move( name ), result.error() } );
								   break;
							   default:
								   operation->resolve( Err( result.error() ) );
								   return;
						   }
					   }
					   captureNext( std::move( operation ) );
				   } );
	}

	PublishTask publish( Selection selection, Content content ) {
		if ( !dispatch )
			return PublishTask::ready( Err( PublishError::Cancelled ) );
		if ( !dispatch->ready )
			return PublishTask::ready( Err( PublishError::Unavailable ) );
		if ( !isValid( selection ) )
			return PublishTask::ready( Err( PublishError::InvalidRequest ) );
		size_t size = content.text ? content.text->size() : 0;
		for ( const auto& format : content.formats )
			size += format.data.size();
		if ( size > MaxContentBytes )
			return PublishTask::ready( Err( PublishError::TooLarge ) );
		const auto index = static_cast<size_t>( selection );
		if ( dispatch->publishing[index] )
			return PublishTask::ready( Err( PublishError::Busy ) );
#ifdef EE_CLIPBOARD_BACKEND
		TaskResolver<Result<Uint64, PublishError>> resolve;
		auto task = PublishTask::create( resolve );
		auto complete = [state = dispatch.get(), resolve,
						 index]( Private::ClipboardPublication::Result result ) mutable {
			state->executor.execute(
				[weak = state->weak_from_this(), resolve = std::move( resolve ), index, result] {
					const auto current = weak.lock();
					if ( current )
						current->publishing[index] = false;
					if ( !current || !current->active )
						resolve( Err( PublishError::Cancelled ) );
					else
						resolve( result );
				} );
		};
		dispatch->publishing[index] = true;
		if ( !backend->submit( { std::move( content ), std::move( complete ), selection } ) ) {
			dispatch->publishing[index] = false;
			resolve( Err( PublishError::Unavailable ) );
		}
		return task;
#else
		return PublishTask::ready( Err( PublishError::Unavailable ) );
#endif
	}

	void setManager( bool enabled ) {
#ifdef EE_CLIPBOARD_BACKEND
		if ( dispatch && backend )
			backend->setManager( enabled );
#else
		(void)enabled;
#endif
	}

	void stop() {
		if ( !dispatch )
			return;
		dispatch->active = false;
#ifdef EE_CLIPBOARD_BACKEND
		if ( backend )
			backend->stop();
#endif
		dispatch.reset();
	}

	std::shared_ptr<Dispatch> dispatch;
#ifdef EE_CLIPBOARD_BACKEND
	std::unique_ptr<Private::ClipboardWorker> backend;
#endif
};

Observer::Observer( Executor& executor, ChangeCallback onChange, StatusCallback onStatus ) :
	mImpl( std::make_unique<Impl>( executor, std::move( onChange ), std::move( onStatus ) ) ) {}

Observer::~Observer() = default;

InspectTask Observer::inspect( Selection selection, Uint64 generation,
							   std::chrono::milliseconds timeout, CancellationToken cancel ) {
	return mImpl->read<Offer>( selection, generation, {}, { 0, timeout }, std::move( cancel ) );
}

static std::optional<ReadError> checkFormat( const Offer& offer, std::string_view format ) {
	if ( format.empty() || format.size() > 255 || format.find( '\0' ) != std::string_view::npos )
		return ReadError::InvalidRequest;
	if ( std::find( offer.formats.begin(), offer.formats.end(), format ) == offer.formats.end() )
		return ReadError::UnsupportedFormat;
	return {};
}

ReadTask Observer::read( const Offer& offer, std::string_view format, ReadOptions options,
						 CancellationToken cancel ) {
	if ( const auto error = checkFormat( offer, format ) )
		return ReadTask::ready( Err( *error ) );
	return mImpl->read<ClipboardData>( offer.selection, offer.generation, format, options,
									   std::move( cancel ) );
}

CaptureTask Observer::capture( const Offer& offer, std::vector<std::string> formats,
							   ReadOptions options, CancellationToken cancel ) {
	for ( const auto& format : formats ) {
		if ( const auto error = checkFormat( offer, format ) )
			return CaptureTask::ready( Err( *error ) );
	}
	return mImpl->capture( offer, std::move( formats ), options, std::move( cancel ) );
}

PublishTask Observer::publish( Selection selection, Content content ) {
	return mImpl->publish( selection, std::move( content ) );
}

PublishTask Observer::publishText( Selection selection, std::string utf8 ) {
	return publish( selection, { std::move( utf8 ), {} } );
}

void Observer::setManager( bool enabled ) {
	mImpl->setManager( enabled );
}

void Observer::stop() {
	mImpl->stop();
}

} // namespace EE::System::Clipboard
