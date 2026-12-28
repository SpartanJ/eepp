#include "payloads.hpp"

#include <eepp/clipboard.hpp>
#include <eepp/scene/mainthreadexecutor.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/system/xcb/xcbapi.hpp>
#include <eepp/systray/trayloop.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/window/input.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <mutex>
#include <optional>
#include <poll.h>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

using namespace EE;
using namespace EE::System::Clipboard;
using EE::System::SystemTray::TrayLoop;

namespace {

constexpr int BurstSize = 32;

void expect( bool condition, const char* message ) {
	if ( !condition )
		throw std::runtime_error( message );
}

const EE::System::Xcb::XcbApi& xcb() {
	const auto* api = EE::System::Xcb::XcbApi::load();
	expect( api != nullptr, "Could not load XCB" );
	return *api;
}

class Publisher {
  public:
	Publisher() {
		expect( !xcb().connection_has_error( mConnection.get() ), "Could not connect publisher" );
		const auto* root = xcb().setup_roots_iterator( xcb().get_setup( mConnection.get() ) ).data;
		mWindow = xcb().generate_id( mConnection.get() );
		const auto create = xcb().create_window_checked(
			mConnection.get(), XCB_COPY_FROM_PARENT, mWindow, root->root, 0, 0, 1, 1, 0,
			XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, 0, nullptr );
		const std::unique_ptr<xcb_generic_error_t, decltype( &std::free )> error(
			xcb().request_check( mConnection.get(), create ), &std::free );
		expect( !error, "Could not create publisher window" );
		constexpr char name[] = "CLIPBOARD";
		const auto atom = xcb().intern_atom( mConnection.get(), false, sizeof( name ) - 1, name );
		const std::unique_ptr<xcb_intern_atom_reply_t, decltype( &std::free )> reply(
			xcb().intern_atom_reply( mConnection.get(), atom, nullptr ), &std::free );
		expect( reply != nullptr, "Could not find CLIPBOARD atom" );
		mClipboard = reply->atom;
	}

	void claim( Selection selection, int count = 1 ) {
		for ( int i = 0; i < count; ++i )
			xcb().set_selection_owner( mConnection.get(), mWindow, atom( selection ),
									   XCB_CURRENT_TIME );
		expect( owns( selection ), "Publisher failed to acquire the selection" );
	}

	void claimUnverified( Selection selection ) {
		xcb().set_selection_owner( mConnection.get(), mWindow, atom( selection ),
								   XCB_CURRENT_TIME );
		owner( selection );
	}

	void clear( Selection selection ) {
		xcb().set_selection_owner( mConnection.get(), XCB_NONE, atom( selection ),
								   XCB_CURRENT_TIME );
		expect( owner( selection ) == XCB_NONE, "Publisher failed to clear the selection" );
	}

	void destroyWindow() {
		xcb().destroy_window( mConnection.get(), mWindow );
		expect( owner( Selection::Primary ) == XCB_NONE, "PRIMARY owner window still exists" );
	}

	bool owns( Selection selection ) const { return owner( selection ) == mWindow; }

  private:
	xcb_atom_t atom( Selection selection ) const {
		return selection == Selection::Primary ? static_cast<xcb_atom_t>( XCB_ATOM_PRIMARY )
											   : mClipboard;
	}

	xcb_window_t owner( Selection selection ) const {
		const auto request = xcb().get_selection_owner( mConnection.get(), atom( selection ) );
		const std::unique_ptr<xcb_get_selection_owner_reply_t, decltype( &std::free )> reply(
			xcb().get_selection_owner_reply( mConnection.get(), request, nullptr ), &std::free );
		expect( reply != nullptr, "Could not query test selection owner" );
		return reply->owner;
	}

	std::unique_ptr<xcb_connection_t, decltype( &xcb_disconnect )> mConnection{
		xcb().connect( nullptr, nullptr ), xcb().disconnect };
	xcb_window_t mWindow;
	xcb_atom_t mClipboard;
};

class ObservationTest {
  public:
	void run() {
		mPublisher.claim( Selection::Primary );
		mObserver = std::make_unique<Observer>(
			mLoop, [this]( const SelectionChange& change ) { handle( change ); },
			[this]( const ObserverStatus& status ) {
				expect( std::this_thread::get_id() == mThread, "Status ran off the app thread" );
				expect( status.state == ObserverState::Ready && !mReady,
						"Observer failed to start" );
				mReady = true;
			} );
		mLoop.run();
		expect( mClipboardGeneration == BurstSize + 4 && mPrimaryGeneration == 2,
				"Unexpected count of selection changes" );
		std::puts(
			"windowless observation passed with 32 rapid changes, clear, destroy and disconnect" );
	}

  private:
	void handle( const SelectionChange& change ) {
		expect( std::this_thread::get_id() == mThread && mReady,
				"Change ran off the app thread or before Ready" );
		auto& generation =
			change.selection == Selection::Clipboard ? mClipboardGeneration : mPrimaryGeneration;
		expect( change.generation == ++generation, "Selection generation skipped or repeated" );

		if ( change.selection == Selection::Primary ) {
			if ( generation == 1 ) {
				expect( change.hasOwner && change.reason == ChangeReason::Initial,
						"Initial PRIMARY owner was not found" );
				mPublisher.claim( Selection::Clipboard, BurstSize );
			} else {
				expect( generation == 2 && !change.hasOwner &&
							change.reason == ChangeReason::OwnerWindowDestroyed,
						"Missed PRIMARY owner destruction" );
				mClosingPublisher = std::make_unique<Publisher>();
				mClosingPublisher->claim( Selection::Clipboard );
			}
		} else if ( generation == 1 ) {
			expect( !change.hasOwner && change.reason == ChangeReason::Initial,
					"CLIPBOARD was not initially empty" );
		} else if ( generation <= BurstSize + 1 ) {
			expect( change.hasOwner && change.reason == ChangeReason::OwnerSet,
					"Missed a CLIPBOARD write" );
			if ( generation == BurstSize + 1 ) {
				expect( mPublisher.owns( Selection::Clipboard ),
						"Observer displaced CLIPBOARD owner" );
				mPublisher.clear( Selection::Clipboard );
			}
		} else if ( generation == BurstSize + 2 ) {
			expect( !change.hasOwner && change.reason == ChangeReason::Cleared &&
						mPublisher.owns( Selection::Primary ),
					"CLIPBOARD clear affected PRIMARY" );
			mPublisher.destroyWindow();
		} else if ( generation == BurstSize + 3 ) {
			expect( change.hasOwner && change.reason == ChangeReason::OwnerSet,
					"Missed replacement owner" );
			mClosingPublisher.reset();
		} else {
			expect( generation == BurstSize + 4 && !change.hasOwner &&
						change.reason == ChangeReason::OwnerDisconnected,
					"Missed owner client disconnect" );
			mObserver->stop();
			mLoop.quit();
		}
	}

	TrayLoop mLoop;
	Publisher mPublisher;
	std::unique_ptr<Publisher> mClosingPublisher;
	std::unique_ptr<Observer> mObserver;
	const std::thread::id mThread{ std::this_thread::get_id() };
	Uint64 mClipboardGeneration{ 0 };
	Uint64 mPrimaryGeneration{ 0 };
	bool mReady{ false };
};

class QueuedExecutor : public Executor {
  public:
	void execute( Function function ) override {
		{
			std::lock_guard lock( mMutex );
			mQueue.emplace_back( std::move( function ) );
		}
		mChanged.notify_one();
	}

	void waitForWork( size_t count ) {
		std::unique_lock lock( mMutex );
		expect( mChanged.wait_for( lock, std::chrono::seconds( 5 ),
								   [&] { return mQueue.size() >= count; } ),
				"Observer did not queue its initial callbacks" );
	}

