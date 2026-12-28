#include <eepp/clipboard.hpp>

#include <condition_variable>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

/** Runs the observer as run-wayland.py and run-native.py tell it to, with one command per line. It
 * prints sizes and checksums instead of contents. */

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
		} else if ( name == "publish-formats" ) {
			// Pairs of a format and its text, after the text of the content.
			Content content;
			std::string format, data;
			arguments >> data;
			if ( data != "-" )
				content.text = data;
			while ( arguments >> format >> data )
				content.formats.push_back( { format, ClipboardData( data.begin(), data.end() ) } );
			publish( selection, std::move( content ) );
		} else if ( name == "publish-hex" ) {
			// Pairs of a format and its bytes. The name "text" is for the text of the content.
			Content content;
			std::string format, data;
			while ( arguments >> format >> data ) {
				const auto bytes = fromHex( data );
				if ( format == "text" )
					content.text.emplace( bytes.begin(), bytes.end() );
				else
					content.formats.push_back( { format, bytes } );
			}
			publish( selection, std::move( content ) );
		} else if ( name == "stop" ) {
			mObserver.stop();
			std::puts( "observer stopped" );
		} else {
			std::puts( "unknown command" );
		}
	}

	/** A dash is for no bytes. */
	static ClipboardData fromHex( const std::string& text ) {
		ClipboardData bytes;
		for ( size_t i = 0; i + 1 < text.size(); i += 2 )
			bytes.push_back( static_cast<Uint8>( std::stoi( text.substr( i, 2 ), nullptr, 16 ) ) );
		return bytes;
	}

	void publish( Selection selection, std::string text ) {
		publish( selection, Content{ std::move( text ), {} } );
	}

	void publish( Selection selection, Content content ) {
		(void)mObserver.publish( selection, std::move( content ) )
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

// Keep the native console entry point when config.hpp renames main to SDL_main under MSVC.
#ifdef main
#undef main
#endif

int main() {
	std::setvbuf( stdout, nullptr, _IONBF, 0 );
	return Driver().run();
}
