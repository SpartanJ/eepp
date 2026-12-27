#include <eepp/clipboard/observer.hpp>

#ifdef EE_CLIPBOARD_X11
#include <eepp/clipboard/platform/x11/x11clipboardobserver.hpp>
#endif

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
#ifdef EE_CLIPBOARD_X11
		const char* sessionType = std::getenv( "XDG_SESSION_TYPE" );
		const char* waylandDisplay = std::getenv( "WAYLAND_DISPLAY" );
		const char* waylandSocket = std::getenv( "WAYLAND_SOCKET" );
		const std::string_view session = sessionType ? sessionType : "";
		if ( session == "wayland" ||
			 ( session != "x11" && ( ( waylandDisplay && *waylandDisplay ) ||
									 ( waylandSocket && *waylandSocket ) ) ) ) {
			dispatch->status( { ObserverState::WaylandUnsupported } );
			return;
		}
		backend.start(
			[state = dispatch.get()]( const SelectionChange& change ) { state->change( change ); },
			[state = dispatch.get()]( const ObserverStatus& status ) { state->status( status ); } );
#else
		dispatch->status( { ObserverState::Unsupported } );
#endif
	}

	~Impl() { stop(); }

	static bool isValid( Selection selection ) {
		return selection == Selection::Clipboard || selection == Selection::Primary;
	}

	template <typename T>
	Task<Result<T, ReadError>> read( Selection selection, Uint64 generation,
									 std::string_view format, ReadOptions options,
									 CancellationToken cancel ) {
		using ReadTask = Task<Result<T, ReadError>>;
		if ( cancel.isCancellationRequested() || !dispatch )
			return ReadTask::ready( Err( ReadError::Cancelled ) );
		if ( !dispatch->ready )
			return ReadTask::ready( Err( ReadError::Unavailable ) );
		if ( dispatch->reading )
			return ReadTask::ready( Err( ReadError::Busy ) );
		if ( !isValid( selection ) || generation == 0 || options.timeout.count() <= 0 ||
			 options.maxBytes > static_cast<size_t>( std::numeric_limits<int>::max() - 3 ) )
			return ReadTask::ready( Err( ReadError::InvalidRequest ) );
#ifdef EE_CLIPBOARD_X11
		const auto now = std::chrono::steady_clock::now();
		const auto remaining = std::chrono::steady_clock::time_point::max() - now;
		if ( options.timeout > std::chrono::duration_cast<std::chrono::milliseconds>( remaining ) )
			return ReadTask::ready( Err( ReadError::InvalidRequest ) );

		TaskResolver<Result<T, ReadError>> resolve;
		auto task = ReadTask::create( resolve );
		auto complete = [state = dispatch.get(), resolve, selection, generation,
						 cancel]( Private::X11ClipboardRead::Result result ) mutable {
			state->executor.execute(
				[weak = state->weak_from_this(), resolve = std::move( resolve ), selection,
				 generation, cancel = std::move( cancel ), result = std::move( result )]() mutable {
					const auto current = weak.lock();
					if ( current )
						current->reading = false;
					if ( !current || !current->active || cancel.isCancellationRequested() )
						resolve( Err( ReadError::Cancelled ) );
					else if ( !result )
						resolve( Err( result.error() ) );
					else if ( current->generations[static_cast<size_t>( selection )].load() !=
							  generation )
						resolve( Err( ReadError::Stale ) );
					else
						resolve( Ok( std::get<T>( std::move( result ).value() ) ) );
				} );
		};
		dispatch->reading = true;
		if ( !backend.submit( { now + options.timeout, std::string( format ), std::move( cancel ),
								std::move( complete ), generation, options.maxBytes,
								selection } ) ) {
			dispatch->reading = false;
			resolve( Err( ReadError::Unavailable ) );
		}
		return task;
#else
		(void)format;
		return ReadTask::ready( Err( ReadError::Unavailable ) );
#endif
	}

	PublishTask publish( Selection selection, std::string text ) {
		if ( !dispatch )
			return PublishTask::ready( Err( PublishError::Cancelled ) );
		if ( !dispatch->ready )
			return PublishTask::ready( Err( PublishError::Unavailable ) );
		if ( !isValid( selection ) )
			return PublishTask::ready( Err( PublishError::InvalidRequest ) );
		if ( text.size() > MaxTextBytes )
			return PublishTask::ready( Err( PublishError::TooLarge ) );
		const auto index = static_cast<size_t>( selection );
		if ( dispatch->publishing[index] )
			return PublishTask::ready( Err( PublishError::Busy ) );
#ifdef EE_CLIPBOARD_X11
		TaskResolver<Result<Uint64, PublishError>> resolve;
		auto task = PublishTask::create( resolve );
		auto complete = [state = dispatch.get(), resolve,
						 index]( Private::X11ClipboardPublication::Result result ) mutable {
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
		if ( !backend.submit( { std::move( text ), std::move( complete ), selection } ) ) {
			dispatch->publishing[index] = false;
			resolve( Err( PublishError::Unavailable ) );
		}
		return task;
#else
		return PublishTask::ready( Err( PublishError::Unavailable ) );
#endif
	}

	void stop() {
		if ( !dispatch )
			return;
		dispatch->active = false;
#ifdef EE_CLIPBOARD_X11
		backend.stop();
#endif
		dispatch.reset();
	}

	std::shared_ptr<Dispatch> dispatch;
#ifdef EE_CLIPBOARD_X11
	Private::X11ClipboardObserver backend;
#endif
};

Observer::Observer( Executor& executor, ChangeCallback onChange, StatusCallback onStatus ) :
	mImpl( std::make_unique<Impl>( executor, std::move( onChange ), std::move( onStatus ) ) ) {}

Observer::~Observer() = default;

InspectTask Observer::inspect( Selection selection, Uint64 generation,
							   std::chrono::milliseconds timeout, CancellationToken cancel ) {
	return mImpl->read<Offer>( selection, generation, {}, { 0, timeout }, std::move( cancel ) );
}

ReadTask Observer::read( const Offer& offer, std::string_view format, ReadOptions options,
						 CancellationToken cancel ) {
	if ( format.empty() || format.size() > 255 || format.find( '\0' ) != std::string_view::npos )
		return ReadTask::ready( Err( ReadError::InvalidRequest ) );
	if ( std::find( offer.formats.begin(), offer.formats.end(), format ) == offer.formats.end() )
		return ReadTask::ready( Err( ReadError::UnsupportedFormat ) );
	return mImpl->read<ClipboardData>( offer.selection, offer.generation, format, options,
									   std::move( cancel ) );
}

PublishTask Observer::publishText( Selection selection, std::string utf8 ) {
	return mImpl->publish( selection, std::move( utf8 ) );
}

void Observer::stop() {
	mImpl->stop();
}

} // namespace EE::System::Clipboard