	void drain() {
		std::vector<Function> work;
		{
			std::lock_guard lock( mMutex );
			work.swap( mQueue );
		}
		for ( auto& function : work )
			function();
	}

  private:
	std::mutex mMutex;
	std::condition_variable mChanged;
	std::vector<Function> mQueue;
};

void testStoppedCallbacks() {
	QueuedExecutor executor;
	bool called = false;
	Observer observer(
		executor, [&]( const SelectionChange& ) { called = true; },
		[&]( const ObserverStatus& ) { called = true; } );
	executor.waitForWork( 2 );
	observer.stop();
	executor.drain();
	expect( !called, "Observer called a queued callback after stop" );
	std::puts( "stop suppressed queued callbacks" );
}

class ExecutorTest {
  protected:
	void pump() {
		mExecutor.waitForWork( 1 );
		mExecutor.drain();
	}

	template <typename T> T await( Task<T> task ) {
		while ( task.isPending() )
			pump();
		expect( task.isReady(), "Clipboard task was abandoned" );
		return std::move( task ).takeValue();
	}

	template <typename T, typename E>
	static void checkError( const Result<T, E>& result, E error ) {
		if ( result )
			throw std::runtime_error( "Operation unexpectedly succeeded" );
		if ( result.error() != error ) {
			throw std::runtime_error(
				"Operation returned error " + std::to_string( static_cast<int>( result.error() ) ) +
				" instead of " + std::to_string( static_cast<int>( error ) ) );
		}
	}

	QueuedExecutor mExecutor;
};

class ReadTest : ExecutorTest {
  public:
	explicit ReadTest( std::string_view mode ) :
		mMode( mode ),
		mSelection( mode == "primary-text" ? Selection::Primary : Selection::Clipboard ),
		mObserver(
			mExecutor,
			[this]( const SelectionChange& change ) {
				if ( change.selection == mSelection )
					mGeneration = change.generation;
			},
			[]( const ObserverStatus& status ) {
				expect( status.state == ObserverState::Ready, "Read test observer failed" );
			} ) {}

	void run() {
		while ( !mGeneration )
			pump();
		auto inspected = await( mObserver.inspect( mSelection, mGeneration ) );
		if ( mMode == "targets-many" ) {
			checkError( inspected, ReadError::TooLarge );
		} else if ( mMode == "unowned" ) {
			checkError( inspected, ReadError::NoSelection );
		} else {
			expect( inspected.hasValue(), "Could not inspect the synthetic clipboard offer" );
			const auto& offer = inspected.value();
			if ( mMode == "text" || mMode == "empty" || mMode == "primary-text" ||
				 mMode == "latin1" || mMode == "invalid" ) {
				testText( offer );
			} else {
				testLarge( offer );
			}
		}
		std::printf( "verified native read %.*s\n", static_cast<int>( mMode.size() ),
					 mMode.data() );
	}

  private:
	void testText( const Offer& offer ) {
		using namespace ClipboardProbe;
		const auto read = [&]( std::string_view format, size_t maxBytes = 1024 ) {
			return await(
				mObserver.read( offer, format, { maxBytes, std::chrono::seconds( 1 ) } ) );
		};
		const auto text = offer.preferredTextFormat();
		expect( text == ( mMode == "latin1" ? "STRING" : "UTF8_STRING" ),
				"Unexpected preferred text format" );
		auto hint = read( "x-kde-passwordManagerHint" );
		expect( hint && std::string_view( reinterpret_cast<const char*>( hint->data() ),
										  hint->size() ) == "secret",
				"Exclusion hint was not readable before text" );
		checkError( read( "DELETE" ), ReadError::UnsupportedFormat );
		checkError( read( "application/x-unknown-format" ), ReadError::UnsupportedFormat );
		if ( mMode == "invalid" ) {
			checkError( read( text ), ReadError::InvalidData );
			return;
		}
		if ( mMode == "empty" ) {
			const auto bytes = read( text, 0 );
			expect( bytes && bytes->empty(), "Empty text should be a successful zero-byte read" );
			return;
		}
		const std::string_view expected = mMode == "latin1"					 ? "caf\xe9"
										  : mSelection == Selection::Primary ? PrimaryText
																			 : Formats[0].bytes;
		checkError( read( text, expected.size() - 1 ), ReadError::TooLarge );
		const auto bytes = read( text, expected.size() );
		expect( bytes && std::string_view( reinterpret_cast<const char*>( bytes->data() ),
										   bytes->size() ) == expected,
				"Text bytes did not match" );
	}

	void testLarge( const Offer& offer ) {
		using namespace ClipboardProbe;
		using namespace std::chrono_literals;
		const auto read = [&]( size_t maxBytes ) {
			return await( mObserver.read( offer, LargeType, { maxBytes, 2s } ) );
		};
		if ( mMode == "incr" ) {
			const auto bytes = read( LargeSize );
			expect( bytes && bytes->size() == LargeSize &&
						std::all_of( bytes->begin(), bytes->end(),
									 []( Uint8 byte ) { return byte == LargeByte; } ),
					"INCR payload did not match" );
			checkError( read( LargeSize - 1 ), ReadError::TooLarge );
		} else if ( mMode == "incr-zero-hint" ) {
			checkError( read( 64 * 1024 + 1 ), ReadError::TooLarge );
		} else if ( mMode == "incr-stall" ) {
			checkError( await( mObserver.read( offer, LargeType, { LargeSize, 250ms } ) ),
						ReadError::Timeout );
		} else if ( mMode == "reacquire" ) {
			checkError( read( LargeSize ), ReadError::Stale );
			checkError( read( LargeSize ), ReadError::Stale );
		} else if ( mMode == "stall" ) {
			checkError( await( mObserver.read( offer, LargeType, { LargeSize, 100ms } ) ),
						ReadError::Timeout );
			CancellationSource cancellation;
			auto pending =
				mObserver.read( offer, LargeType, { LargeSize, 5s }, cancellation.token() );
			checkError( read( LargeSize ), ReadError::Busy );
			auto cancel = std::async( std::launch::async, [&] {
				std::this_thread::sleep_for( 100ms );
				cancellation.cancel();
			} );
			checkError( await( std::move( pending ) ), ReadError::Cancelled );
			cancel.get();
			expect( await( mObserver.inspect( mSelection, mGeneration ) ).hasValue(),
					"Read cancellation prevented a new inspection" );
			auto stopped = mObserver.read( offer, LargeType, { LargeSize, 5s } );
			mObserver.stop();
			checkError( await( std::move( stopped ) ), ReadError::Cancelled );
		} else {
			throw std::runtime_error( "Unknown read fixture" );
		}
	}

	std::string_view mMode;
	Selection mSelection;
	Uint64 mGeneration{ 0 };
	Observer mObserver;
};

/** Independent client that requests selections through its own connection. */
class Requestor {
  public:
	struct Reply {
		xcb_atom_t type;
		Uint8 format;
		std::string bytes;

		std::vector<Uint32> values() const {
			std::vector<Uint32> result( bytes.size() / sizeof( Uint32 ) );
			std::memcpy( result.data(), bytes.data(), result.size() * sizeof( Uint32 ) );
			return result;
		}
	};

	Requestor() {
		expect( !xcb().connection_has_error( mConnection.get() ), "Could not connect requestor" );
		mWindow = createWindow();
		clipboard = atom( "CLIPBOARD" );
		property = atom( "REQUESTOR_REPLY" );
	}

