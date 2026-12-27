#include <eepp/clipboard.hpp>

#include <condition_variable>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

/** Runs the observer as run-wayland.py tells it to, with one command per line. It prints sizes and
 * checksums instead of contents. */

using namespace EE;
using namespace EE::System::Clipboard;

namespace {

class QueuedExecutor : public Executor {
  public:
	void execute( Function function ) override {
		{
			std::lock_guard lock( mMutex );
			mQueue.emplace_back( std::move( function ) );
		}
		mChanged.notify_one();
	}

	void run( const bool& running ) {
		while ( running ) {
			std::vector<Function> work;
			{
				std::unique_lock lock( mMutex );
				mChanged.wait( lock, [this] { return !mQueue.empty(); } );
				work.swap( mQueue );
			}
			for ( auto& function : work )
				function();
		}
	}

  private:
	std::mutex mMutex;
	std::condition_variable mChanged;
	std::vector<Function> mQueue;
};

class Driver {
  public:
	Driver() :
		mObserver(
			mExecutor,
			[this]( const SelectionChange& change ) {
				mGenerations[static_cast<size_t>( change.selection )] = change.generation;
				std::printf( "change %s generation=%llu reason=%d owner=%d self=%d\n",
							 change.selection == Selection::Primary ? "primary" : "clipboard",
							 static_cast<unsigned long long>( change.generation ),
							 static_cast<int>( change.reason ), change.hasOwner,
							 change.selfPublished );
			},
			[]( const ObserverStatus& status ) {
				std::printf( "status=%d primary=%d\n", static_cast<int>( status.state ),
							 status.primarySelection );
			} ) {}

	int run() {
		// It ends with the input, which the script closes.
		std::thread input( [this] {
			std::string line;
			while ( std::getline( std::cin, line ) )
				mExecutor.execute( [this, line] { command( line ); } );
			mExecutor.execute( [this] { mRunning = false; } );
		} );
		mExecutor.run( mRunning );
		mObserver.stop();
		input.join();
		std::puts( "stopped" );
		return 0;
	}

  private:
	void command( const std::string& line ) {
		std::istringstream arguments( line );
		std::string name, target;
		arguments >> name >> target;
		const auto selection = target == "primary" ? Selection::Primary : Selection::Clipboard;
		if ( name == "inspect" ) {
			(void)mObserver.inspect( selection, mGenerations[static_cast<size_t>( selection )] )
				.then( mExecutor, [this]( const Result<Offer, ReadError>& offer ) {
					if ( !offer ) {
						std::printf( "inspect error=%d\n", static_cast<int>( offer.error() ) );
						return;
					}
					mOffer = offer.value();
					std::string formats;
					for ( const auto& format : mOffer.formats )
						formats += ( formats.empty() ? "" : "," ) + format;
					std::printf( "inspect formats=%s\n", formats.c_str() );
				} );
		} else if ( name == "read" ) {
			ReadOptions options;
			long long timeout = options.timeout.count();
			arguments >> options.maxBytes >> timeout;
			options.timeout = std::chrono::milliseconds( timeout );
			mCancellation = CancellationSource();
			(void)mObserver.read( mOffer, target, options, mCancellation.token() )
				.then( mExecutor, []( const Result<ClipboardData, ReadError>& data ) {
					if ( !data ) {
						std::printf( "read error=%d\n", static_cast<int>( data.error() ) );
						return;
					}
					Uint32 checksum = 1;
					for ( const auto byte : data.value() )
						checksum = checksum * 31 + byte;
					std::printf( "read bytes=%zu checksum=%u\n", data.value().size(), checksum );
				} );
		} else if ( name == "cancel" ) {
			mCancellation.cancel();
		} else if ( name == "publish" ) {
			std::string text;
			arguments >> std::ws;
			std::getline( arguments, text );
			publish( selection, std::move( text ) );
		} else if ( name == "publish-size" ) {
			size_t size = 0;
			arguments >> size;
			publish( selection, std::string( size, 'x' ) );
		} else if ( name == "stop" ) {
			mObserver.stop();
			std::puts( "observer stopped" );
		} else {
			std::puts( "unknown command" );
		}
	}

	void publish( Selection selection, std::string text ) {
		(void)mObserver.publishText( selection, std::move( text ) )
			.then( mExecutor, []( const Result<Uint64, PublishError>& result ) {
				if ( result )
					std::printf( "publish generation=%llu\n",
								 static_cast<unsigned long long>( result.value() ) );
				else
					std::printf( "publish error=%d\n", static_cast<int>( result.error() ) );
			} );
	}

	QueuedExecutor mExecutor;
	Uint64 mGenerations[2]{};
	Offer mOffer{};
	CancellationSource mCancellation;
	bool mRunning{ true };
	Observer mObserver;
};

} // namespace

int main() {
	std::setvbuf( stdout, nullptr, _IONBF, 0 );
	return Driver().run();
}