	xcb_atom_t atom( std::string_view name ) {
		const auto cookie = xcb().intern_atom( mConnection.get(), false, name.size(), name.data() );
		const std::unique_ptr<xcb_intern_atom_reply_t, decltype( &std::free )> reply(
			xcb().intern_atom_reply( mConnection.get(), cookie, nullptr ), &std::free );
		expect( reply != nullptr, "Could not intern a requestor atom" );
		return reply->atom;
	}

	xcb_window_t owner( Selection selection ) {
		const auto cookie = xcb().get_selection_owner( mConnection.get(), atom( selection ) );
		const std::unique_ptr<xcb_get_selection_owner_reply_t, decltype( &std::free )> reply(
			xcb().get_selection_owner_reply( mConnection.get(), cookie, nullptr ), &std::free );
		expect( reply != nullptr, "Could not query the selection owner" );
		return reply->owner;
	}

	/** @return False if the owner refused. The reply stays in the property. */
	bool request( Selection selection, xcb_atom_t target, xcb_atom_t output,
				  xcb_timestamp_t time = XCB_CURRENT_TIME ) {
		xcb().convert_selection( mConnection.get(), mWindow, atom( selection ), target, output,
								 time );
		xcb().flush( mConnection.get() );
		for ( ;; ) {
			std::unique_ptr<xcb_generic_event_t, decltype( &std::free )> event(
				xcb().poll_for_event( mConnection.get() ), &std::free );
			if ( !event ) {
				pollfd descriptor{ xcb().get_file_descriptor( mConnection.get() ), POLLIN, 0 };
				expect( poll( &descriptor, 1, 3000 ) > 0, "The owner did not reply" );
				continue;
			}
			if ( ( event->response_type & 0x7f ) != XCB_SELECTION_NOTIFY )
				continue;
			xcb_selection_notify_event_t notify;
			std::memcpy( &notify, event.get(), sizeof( notify ) );
			expect( notify.requestor == mWindow && notify.selection == atom( selection ) &&
						notify.target == target && notify.time == time,
					"SelectionNotify does not match its request" );
			if ( notify.property == XCB_NONE )
				return false;
			expect( notify.property == ( output == XCB_NONE ? target : output ),
					"SelectionNotify names another property" );
			return true;
		}
	}

	std::optional<Reply> take( xcb_atom_t name ) {
		const auto cookie = xcb().get_property( mConnection.get(), true, mWindow, name,
												XCB_GET_PROPERTY_TYPE_ANY, 0, 1 << 20 );
		const std::unique_ptr<xcb_get_property_reply_t, decltype( &std::free )> reply(
			xcb().get_property_reply( mConnection.get(), cookie, nullptr ), &std::free );
		expect( reply && !reply->bytes_after, "Could not read the reply property" );
		if ( reply->type == XCB_NONE )
			return {};
		return Reply{
			reply->type, reply->format,
			std::string( static_cast<const char*>( xcb().get_property_value( reply.get() ) ),
						 xcb().get_property_value_length( reply.get() ) ) };
	}

	std::optional<Reply> convert( Selection selection, xcb_atom_t target,
								  xcb_timestamp_t time = XCB_CURRENT_TIME ) {
		if ( !request( selection, target, property, time ) )
			return {};
		return receive( property );
	}

	/** Takes a stored reply, piece by piece if the owner sends it with INCR. */
	std::optional<Reply> receive( xcb_atom_t name, size_t maxPieces = SIZE_MAX ) {
		auto reply = take( name );
		expect( reply.has_value(), "The owner acknowledged a reply it did not store" );
		pieces = 0;
		if ( reply->type != atom( "INCR" ) )
			return reply;
		const auto announced = reply->values()[0];
		Reply result{};
		while ( pieces < maxPieces ) {
			waitForProperty( name );
			auto piece = take( name );
			expect( piece.has_value(), "A piece is missing" );
			result.type = piece->type;
			result.format = piece->format;
			if ( piece->bytes.empty() ) {
				expect( result.bytes.size() == announced, "INCR announced another size" );
				return result;
			}
			++pieces;
			result.bytes += piece->bytes;
		}
		return result;
	}

	std::string continueReceiving( xcb_atom_t name ) {
		std::string bytes;
		for ( ;; ) {
			waitForProperty( name );
			const auto piece = take( name );
			expect( piece.has_value(), "A piece is missing" );
			if ( piece->bytes.empty() )
				return bytes;
			bytes += piece->bytes;
		}
	}

	size_t pieces{ 0 };

	std::string text( Selection selection ) {
		auto reply = convert( selection, atom( "UTF8_STRING" ) );
		expect( reply && reply->type == atom( "UTF8_STRING" ) && reply->format == 8,
				"The owner did not serve UTF8_STRING" );
		return std::move( reply->bytes );
	}

	void setParameters( const std::vector<Uint32>& atoms ) {
		xcb().change_property( mConnection.get(), XCB_PROP_MODE_REPLACE, mWindow, property,
							   atom( "ATOM_PAIR" ), 32, atoms.size(), atoms.data() );
	}

	/** Requests the text and disappears before the owner can answer. */
	void abandonRequest( Selection selection ) {
		const auto window = createWindow();
		xcb().convert_selection( mConnection.get(), window, atom( selection ),
								 atom( "UTF8_STRING" ), property, XCB_CURRENT_TIME );
		xcb().destroy_window( mConnection.get(), window );
		xcb().flush( mConnection.get() );
	}

	xcb_atom_t clipboard;
	xcb_atom_t property;

  private:
	xcb_atom_t atom( Selection selection ) const {
		return selection == Selection::Primary ? static_cast<xcb_atom_t>( XCB_ATOM_PRIMARY )
											   : clipboard;
	}

	/** Events that arrive before a reply are kept, as the owner can be faster than this client. */
	void waitForProperty( xcb_atom_t name ) {
		for ( ;; ) {
			std::unique_ptr<xcb_generic_event_t, decltype( &std::free )> event(
				xcb().poll_for_event( mConnection.get() ), &std::free );
			if ( !event ) {
				pollfd descriptor{ xcb().get_file_descriptor( mConnection.get() ), POLLIN, 0 };
				expect( poll( &descriptor, 1, 3000 ) > 0, "The owner did not send a piece" );
				continue;
			}
			if ( ( event->response_type & 0x7f ) != XCB_PROPERTY_NOTIFY )
				continue;
			xcb_property_notify_event_t notify;
			std::memcpy( &notify, event.get(), sizeof( notify ) );
			if ( notify.atom == name && notify.state == XCB_PROPERTY_NEW_VALUE &&
				 hasProperty( name ) )
				return;
		}
	}

	bool hasProperty( xcb_atom_t name ) {
		const auto cookie = xcb().get_property( mConnection.get(), false, mWindow, name,
												XCB_GET_PROPERTY_TYPE_ANY, 0, 0 );
		const std::unique_ptr<xcb_get_property_reply_t, decltype( &std::free )> reply(
			xcb().get_property_reply( mConnection.get(), cookie, nullptr ), &std::free );
		return reply && reply->type != XCB_NONE;
	}

	xcb_window_t createWindow() {
		const auto* root = xcb().setup_roots_iterator( xcb().get_setup( mConnection.get() ) ).data;
		const auto window = xcb().generate_id( mConnection.get() );
		constexpr Uint32 events = XCB_EVENT_MASK_PROPERTY_CHANGE;
		xcb().create_window( mConnection.get(), XCB_COPY_FROM_PARENT, window, root->root, 0, 0, 1,
							 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT,
							 XCB_CW_EVENT_MASK, &events );
		return window;
	}

	std::unique_ptr<xcb_connection_t, decltype( &xcb_disconnect )> mConnection{
		xcb().connect( nullptr, nullptr ), xcb().disconnect };
	xcb_window_t mWindow;
};

class PublishTest : ExecutorTest {
  public:
	PublishTest() :
		mObserver(
			mExecutor,
			[this]( const SelectionChange& change ) {
				mChanges[static_cast<size_t>( change.selection )] = change;
				if ( change.selfPublished )
					++mSelfPublished;
			},
			[]( const ObserverStatus& status ) {
				expect( status.state == ObserverState::Ready, "Publish test observer failed" );
			} ) {
		checkError( await( mObserver.publishText( Clipboard, "early" ) ),
					PublishError::Unavailable );
		while ( !last( Clipboard ).generation || !last( Primary ).generation )
			pump();
	}

	void run() {
		testAttribution();
		testTargets();
		testEncodings();
		testMultiple();
		testReplacement();
		testFormats();
		testPieces();
		testRejection();
		testOwnerLoss();
		testStop();
		std::puts( "verified native publication" );
	}

	/** Captures text from a source, waits for the source to exit, and restores the text. */
	void restore( Selection selection ) {
		expect( last( selection ).hasOwner, "There is no source to capture" );
		const auto offer = await( mObserver.inspect( selection, last( selection ).generation ) );
		expect( offer.hasValue(), "Could not inspect the source" );
		const auto bytes =
			await( mObserver.read( offer.value(), offer.value().preferredTextFormat() ) );
		expect( bytes.hasValue(), "Could not capture the source text" );
		std::puts( "captured" );
		while ( last( selection ).hasOwner )
			pump();
		expect( mSelfPublished == 0 && last( selection ).generation == 2,
				"Owner loss triggered a publication" );
		publish( selection, std::string( bytes->begin(), bytes->end() ) );
		std::puts( "restored" );
		while ( last( selection ).selfPublished )
			pump();
		expect( last( selection ).hasOwner && mSelfPublished == 1, "Replacement was misreported" );
		std::puts( "replaced" );
	}

	/** Runs against a source that never answers the payload request. */
	void runStalled() {
		using namespace std::chrono_literals;
		const auto offer = await( mObserver.inspect( Clipboard, last( Clipboard ).generation ) );
		expect( offer.hasValue(), "Could not inspect the stalled source" );
		const auto start = std::chrono::steady_clock::now();
		auto read = mObserver.read( offer.value(), ClipboardProbe::LargeType,
									{ ClipboardProbe::LargeSize, 4s } );
		publish( Primary, "served during a read" );
		Requestor requestor;
		expect( requestor.text( Primary ) == "served during a read" && read.isPending(),
				"A stalled read blocked an independent publication" );
		publish( Clipboard, "replaces the stalled source" );
		checkError( await( std::move( read ) ), ReadError::Stale );
		expect( std::chrono::steady_clock::now() - start < 3s,
				"Publication did not interrupt the stale read" );
		std::puts( "verified publication during a stalled read" );
	}

	void runContended() {
		std::atomic<bool> done{ false };
		auto rival = std::async( std::launch::async, [&] {
			Publisher publisher;
			while ( !done ) {
				publisher.claimUnverified( Clipboard );
			}
		} );
		const EE::System::ScopedOp stopRival( nullptr, [&] { done = true; } );
		unsigned acquired = 0;
		unsigned lost = 0;
		for ( int i = 0; i < 2000; ++i ) {
			const auto result = await( mObserver.publishText( Clipboard, "contended" ) );
			if ( result ) {
				++acquired;
				const auto& change = last( Clipboard );
				expect( change.generation > result.value() ||
							( change.generation == result.value() && change.selfPublished ),
						"Publication completed before its change" );
			} else {
				checkError( result, PublishError::NotAcquired );
				++lost;
			}
		}
		done = true;
		rival.get();
		publish( Clipboard, "final" );
		expect( Requestor().text( Clipboard ) == "final", "Final publication was lost" );
		std::printf( "verified contended publication acquired=%u lost=%u\n", acquired, lost );
	}

  private:
	static constexpr auto Clipboard = Selection::Clipboard;
	static constexpr auto Primary = Selection::Primary;

	const SelectionChange& last( Selection selection ) const {
		return mChanges[static_cast<size_t>( selection )];
	}

	Uint64 publish( Selection selection, std::string text ) {
		const auto previous = last( selection ).generation;
		const auto result = await( mObserver.publishText( selection, std::move( text ) ) );
		if ( !result ) {
			throw std::runtime_error( "Publication returned error " +
									  std::to_string( static_cast<int>( result.error() ) ) );
		}
		const auto& change = last( selection );
		expect( result.value() > previous && change.generation == result.value() &&
					change.selfPublished && change.hasOwner &&
					change.reason == ChangeReason::OwnerSet,
				"Publication does not match its reported change" );
		return result.value();
	}

	void waitForGeneration( Selection selection, Uint64 generation ) {
		while ( last( selection ).generation < generation )
			pump();
	}

	void testAttribution() {
		const auto primary = last( Primary ).generation;
		const auto generation = publish( Clipboard, "clipboard" );
		expect( last( Primary ).generation == primary && !mRequestor.owner( Primary ),
				"CLIPBOARD publication affected PRIMARY" );
		publish( Primary, "primary" );
		expect( last( Clipboard ).generation == generation &&
					mRequestor.text( Clipboard ) == "clipboard" &&
					mRequestor.text( Primary ) == "primary",
				"The selections are not independent" );

		// The module can read the text it serves.
		const auto offer = await( mObserver.inspect( Clipboard, generation ) );
		expect( offer && offer->preferredTextFormat() == "UTF8_STRING",
				"Could not inspect published text" );
		const auto bytes = await( mObserver.read( offer.value(), "UTF8_STRING" ) );
		expect( bytes && std::string( bytes->begin(), bytes->end() ) == "clipboard",
				"Could not read published text" );
	}

	void testTargets() {
		publish( Clipboard, "ascii" );
		const auto targets = mRequestor.convert( Clipboard, mRequestor.atom( "TARGETS" ) );
		expect( targets && targets->type == XCB_ATOM_ATOM && targets->format == 32,
				"TARGETS has the wrong type" );
		for ( const auto target : targets->values() ) {
			if ( target != mRequestor.atom( "MULTIPLE" ) )
				expect( mRequestor.convert( Clipboard, target ).has_value(),
						"An advertised target was refused" );
		}
		for ( const char* name :
			  { "TARGETS", "TIMESTAMP", "MULTIPLE", "UTF8_STRING", "text/plain;charset=utf-8" } )
			expect( offers( name ), "A required target is missing" );
		expect( !mRequestor.convert( Clipboard, mRequestor.atom( "SAVE_TARGETS" ) ) &&
					!mRequestor.convert( Clipboard, mRequestor.atom( "DELETE" ) ),
				"An unsupported target was accepted" );

		const auto time = acquiredAt( Clipboard );
		const auto utf8 = mRequestor.atom( "UTF8_STRING" );
		expect( mRequestor.convert( Clipboard, utf8, time ).has_value(),
				"A request at the acquisition time was refused" );
		expect( !mRequestor.convert( Clipboard, utf8, time - 1 ),
				"A request from before the acquisition was served" );

		// Obsolete clients name no property.
		expect( mRequestor.request( Clipboard, utf8, XCB_NONE ) &&
					mRequestor.take( utf8 )->bytes == "ascii",
				"A request without a property was not served" );

		for ( int i = 0; i < 20; ++i )
			mRequestor.abandonRequest( Clipboard );
		expect( mRequestor.text( Clipboard ) == "ascii",
				"A vanished requestor disrupted publication" );
	}

	bool offers( std::string_view name ) {
		const auto targets =
			mRequestor.convert( Clipboard, mRequestor.atom( "TARGETS" ) )->values();
		return std::find( targets.begin(), targets.end(), mRequestor.atom( name ) ) !=
			   targets.end();
	}

	xcb_timestamp_t acquiredAt( Selection selection ) {
		const auto time = mRequestor.convert( selection, mRequestor.atom( "TIMESTAMP" ) );
		expect( time && time->type == XCB_ATOM_INTEGER && time->format == 32 &&
					time->bytes.size() == sizeof( Uint32 ) && time->values()[0] != 0,
				"TIMESTAMP is not a server time" );
		return time->values()[0];
	}

	void testEncodings() {
		struct Case {
			std::string_view utf8;
			std::optional<std::string_view> latin1;
			bool ascii;
		};
		using namespace std::string_view_literals;
		constexpr Case cases[]{
			{ "plain\ttext\n"sv, "plain\ttext\n"sv, true },
			{ ""sv, ""sv, true },
			{ "caf\xc3\xa9"sv, "caf\xe9"sv, false },
			{ "\xe2\x82\xac"sv, {}, false }, // Above U+00FF.
			{ "\xc2\x80"sv, {}, false },	 // A C1 control character.
			{ "line\r\n"sv, {}, true },		 // ICCCM excludes CR from STRING.
			{ "nul\0byte"sv, {}, true },
			{ "\xef\xbb\xbf"
			  "bom"sv,
			  {},
			  false },
			{ "\xf0\x9f\x93\x8b"sv, {}, false },
		};
		for ( const auto& test : cases ) {
			publish( Clipboard, std::string( test.utf8 ) );
			expect( mRequestor.text( Clipboard ) == test.utf8, "UTF-8 text was altered" );
			const auto string = mRequestor.convert( Clipboard, XCB_ATOM_STRING );
			expect( string.has_value() == test.latin1.has_value() &&
						offers( "STRING" ) == test.latin1.has_value(),
					"STRING availability does not match the text" );
			if ( string )
				expect( string->type == XCB_ATOM_STRING && string->bytes == *test.latin1,
						"STRING is not ISO-8859-1" );
			const auto plain = mRequestor.convert( Clipboard, mRequestor.atom( "text/plain" ) );
			expect( plain.has_value() == test.ascii && offers( "text/plain" ) == test.ascii,
					"text/plain availability does not match the text" );
			const auto text = mRequestor.convert( Clipboard, mRequestor.atom( "TEXT" ) );
			expect( text &&
						( test.latin1 ? text->type == XCB_ATOM_STRING && text->bytes == *test.latin1
									  : text->type == mRequestor.atom( "UTF8_STRING" ) &&
											text->bytes == test.utf8 ),
					"TEXT does not report its encoding" );
		}
	}

	void testMultiple() {
		publish( Clipboard, "caf\xc3\xa9" );
		const auto multiple = mRequestor.atom( "MULTIPLE" );
		const auto utf8 = mRequestor.atom( "UTF8_STRING" );
		const auto unknown = mRequestor.atom( "application/x-unknown" );
		const std::array outputs{ mRequestor.atom( "OUT0" ), mRequestor.atom( "OUT1" ),
								  mRequestor.atom( "OUT2" ), mRequestor.atom( "OUT3" ) };

		mRequestor.setParameters( { utf8, outputs[0], XCB_ATOM_STRING, outputs[1] } );
		auto pairs = mRequestor.convert( Clipboard, multiple );
		expect( pairs && pairs->values() ==
							 std::vector<Uint32>{ utf8, outputs[0], XCB_ATOM_STRING, outputs[1] },
				"A successful MULTIPLE changed its parameters" );
		expect( mRequestor.take( outputs[0] )->bytes == "caf\xc3\xa9" &&
					mRequestor.take( outputs[1] )->bytes == "caf\xe9",
				"MULTIPLE did not convert its targets" );

		// Entries fail independently.
		mRequestor.setParameters( { unknown, outputs[0], multiple, outputs[1], utf8, XCB_NONE, utf8,
									mRequestor.property, utf8, outputs[3] } );
		pairs = mRequestor.convert( Clipboard, multiple );
		expect( pairs && pairs->type == mRequestor.atom( "ATOM_PAIR" ) &&
					pairs->values() == std::vector<Uint32>{ XCB_NONE, outputs[0], XCB_NONE,
															outputs[1], XCB_NONE, XCB_NONE,
															XCB_NONE, mRequestor.property, utf8,
															outputs[3] },
				"MULTIPLE did not report the failed entries" );
		expect( !mRequestor.take( outputs[0] ) && !mRequestor.take( outputs[1] ) &&
					mRequestor.take( outputs[3] )->bytes == "caf\xc3\xa9",
				"MULTIPLE entries were not independent" );

		mRequestor.setParameters( { utf8 } );
		expect( !mRequestor.convert( Clipboard, multiple ), "An odd MULTIPLE list was accepted" );
		mRequestor.setParameters( std::vector<Uint32>( 130, utf8 ) );
		expect( !mRequestor.convert( Clipboard, multiple ),
				"An oversized MULTIPLE list was accepted" );
		mRequestor.take( mRequestor.property );
		expect( !mRequestor.convert( Clipboard, multiple ) &&
					!mRequestor.request( Clipboard, multiple, XCB_NONE ),
				"MULTIPLE without parameters was accepted" );
	}

	void testReplacement() {
		const auto first = last( Clipboard ).generation;
		for ( int i = 1; i <= 100; ++i ) {
			const auto text = "text " + std::to_string( i );
			expect( publish( Clipboard, text ) == first + i && mRequestor.text( Clipboard ) == text,
					"Rapid replacement served other text" );
		}
		auto pending = mObserver.publishText( Clipboard, "accepted" );
		checkError( await( mObserver.publishText( Clipboard, "refused" ) ), PublishError::Busy );
		auto primary = mObserver.publishText( Primary, "both" );
		expect(
			await( std::move( pending ) ).hasValue() && await( std::move( primary ) ).hasValue() &&
				mRequestor.text( Clipboard ) == "accepted" && mRequestor.text( Primary ) == "both",
			"Simultaneous publications interfered" );
		const std::string large( Observer::MaxContentBytes, 'x' );
		publish( Clipboard, large );
		expect( mRequestor.text( Clipboard ) == large, "The largest text was altered" );
	}

	/** A copied image, or files with the marks of a cut, go together. */
	void testFormats() {
		using namespace std::string_view_literals;
		const auto bytes = []( std::string_view text ) {
			return ClipboardData( text.begin(), text.end() );
		};
		constexpr std::pair<std::string_view, std::string_view> formats[]{
			{ "text/uri-list", "file:///tmp/synthetic\r\n" },
			{ "x-special/gnome-copied-files", "cut\nfile:///tmp/synthetic" },
			{ "application/x-kde-cutselection", "1" },
			{ "image/png", "\x89PNG\0\xff"sv },
			{ "application/x-empty", "" },
		};
		Content content{ "/tmp/synthetic", {} };
		for ( const auto& [name, data] : formats )
			content.formats.push_back( { std::string( name ), bytes( data ) } );
		const auto result = await( mObserver.publish( Clipboard, content ) );
		expect( result.hasValue(), "Could not publish several formats" );
		for ( const auto& [name, data] : formats ) {
			const auto reply = mRequestor.convert( Clipboard, mRequestor.atom( name ) );
			expect( offers( name ) && reply && reply->type == mRequestor.atom( name ) &&
						reply->format == 8 && reply->bytes == data,
					"A published format was altered" );
		}
		expect( mRequestor.text( Clipboard ) == "/tmp/synthetic", "The text was lost" );

		const auto offer = await( mObserver.inspect( Clipboard, result.value() ) );
		expect( offer.hasValue(), "Could not inspect several formats" );
		auto capture = await(
			mObserver.capture( offer.value(), { "image/png", "text/uri-list", "UTF8_STRING" } ) );
		expect( capture && capture->skipped.empty() && capture->formats.size() == 3 &&
					capture->formats[0].name == "image/png" &&
					capture->formats[0].data == bytes( formats[3].second ) &&
					capture->formats[1].data == bytes( formats[0].second ) &&
					capture->formats[2].data == bytes( "/tmp/synthetic" ),
				"A capture altered the formats" );
		// The limit is for all of them, and the ones that do not fit are skipped.
		capture = await( mObserver.capture(
			offer.value(), { "text/uri-list", "UTF8_STRING", "application/x-kde-cutselection" },
			{ .maxBytes = 25 } ) );
		expect( capture && capture->formats.size() == 2 && capture->skipped.size() == 1 &&
					capture->skipped[0].name == "UTF8_STRING" &&
					capture->skipped[0].error == ReadError::TooLarge,
				"A capture did not respect its limit" );
		checkError( await( mObserver.capture( offer.value(), { "image/jpeg" } ) ),
					ReadError::UnsupportedFormat );
		auto pending = mObserver.capture( offer.value(), { "image/png", "text/uri-list" } );
		checkError( await( mObserver.capture( offer.value(), { "image/png" } ) ), ReadError::Busy );
		publish( Clipboard, "replaces the formats" );
		const auto stale = await( std::move( pending ) );
		expect( stale ? stale->formats.size() == 2 : stale.error() == ReadError::Stale,
				"A capture mixed two copies" );
		checkError( await( mObserver.capture( offer.value(), { "image/png" } ) ),
					ReadError::Stale );
		expect( !offers( "image/png" ), "Old formats were still offered" );

		// Without text there is no text format.
		expect( await( mObserver.publish( Clipboard, { {}, { { "text/html", bytes( "<b>" ) } } } ) )
					.hasValue(),
				"Could not publish without text" );
		expect( !offers( "UTF8_STRING" ) && !offers( "TEXT" ) && offers( "text/html" ),
				"The offer does not match the content" );
	}

	/** Large content is sent in pieces. */
	void testPieces() {
		std::string large( 5 * 1024 * 1024 + 123, 'x' );
		for ( size_t i = 0; i < large.size(); i += 1000 )
			large[i] = static_cast<char>( 'a' + i / 1000 % 26 );
		publish( Clipboard, large );
		expect( mRequestor.text( Clipboard ) == large && mRequestor.pieces > 1,
				"Pieces altered the content" );
		const auto generation = last( Clipboard ).generation;
		const auto offer = await( mObserver.inspect( Clipboard, generation ) );
		const auto own = await(
			mObserver.read( offer.value(), "UTF8_STRING", { .maxBytes = 8 * 1024 * 1024 } ) );
		expect( own && std::string_view( reinterpret_cast<const char*>( own->data() ),
										 own->size() ) == large,
				"The module could not read its own pieces" );
		checkError( await( mObserver.read( offer.value(), "UTF8_STRING" ) ), ReadError::TooLarge );

		// Several requestors progress together, and one that stops does not hold the others.
		Requestor slow;
		const auto utf8 = slow.atom( "UTF8_STRING" );
		expect( slow.request( Clipboard, utf8, slow.property ), "A slow client was refused" );
		auto partial = slow.receive( slow.property, 2 );
		const std::array outputs{ mRequestor.atom( "OUT0" ), mRequestor.atom( "OUT1" ) };
		mRequestor.setParameters( { utf8, outputs[0], XCB_ATOM_STRING, outputs[1] } );
		expect( mRequestor.request( Clipboard, mRequestor.atom( "MULTIPLE" ), mRequestor.property ),
				"MULTIPLE refused large content" );
		mRequestor.take( mRequestor.property );
		expect( mRequestor.receive( outputs[0] )->bytes == large &&
					mRequestor.receive( outputs[1] )->bytes == large,
				"MULTIPLE altered large content" );
		{
			Requestor vanishing;
			expect( vanishing.request( Clipboard, utf8, vanishing.property ),
					"A vanishing client was refused" );
		}
		// The transfer goes on after the content was replaced.
		publish( Clipboard, "small" );
		expect( mRequestor.text( Clipboard ) == "small", "Transfers blocked a publication" );
		auto rest = slow.continueReceiving( slow.property );
		expect( partial->bytes + rest == large, "A replaced content was cut" );
	}

	void testRejection() {
		const auto reject = [&] {
			checkError( await( mObserver.publishText(
							Clipboard, std::string( Observer::MaxContentBytes + 1, 'x' ) ) ),
						PublishError::TooLarge );
			for ( const char* text : { "\xc3\x28", "caf\xe9", "\xed\xa0\x80", "\xc0\xaf" } )
				checkError( await( mObserver.publishText( Clipboard, text ) ),
							PublishError::InvalidText );
			checkError( await( mObserver.publishText( static_cast<Selection>( 7 ), "text" ) ),
						PublishError::InvalidRequest );
			for ( const auto& formats : { std::vector<ContentFormat>{},
										  { { "", {} } },
										  { { "TARGETS", {} } },
										  { { "SAVE_TARGETS", {} } },
										  { { std::string( 256, 'x' ), {} } },
										  { { "a/b", {} }, { "a/b", {} } } } )
				checkError( await( mObserver.publish( Clipboard, { {}, formats } ) ),
							PublishError::InvalidRequest );
			checkError(
				await( mObserver.publish( Clipboard, { "text", { { "UTF8_STRING", {} } } } ) ),
				PublishError::InvalidRequest );
		};
		const auto generation = publish( Clipboard, "kept" );
		reject();
		expect( mRequestor.text( Clipboard ) == "kept", "Rejection dropped the published text" );
		Publisher publisher;
		publisher.claim( Clipboard );
		waitForGeneration( Clipboard, generation + 1 );
		reject();
		expect( publisher.owns( Clipboard ) && last( Clipboard ).generation == generation + 1,
				"Rejection changed the selection" );
	}

	void testOwnerLoss() {
		publish( Primary, "primary" );
		const auto published = mSelfPublished;
		Publisher publisher;
		auto generation = publish( Clipboard, "taken" );
		publisher.claim( Clipboard );
		waitForGeneration( Clipboard, ++generation );
		expect( last( Clipboard ).hasOwner && !last( Clipboard ).selfPublished,
				"Another owner was attributed to this module" );
		publisher.clear( Clipboard );
		waitForGeneration( Clipboard, ++generation );
		generation = publish( Clipboard, "cleared" );
		publisher.clear( Clipboard );
		waitForGeneration( Clipboard, ++generation );
		expect( !last( Clipboard ).hasOwner && !last( Clipboard ).selfPublished &&
					last( Clipboard ).reason == ChangeReason::Cleared &&
					!mRequestor.owner( Clipboard ) && mSelfPublished == published + 2,
				"A clear was not passive" );
		expect( mRequestor.text( Primary ) == "primary", "CLIPBOARD loss affected PRIMARY" );
	}

	void testStop() {
		publish( Clipboard, "stopped" );
		auto pending = mObserver.publishText( Primary, "pending" );
		mObserver.stop();
		checkError( await( std::move( pending ) ), PublishError::Cancelled );
		checkError( await( mObserver.publishText( Clipboard, "late" ) ), PublishError::Cancelled );
		// The server handles the disconnect asynchronously.
		for ( int i = 0;
			  i < 100 && ( mRequestor.owner( Clipboard ) || mRequestor.owner( Primary ) ); ++i )
			std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
		expect( !mRequestor.owner( Clipboard ) && !mRequestor.owner( Primary ),
				"The module kept a selection after stop" );
	}

	std::array<SelectionChange, 2> mChanges{};
	unsigned mSelfPublished{ 0 };
	Observer mObserver;
	Requestor mRequestor;
};

/** An application that owns CLIPBOARD and hands it over before it quits. */
class QuittingClient {
  public:
	struct Target {
		std::string name;
		std::string type;
		Uint8 format;
		std::string bytes;
	};

	explicit QuittingClient( std::vector<Target> targets ) : mTargets( std::move( targets ) ) {
		expect( !xcb().connection_has_error( mConnection.get() ), "Could not connect a client" );
		const auto* root = xcb().setup_roots_iterator( xcb().get_setup( mConnection.get() ) ).data;
		mWindow = xcb().generate_id( mConnection.get() );
		xcb().create_window( mConnection.get(), XCB_COPY_FROM_PARENT, mWindow, root->root, 0, 0, 1,
							 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, 0, nullptr );
		xcb().set_selection_owner( mConnection.get(), mWindow, atom( "CLIPBOARD" ),
								   XCB_CURRENT_TIME );
		expect( owner( "CLIPBOARD" ) == mWindow, "A client did not get CLIPBOARD" );
	}

	/** Serves its content until the manager answers.
	 * @return Whether the manager saved it. */
	bool save( const std::vector<std::string>& names = {}, bool answer = true ) {
		const auto property = atom( "SAVE_LIST" );
		if ( !names.empty() ) {
			std::vector<Uint32> atoms;
			for ( const auto& name : names )
				atoms.push_back( atom( name ) );
			xcb().change_property( mConnection.get(), XCB_PROP_MODE_REPLACE, mWindow, property,
								   XCB_ATOM_ATOM, 32, atoms.size(), atoms.data() );
		}
		const auto save = atom( "SAVE_TARGETS" );
		xcb().convert_selection( mConnection.get(), mWindow, atom( "CLIPBOARD_MANAGER" ), save,
								 property, XCB_CURRENT_TIME );
		xcb().flush( mConnection.get() );
		for ( ;; ) {
			std::unique_ptr<xcb_generic_event_t, decltype( &std::free )> event(
				xcb().poll_for_event( mConnection.get() ), &std::free );
			if ( !event ) {
				pollfd descriptor{ xcb().get_file_descriptor( mConnection.get() ), POLLIN, 0 };
				expect( poll( &descriptor, 1, 6000 ) > 0, "The manager did not answer" );
				continue;
			}
			const auto type = event->response_type & 0x7f;
			if ( type == XCB_SELECTION_REQUEST && answer ) {
				xcb_selection_request_event_t request;
				std::memcpy( &request, event.get(), sizeof( request ) );
				serve( request );
			} else if ( type == XCB_SELECTION_NOTIFY ) {
				xcb_selection_notify_event_t notify;
				std::memcpy( &notify, event.get(), sizeof( notify ) );
				expect( notify.target == save, "The manager answered something else" );
				// Quitting now must lose nothing.
				replaced = owner( "CLIPBOARD" ) != mWindow;
				return notify.property == property;
			}
		}
	}

	xcb_window_t owner( std::string_view selection ) {
		const auto cookie = xcb().get_selection_owner( mConnection.get(), atom( selection ) );
		const std::unique_ptr<xcb_get_selection_owner_reply_t, decltype( &std::free )> reply(
			xcb().get_selection_owner_reply( mConnection.get(), cookie, nullptr ), &std::free );
		return reply ? reply->owner : static_cast<xcb_window_t>( XCB_NONE );
	}

	std::vector<std::string> requested;
	bool replaced{ false };

  private:
	xcb_atom_t atom( std::string_view name ) {
		const auto cookie = xcb().intern_atom( mConnection.get(), false, name.size(), name.data() );
		const std::unique_ptr<xcb_intern_atom_reply_t, decltype( &std::free )> reply(
			xcb().intern_atom_reply( mConnection.get(), cookie, nullptr ), &std::free );
		return reply ? reply->atom : static_cast<xcb_atom_t>( XCB_NONE );
	}

	void serve( const xcb_selection_request_event_t& request ) {
		std::array<char, 32> message{};
		xcb_selection_notify_event_t notify{};
		notify.response_type = XCB_SELECTION_NOTIFY;
		notify.time = request.time;
		notify.requestor = request.requestor;
		notify.selection = request.selection;
		notify.target = request.target;
		const auto store = [&]( xcb_atom_t type, Uint8 format, const void* data, size_t size ) {
			xcb().change_property( mConnection.get(), XCB_PROP_MODE_REPLACE, request.requestor,
								   request.property, type, format, size / ( format / 8 ), data );
			notify.property = request.property;
		};
		if ( request.target == atom( "TARGETS" ) ) {
			requested.emplace_back( "TARGETS" );
			std::vector<Uint32> atoms{ atom( "TARGETS" ),	   atom( "DELETE" ),
									   atom( "MULTIPLE" ),	   atom( "TIMESTAMP" ),
									   atom( "SAVE_TARGETS" ), atom( "application/x-refused" ) };
			for ( const auto& target : mTargets )
				atoms.push_back( atom( target.name ) );
			store( XCB_ATOM_ATOM, 32, atoms.data(), atoms.size() * sizeof( Uint32 ) );
		}
		for ( const auto& target : mTargets ) {
			if ( request.target == atom( target.name ) ) {
				requested.push_back( target.name );
				store( atom( target.type ), target.format, target.bytes.data(),
					   target.bytes.size() );
			}
		}
		for ( const char* effect : { "DELETE", "MULTIPLE", "TIMESTAMP", "SAVE_TARGETS" } )
			expect( request.target != atom( effect ), "The manager requested a side effect" );
		std::memcpy( message.data(), &notify, sizeof( notify ) );
		xcb().send_event( mConnection.get(), false, request.requestor, XCB_EVENT_MASK_NO_EVENT,
						  message.data() );
		xcb().flush( mConnection.get() );
	}

	std::unique_ptr<xcb_connection_t, decltype( &xcb_disconnect )> mConnection{
		xcb().connect( nullptr, nullptr ), xcb().disconnect };
	xcb_window_t mWindow;
	std::vector<Target> mTargets;
};

class ManagerTest : ExecutorTest {
  public:
	ManagerTest() :
		mObserver(
			mExecutor,
			[this]( const SelectionChange& change ) {
				if ( change.selection == Selection::Clipboard )
					mChange = change;
			},
			[this]( const ObserverStatus& status ) {
				expect( status.state == ObserverState::Ready, "Manager test observer failed" );
				mReady = true;
				mState = status.manager;
			} ) {
		while ( !mReady )
			pump();
		expect( mState == ManagerState::Off, "The manager is not opt-in" );
	}

	void run() {
		QuittingClient refused( { { "UTF8_STRING", "UTF8_STRING", 8, "refused" } } );
		expect( refused.owner( "CLIPBOARD_MANAGER" ) == XCB_NONE, "Another manager is running" );
		enable( ManagerState::Active );

		const std::string pixels( 200000, '\x7f' );
		const std::string numbers( "\1\0\0\0\2\0\0\0", 8 );
		const auto client = [&] {
			return std::make_unique<QuittingClient>( std::vector<QuittingClient::Target>{
				{ "UTF8_STRING", "UTF8_STRING", 8, "saved text" },
				{ "TEXT", "UTF8_STRING", 8, "saved text" },
				{ "image/png", "image/png", 8, pixels },
				{ "application/x-numbers", "INTEGER", 32, numbers } } );
		};
		auto quitting = client();
		expect( onThread( [&] { return quitting->save(); } ) && quitting->replaced,
				"The content was not saved before the answer" );
		quitting.reset();
		Requestor requestor;
		const auto image = requestor.convert( Selection::Clipboard, requestor.atom( "image/png" ) );
		const auto text = requestor.convert( Selection::Clipboard, requestor.atom( "TEXT" ) );
		const auto number =
			requestor.convert( Selection::Clipboard, requestor.atom( "application/x-numbers" ) );
		expect( requestor.text( Selection::Clipboard ) == "saved text" && image &&
					image->bytes == pixels && text &&
					text->type == requestor.atom( "UTF8_STRING" ) && number &&
					number->type == XCB_ATOM_INTEGER && number->format == 32 &&
					number->bytes == numbers &&
					!requestor.convert( Selection::Clipboard,
										requestor.atom( "application/x-refused" ) ) &&
					!requestor.convert( Selection::Clipboard, requestor.atom( "DELETE" ) ),
				"The saved content is not the original" );
		drain();
		expect( mChange.selfPublished && mChange.hasOwner, "The manager did not report itself" );

		// Only the targets that the client names.
		quitting = client();
		expect( onThread( [&] { return quitting->save( { "TEXT", "DELETE", "image/png" } ); } ) &&
					quitting->requested == std::vector<std::string>{ "TEXT", "image/png" },
				"The manager ignored the list of targets" );
		quitting.reset();
		expect( requestor.convert( Selection::Clipboard, requestor.atom( "TEXT" ) ).has_value() &&
					!requestor.convert( Selection::Clipboard, requestor.atom( "UTF8_STRING" ) ),
				"The manager saved other targets" );

		// A client that does not answer keeps its selection.
		quitting = client();
		expect( !onThread( [&] { return quitting->save( { "TEXT" }, false ); } ) &&
					!quitting->replaced,
				"The manager acknowledged content that it does not have" );
		quitting.reset();
		(void)await( mObserver.publishText( Selection::Clipboard, "still works" ) );
		expect( requestor.text( Selection::Clipboard ) == "still works",
				"The manager stopped after a failure" );

		mObserver.setManager( false );
		while ( mState != ManagerState::Off )
			pump();
		expect( refused.owner( "CLIPBOARD_MANAGER" ) == XCB_NONE, "The manager did not stop" );
		std::puts( "verified clipboard manager" );
	}

	/** Runs while another manager is active, and until it quits. */
	void runOccupied() {
		enable( ManagerState::Occupied );
		std::puts( "occupied" );
		while ( mState != ManagerState::Active )
			pump();
		std::puts( "active" );
	}

	/** Real applications quit while this is the manager. */
	void runInteroperation() {
		enable( ManagerState::Active );
		std::puts( "active" );
		std::this_thread::sleep_for( std::chrono::seconds( 60 ) );
	}

  private:
	void enable( ManagerState expected ) {
		mObserver.setManager( true );
		while ( mState == ManagerState::Off )
			pump();
		expect( mState == expected, "The manager has another state" );
	}

	/** The observer works meanwhile. */
	template <typename Function> bool onThread( Function function ) {
		return std::async( std::launch::async, function ).get();
	}

	void drain() {
		(void)await( mObserver.inspect( Selection::Clipboard, mChange.generation + 1 ) );
	}

	SelectionChange mChange{};
	ManagerState mState{};
	bool mReady{ false };
	Observer mObserver;
};

void testHiddenWindow() {
	using namespace EE::Window;
	using EE::UI::UIApplication;
	UIApplication::Settings settings;
	settings.loadBaseResources = false;
	settings.enableSystemFonts = false;
	settings.idle.idleGrace = Time::Zero;
	settings.idle.maxSleep = std::nullopt;
	UIApplication app( WindowSettings( 128, 96, "Clipboard observer test", WindowStyle::Hidden,
									   WindowBackend::SDL3 ),
					   settings );
	expect( app.getUI() && !app.getWindow()->isVisible() && !app.getWindow()->hasFocus(),
			"Could not start an unfocused hidden window" );
	EE::Scene::MainThreadExecutor executor( app.getUI(), [] { Input::wakeUpEventLoop(); } );
	Publisher publisher;
	std::future<void> writer;
	bool changed = false;
	Observer observer(
		executor,
		[&]( const SelectionChange& change ) {
			if ( change.reason == ChangeReason::Initial )
				return;
			expect( change.selection == Selection::Clipboard && change.hasOwner,
					"Unexpected hidden-window selection change" );
			changed = true;
			app.requestQuit();
		},
		[&]( const ObserverStatus& status ) {
			expect( status.state == ObserverState::Ready,
					"Hidden-window observer failed to start" );
			writer = std::async( std::launch::async, [&] {
				std::this_thread::sleep_for( std::chrono::milliseconds( 250 ) );
				publisher.claim( Selection::Clipboard );
			} );
		} );
	app.run();
	if ( writer.valid() )
		writer.get();
	expect( changed, "Hidden event loop exited before the clipboard notification" );
	std::puts( "hidden eepp event loop woke for native observation" );
}

void testStatus( ObserverState expected ) {
	TrayLoop loop;
	Observer observer( loop, {}, [&]( const ObserverStatus& status ) {
		if ( expected == ObserverState::Disconnected && status.state == ObserverState::Ready ) {
			std::puts( "ready disconnect" );
			return;
		}
		expect( status.state == expected, "Unexpected observer status" );
		loop.quit();
	} );
	loop.run();
	std::printf( "verified observer status=%d\n", static_cast<int>( expected ) );
}

} // namespace

int main( int argc, char** argv ) {
	std::setvbuf( stdout, nullptr, _IONBF, 0 );
	const char* isolated = std::getenv( "EEPP_CLIPBOARD_PROBE" );
	if ( !isolated || std::string_view( isolated ) != "isolated" )
		return 2;
	try {
		const std::string_view mode = argc > 1 ? argv[1] : "observe";
		if ( mode == "observe" ) {
			ObservationTest().run();
			testStoppedCallbacks();
		} else if ( mode == "hidden" ) {
			testHiddenWindow();
		} else if ( mode == "wayland" ) {
			testStatus( ObserverState::WaylandUnsupported );
		} else if ( mode == "no-display" ) {
			testStatus( ObserverState::DisplayUnavailable );
		} else if ( mode == "no-xfixes" ) {
			testStatus( ObserverState::XFixesUnavailable );
		} else if ( mode == "disconnect" ) {
			testStatus( ObserverState::Disconnected );
		} else if ( mode == "read" && argc == 3 ) {
			ReadTest( argv[2] ).run();
		} else if ( mode == "publish" ) {
			PublishTest().run();
		} else if ( mode == "manager" ) {
			ManagerTest().run();
		} else if ( mode == "manager-occupied" ) {
			ManagerTest().runOccupied();
		} else if ( mode == "manager-apps" ) {
			ManagerTest().runInteroperation();
		} else if ( mode == "publish-stalled" ) {
			PublishTest().runStalled();
		} else if ( mode == "publish-contended" ) {
			PublishTest().runContended();
		} else if ( mode == "restore" && argc == 3 ) {
			PublishTest().restore( std::string_view( argv[2] ) == "primary-text"
									   ? Selection::Primary
									   : Selection::Clipboard );
		} else {
			return 2;
		}
	} catch ( const std::exception& error ) {
		std::fprintf( stderr, "%s\n", error.what() );
		return 1;
	}
	return 0;
}
