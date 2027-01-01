#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <eepp/core/small_vector.hpp>
#include <eepp/network/http.hpp>
#include <eepp/network/http/httpstreamchunked.hpp>
#include <eepp/network/socketselector.hpp>
#include <eepp/network/ssl/sslsocket.hpp>
#include <eepp/network/tcpsocket.hpp>
#include <eepp/network/uri.hpp>
#include <eepp/system/compression.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/iostream.hpp>
#include <eepp/system/iostreamfile.hpp>
#include <eepp/system/iostreaminflate.hpp>
#include <eepp/system/iostreamstring.hpp>
#include <eepp/system/lock.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/monotonicclock.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/thread.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/system/time.hpp>
#include <iostream>
#include <limits>
#include <list>
#include <optional>
#include <sstream>
#include <thread>

#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
#include <emscripten.h>
#endif

using namespace EE::System;

using namespace EE::Network::SSL;
using namespace EE::Network::Private;

namespace EE { namespace Network {

class Http::AsyncRequest : public Thread {
  public:
	static std::atomic<Uint64> IdCounter;

	AsyncRequest( Uint64 id, Http* http, const AsyncResponseCallback& cb, Http::Request request,
				  Time timeout, bool fromLocalPool );

	AsyncRequest( Uint64 id, Http* http, const AsyncResponseCallback& cb, Http::Request request,
				  IOStream& writeTo, Time timeout, bool fromLocalPool );

	AsyncRequest( Uint64 id, Http* http, const AsyncResponseCallback& cb, Http::Request request,
				  std::string writePath, Time timeout, bool fromLocalPool );

	~AsyncRequest();

	void run();

	/** Performs the request, using a connection the pool already granted, if any. */
	void execute( ConnectionLease* granted );

	Uint64 id() const { return mId; }

	void cancel( bool resetCancelCallback = false );

	static AsyncRequest* current();

	bool fromLocalPool() const { return mFromLocalPool; }

  protected:
	friend class Http;
	Uint64 mId{ 0 };
	Http* mHttp;
	std::shared_ptr<Http> mOwner;
	AsyncResponseCallback mCb;
	Http::Request mRequest;
	Time mTimeout;
	bool mStreamed;
	bool mStreamOwned;
	bool mFromLocalPool;
	IOStream* mStream;
	// The pool generation this request was created under; see cancelAllRequests().
	Uint64 mGeneration;

	static thread_local AsyncRequest* sCurrent;
};

class Http::SharedRequestOperation
	: public std::enable_shared_from_this<Http::SharedRequestOperation> {
  public:
	SharedRequestOperation( Http& http, std::shared_ptr<AsyncRequest> request,
							std::weak_ptr<ThreadPool> threadPool );

	/** An executor that discards this operation without running it returns any granted
	 * connection to the pool. */
	~SharedRequestOperation();

	void run();

	/** Waits in the connection pool's queue, then runs on the executor with its connection. */
	void queue( bool first = false );

  private:
	Http& mHttp;
	std::shared_ptr<Http> mOwner;
	std::shared_ptr<AsyncRequest> mRequest;
	// Never owned: an owning reference could make this operation the executor's last owner.
	std::weak_ptr<ThreadPool> mThreadPool;
	std::unique_ptr<ConnectionLease> mLease;
};

#define PACKET_BUFFER_SIZE ( 16384 )

static std::string sDefaultUserAgent = "Mozilla/5.0 (Linux; x86_64) eepp-network/1.0 "
									   "Chrome/146.0.0.0 AppleWebKit/537.36 Safari/537.36";

namespace {

// How often a request waiting on its socket rechecks cancellation. Well inside the 100 ms Engine
// shutdown allows running requests to drop their sockets.
const Time CancellationCheckInterval = Milliseconds( 25 );

// These limits bound metadata, independently of the size of downloaded resource bodies.
constexpr std::size_t MaxHTTPHeaderBytes = 64 * 1024;
constexpr unsigned MaxInformationalResponses = 32;

bool isRedirectStatus( Http::Response::Status status ) {
	return status == Http::Response::MovedPermanently ||
		   status == Http::Response::MovedTemporarily || status == Http::Response::SeeOther ||
		   status == Http::Response::TemporaryRedirect ||
		   status == Http::Response::PermanentRedirect;
}

std::string originKey( const URI& uri ) {
	return String::toLower( uri.getScheme() ) + "://" + String::toLower( uri.getHost() ) + ":" +
		   String::toString( uri.getPort() );
}

std::string transportKey( const URI& uri, const URI& proxy ) {
	return originKey( uri ) + "\n" +
		   ( proxy.empty() ? "" : originKey( proxy ) + "\n" + proxy.getUserInfo() );
}

class DiscardStream : public IOStreamString {
  public:
	ios_size write( const char*, ios_size size ) { return size; }
};

bool hasToken( std::string_view value, std::string_view token ) {
	while ( !value.empty() ) {
		const auto comma = value.find( ',' );
		const auto part = String::trim( value.substr( 0, comma ) );
		if ( part.size() == token.size() &&
			 std::equal( part.begin(), part.end(), token.begin(),
						 []( unsigned char a, char b ) { return std::tolower( a ) == b; } ) )
			return true;
		if ( comma == std::string_view::npos )
			break;
		value.remove_prefix( comma + 1 );
	}
	return false;
}

bool parseContentLength( std::string_view value, Uint64& length ) {
	bool first = true;
	do {
		const auto comma = value.find( ',' );
		const auto part = String::trim( value.substr( 0, comma ) );
		Uint64 parsed = 0;
		auto result = std::from_chars( part.data(), part.data() + part.size(), parsed );
		if ( part.empty() || result.ec != std::errc() || result.ptr != part.data() + part.size() ||
			 ( !first && parsed != length ) )
			return false;
		length = parsed;
		first = false;
		if ( comma == std::string_view::npos )
			return true;
		value.remove_prefix( comma + 1 );
	} while ( !value.empty() );
	return false;
}

// Servers close idle connections whenever they choose (Apache's default keep-alive timeout is 5 s),
// so by the time a connection is reused its FIN, RST, or stray bytes are usually already readable.
// A nonblocking read finds them without waiting. Any data at all is invalid: no request is in
// flight on an idle connection. For TLS this also consumes post-handshake records such as session
// tickets, which leave a healthy connection reporting NotReady.
bool isIdleConnectionUsable( TcpSocket& socket ) {
	socket.setBlocking( false );
	char byte;
	std::size_t count = 0;
	const auto status = socket.receive( &byte, sizeof( byte ), count );
	return status == Socket::NotReady || ( status == Socket::Done && count == 0 );
}

} // namespace

/** Process-wide budget of open connection sockets, shared by every ConnectionPool, and the service
 * thread that closes idle connections when they expire and delivers async connection grants.
 * Sockets, not reserved slots, are counted: file descriptors are what is scarce, and slots
 * reserved for queued work hold none.
 *
 * Intentionally never destroyed: its service thread must not be joined during static destruction
 * (on Windows that runs under the loader lock), and pools may outlive other statics. */
struct Http::ConnectionBudget {
	static ConnectionBudget& instance();

	void setLimit( std::size_t count ) {
		mLimit.store( std::max<std::size_t>( 1, count ), std::memory_order_release );
		wake();
	}

	std::size_t getLimit() const { return mLimit.load( std::memory_order_acquire ); }

	void registerPool( const std::shared_ptr<ConnectionPool>& pool );

	void setWaitHook( std::function<void()> hook, Time recheckInterval ) {
		std::lock_guard<std::mutex> lock( mMutex );
		mWaitRecheckInterval =
			hook ? std::max( Microseconds( 1 ), recheckInterval ) : Milliseconds( 250 );
		mWaitHook = std::move( hook );
	}

	/** Takes one socket from the budget for a running request, which already holds its slot.
	 * When the budget is spent, closes the least recently used idle socket of any pool, then a
	 * socket held for queued work that has not started; it waits only while every socket is in
	 * active use, and those requests make progress. */
	template <class Abandoned>
	bool acquire( Abandoned abandoned, std::optional<MonotonicClock::TimePoint> deadline ) {
		for ( ;; ) {
			Uint64 changes;
			{
				std::lock_guard<std::mutex> lock( mMutex );
				changes = mChanges;
			}
			if ( tryAcquire() )
				return true;
			if ( reclaimOne() )
				continue;
			std::unique_lock<std::mutex> lock( mMutex );
			// A socket closed or became idle (reclaimable) after this pass started: retry it.
			if ( mOpen.load( std::memory_order_acquire ) < getLimit() || mChanges != changes )
				continue;
			// Cancellation through Http wakes this wait; a Request copy cancelled directly cannot,
			// so it is rechecked at a coarse interval.
			if ( mWaitHook )
				mWaitHook();
			auto wakeAt = MonotonicClock::now() + mWaitRecheckInterval;
			if ( deadline && *deadline < wakeAt )
				wakeAt = *deadline;
			mReleased.wait_for( lock, ( wakeAt - MonotonicClock::now() ).toChrono(), [&] {
				return mChanges != changes || mOpen.load( std::memory_order_acquire ) < getLimit();
			} );
			lock.unlock();
			if ( abandoned() || ( deadline && MonotonicClock::now() >= *deadline ) )
				return false;
		}
	}

	void release() {
		mOpen.fetch_sub( 1, std::memory_order_acq_rel );
		wake();
	}

	/** Wakes budget waiters so they observe a closed or newly idle (reclaimable) socket, a
	 * cancellation, a closed pool, or a new limit. Counting changes under the mutex orders each
	 * one before any waiter's check-then-wait. */
	void wake() {
		{
			std::lock_guard<std::mutex> lock( mMutex );
			++mChanges;
		}
		mReleased.notify_all();
	}

	/** Runs a task on the pool service thread, outside every pool and executor lock. */
	void post( std::function<void()> task );

	/** Cancels every request in every pool and closes their idle connections. */
	void cancelAll();

	/** @return True once no pooled socket is open, waiting at most until the deadline. */
	bool waitUntilClosed( MonotonicClock::TimePoint deadline ) {
		std::unique_lock<std::mutex> lock( mMutex );
		return mReleased.wait_for( lock, ( deadline - MonotonicClock::now() ).toChrono(), [this] {
			return mOpen.load( std::memory_order_acquire ) == 0;
		} );
	}

	/** Arranges for the background timer to expire idle connections no later than when. */
	void scheduleExpiry( MonotonicClock::TimePoint when );

  private:
	bool tryAcquire() {
		std::size_t open = mOpen.load( std::memory_order_acquire );
		while ( open < getLimit() ) {
			if ( mOpen.compare_exchange_weak( open, open + 1, std::memory_order_acq_rel ) )
				return true;
		}
		return false;
	}

	bool reclaimOne();

	std::vector<std::shared_ptr<ConnectionPool>> livePools();

	void startServiceThread();

	void serviceLoop();

	std::mutex mMutex;
	std::condition_variable mReleased;
	std::condition_variable mServiceCondition;
	std::vector<std::weak_ptr<ConnectionPool>> mPools;
	std::vector<std::function<void()>> mTasks;
	std::optional<MonotonicClock::TimePoint> mNextExpiry;
	std::thread mServiceThread;
	std::function<void()> mWaitHook;
	Time mWaitRecheckInterval{ Milliseconds( 250 ) };
	Uint64 mChanges{ 0 };
	std::atomic<std::size_t> mOpen{ 0 };
	std::atomic<std::size_t> mLimit{ 256 };
};

struct Http::PooledConnection {
	std::unique_ptr<TcpSocket> socket;
	SocketSelector selector;
	std::string key;
	MonotonicClock::TimePoint lastUsed;
	// The lease of queued work this slot is reserved for, until that work starts running.
	ConnectionLease* parked{ nullptr };
	bool busy{ true };
	bool validateCertificate{ true };
	bool validateHostname{ true };

	~PooledConnection() { resetSocket(); }

	/** Installs a socket whose place in the process-wide budget was already acquired. */
	void open( TcpSocket* opened ) {
		resetSocket();
		socket.reset( opened );
	}

	/** Drops the socket but keeps this connection slot, and its place in the pool limits. */
	void resetSocket() {
		if ( !socket )
			return;
		// In particular, an OpenSSL close_notify must not block browser session teardown.
		socket->setBlocking( false );
		selector.clear();
		socket.reset();
		ConnectionBudget::instance().release();
	}
};

/** Exclusive use of one pooled connection slot. The slot returns to the pool when released: idle
 * if the response was fully consumed and the connection may persist, otherwise it is closed. */
struct Http::ConnectionLease {
	ConnectionPool& pool;
	PooledConnection* connection{ nullptr };
	bool reused{ false };
	bool reusable{ false };
	// A running request took this lease's reserved slot before its queued work started.
	bool revoked{ false };

	explicit ConnectionLease( ConnectionPool& pool ) : pool( pool ) {}

	~ConnectionLease() { release(); }

	/** Takes over another lease's connection, e.g. one granted before its request ran. */
	void adopt( ConnectionLease& other ) {
		release();
		connection = other.connection;
		reused = other.reused;
		other.connection = nullptr;
		other.reused = false;
	}

	void release();
};

struct Http::ConnectionPool {
	using Connection = PooledConnection;
	using Lease = ConnectionLease;

	// Sockets are destroyed and grant callbacks run only after the pool mutex is released: TLS
	// teardown and executor scheduling must never run under it.
	using Discarded = SmallVector<std::unique_ptr<Connection>, 8>;
	using GrantCallback = std::function<void( std::unique_ptr<Lease> )>;
	using Granted = std::vector<std::pair<GrantCallback, std::unique_ptr<Lease>>>;

	/** A request waiting for a connection. Blocking waiters receive their lease in place; async
	 * waiters hold no thread and receive it through their callback. Both keep the Http and Request
	 * alive while queued: the caller's frame, or the shared operation owning them. */
	struct Waiter {
		const Http* http;
		const Request* request;
		GrantCallback callback;
		Lease* blocking{ nullptr };
		bool* granted{ nullptr };
	};

	explicit ConnectionPool( ConnectionPoolOptions options = {} ) : options( options ) {
		this->options.maxConnections = std::max<std::size_t>( 1, options.maxConnections );
		this->options.maxConnectionsPerHost =
			std::max<std::size_t>( 1, options.maxConnectionsPerHost );
	}

	/** Blocks until a connection is leased, the request is abandoned, or the deadline passes.
	 * Waiters are served in arrival order per host, so a blocked host never starves another. */
	bool acquire( Lease& lease, const Http& http, const Request& request,
				  std::optional<MonotonicClock::TimePoint> deadline ) {
		Discarded discarded;
		Granted granted;
		bool done = false;
		std::unique_lock<std::mutex> lock( mutex );
		auto self = waiters.insert( waiters.end(), Waiter{ &http, &request, {}, &lease, &done } );
		dispatch( granted, discarded );
		if ( !granted.empty() || !discarded.empty() ) {
			lock.unlock();
			deliver( granted );
			discarded.clear();
			lock.lock();
		}
		while ( !done ) {
			// Cancellation through Http wakes waiters at once. A Request copy cancelled directly
			// cannot reach this pool, so a blocking waiter rechecks it at a coarse interval.
			auto wakeAt = MonotonicClock::now() + Milliseconds( 250 );
			if ( deadline && *deadline < wakeAt )
				wakeAt = *deadline;
			condition.wait_for( lock, ( wakeAt - MonotonicClock::now() ).toChrono() );
			if ( done )
				break;
			if ( deadline && MonotonicClock::now() >= *deadline ) {
				waiters.erase( self );
				return false;
			}
			if ( request.isCancelled() ) {
				waiters.erase( self );
				return false;
			}
		}
		return lease.connection != nullptr;
	}

	/** Queues an async request without blocking. The callback runs exactly once, outside the pool
	 * mutex, possibly on the calling thread; an abandoned request receives an empty lease. */
	void enqueue( const Http& http, const Request& request, GrantCallback callback,
				  bool first = false ) {
		Discarded discarded;
		Granted granted;
		{
			std::lock_guard<std::mutex> lock( mutex );
			Waiter waiter{ &http, &request, std::move( callback ) };
			if ( first )
				waiters.push_front( std::move( waiter ) );
			else
				waiters.push_back( std::move( waiter ) );
			dispatch( granted, discarded );
		}
		deliver( granted );
	}

	/** Called when granted queued work starts running. Returns false if a running request took
	 * its reserved slot meanwhile; the work must then queue again. A reserved slot that was never
	 * connected switches to a connection that became idle while the work was queued, instead of
	 * opening another one. */
	bool activate( Lease& lease ) {
		Discarded discarded;
		Granted granted;
		{
			std::lock_guard<std::mutex> lock( mutex );
			if ( lease.revoked )
				return false;
			Connection* reserved = lease.connection;
			if ( !reserved )
				return true; // Abandoned: the request observes its cancellation.
			reserved->parked = nullptr;
			if ( reserved->socket )
				return true;
			for ( auto& connection : connections ) {
				if ( !connection->busy && connection->key == reserved->key &&
					 connection->validateCertificate == reserved->validateCertificate &&
					 connection->validateHostname == reserved->validateHostname ) {
					connection->busy = true;
					lease.connection = connection.get();
					lease.reused = true;
					erase( reserved, discarded );
					dispatch( granted, discarded );
					break;
				}
			}
		}
		deliver( granted );
		return true;
	}

	static std::shared_ptr<ConnectionPool> create( ConnectionPoolOptions options = {} ) {
		auto pool = std::make_shared<ConnectionPool>( options );
		ConnectionBudget::instance().registerPool( pool );
		return pool;
	}

	/** @return When this pool's least recently used idle socket was last used, if it has one. */
	std::optional<MonotonicClock::TimePoint> oldestIdleSocket() {
		std::lock_guard<std::mutex> lock( mutex );
		std::optional<MonotonicClock::TimePoint> oldest;
		for ( const auto& connection : connections ) {
			if ( !connection->busy && connection->socket &&
				 ( !oldest || connection->lastUsed < *oldest ) )
				oldest = connection->lastUsed;
		}
		return oldest;
	}

	/** Closes one socket to make room in the process-wide budget: the least recently used idle
	 * one or, when takeReserved is set, one held for queued work that has not started. */
	bool closeSocketForBudget( bool takeReserved ) {
		Discarded discarded;
		Granted granted;
		bool closed = false;
		{
			std::lock_guard<std::mutex> lock( mutex );
			Connection* victim = nullptr;
			for ( auto& connection : connections ) {
				// Active connections belong to running requests, which replace their socket
				// without this mutex: only idle or reserved ones may be inspected.
				const bool eligible =
					takeReserved ? connection->parked != nullptr : !connection->busy;
				if ( !eligible || !connection->socket )
					continue;
				if ( takeReserved ) {
					victim = connection.get();
					break;
				}
				if ( !victim || connection->lastUsed < victim->lastUsed )
					victim = connection.get();
			}
			if ( victim ) {
				if ( victim->parked )
					revoke( *victim );
				erase( victim, discarded );
				dispatch( granted, discarded );
				closed = true;
			}
		}
		deliver( granted );
		return closed; // The discarded socket leaves the budget as it is destroyed.
	}

	/** Closes expired idle connections now. @return The next idle expiry, if any remain. */
	std::optional<MonotonicClock::TimePoint> expireIdleNow() {
		Discarded discarded;
		Granted granted;
		std::optional<MonotonicClock::TimePoint> next;
		{
			std::lock_guard<std::mutex> lock( mutex );
			expireIdle( discarded );
			const auto lifetime = options.idleTimeout;
			for ( const auto& connection : connections ) {
				if ( !connection->busy && ( !next || connection->lastUsed + lifetime < *next ) )
					next = connection->lastUsed + lifetime;
			}
			if ( !discarded.empty() )
				dispatch( granted, discarded );
		}
		deliver( granted );
		return next;
	}

	/** Cancels every request queued here, makes requests already running observe cancellation
	 * at their next checkpoint, and closes idle connections. The pool stays usable. */
	void cancelAll() {
		Discarded discarded;
		Granted granted;
		{
			std::lock_guard<std::mutex> lock( mutex );
			generation.fetch_add( 1, std::memory_order_acq_rel );
			for ( auto& waiter : waiters )
				waiter.request->mCancel->store( true, std::memory_order_release );
			for ( auto it = connections.begin(); it != connections.end(); ) {
				if ( !( *it )->busy ) {
					discarded.emplace_back( std::move( *it ) );
					it = connections.erase( it );
				} else {
					++it;
				}
			}
			dispatch( granted, discarded );
		}
		deliver( granted );
	}

	/** Re-evaluates waiters after a cancellation, so cancelled waiters are released at once. */
	void wake() {
		Discarded discarded;
		Granted granted;
		{
			std::lock_guard<std::mutex> lock( mutex );
			dispatch( granted, discarded );
		}
		deliver( granted );
	}

	void closeIdle( bool closePool = false ) {
		Discarded discarded;
		Granted granted;
		{
			std::lock_guard<std::mutex> lock( mutex );
			if ( closePool )
				closed.store( true, std::memory_order_release );
			for ( auto it = connections.begin(); it != connections.end(); ) {
				if ( !( *it )->busy ) {
					discarded.emplace_back( std::move( *it ) );
					it = connections.erase( it );
				} else {
					++it;
				}
			}
			dispatch( granted, discarded );
		}
		deliver( granted );
	}

	std::mutex mutex;
	std::condition_variable condition;
	SmallVector<std::unique_ptr<Connection>, 8> connections;
	std::list<Waiter> waiters;
	ConnectionPoolOptions options;
	std::atomic<bool> closed{ false };
	// Requests started under an older generation were cancelled by cancelAll().
	std::atomic<Uint64> generation{ 1 };

	/** Async grants run on the service thread, never where the lease was released: that can be
	 * inside an executor's own lock (ThreadPool::removeId() destroys queued work under it), and
	 * scheduling there would re-enter that lock. */
	static void deliver( Granted& granted ) {
		for ( auto& entry : granted ) {
			auto grant = std::make_shared<std::pair<GrantCallback, std::unique_ptr<Lease>>>(
				std::move( entry ) );
			ConnectionBudget::instance().post(
				[grant] { grant->first( std::move( grant->second ) ); } );
		}
		granted.clear();
	}

	void erase( Connection* connection, Discarded& discarded ) {
		auto it =
			std::find_if( connections.begin(), connections.end(),
						  [connection]( const auto& item ) { return item.get() == connection; } );
		if ( it != connections.end() ) {
			discarded.emplace_back( std::move( *it ) );
			connections.erase( it );
		}
	}

	bool isAbandoned( const Waiter& waiter ) const {
		return closed.load( std::memory_order_acquire ) || waiter.request->isCancelled() ||
			   waiter.http->mShuttingDown.load( std::memory_order_acquire );
	}

	/** Leases a connection for the waiter if the limits allow it: an idle connection with the same
	 * key and TLS policy, otherwise a new slot, evicting the oldest idle connection when needed.
	 * Only idle sockets are ever expired or evicted; active leases stay stable. */
	bool reserve( const Waiter& waiter, Connection*& leased, bool& reused, Discarded& discarded ) {
		const std::string& key = waiter.http->mConnectionKey;
		const Request& request = *waiter.request;
		// Blocking waiters are running requests or blocking callers. They may take slots reserved
		// for queued work that has not started: otherwise running work could wait forever on
		// reservations queued behind it in the same executor (e.g. a redirect with one worker).
		const bool canTakeReserved = waiter.blocking != nullptr;
		auto matches = [&]( const Connection& connection ) {
			return connection.key == key &&
				   connection.validateCertificate == request.getValidateCertificate() &&
				   connection.validateHostname == request.getValidateHostname();
		};
		for ( ;; ) {
			std::size_t hostCount = 0;
			Connection* reserved = nullptr;
			for ( auto& connection : connections ) {
				if ( connection->key == key )
					++hostCount;
				if ( !matches( *connection ) )
					continue;
				if ( !connection->busy ) {
					connection->busy = true;
					leased = connection.get();
					reused = true;
					return true;
				}
				if ( canTakeReserved && connection->parked && !reserved )
					reserved = connection.get();
			}
			if ( reserved ) {
				revoke( *reserved );
				leased = reserved;
				reused = reserved->socket != nullptr;
				return true;
			}
			if ( connections.size() < options.maxConnections &&
				 hostCount < options.maxConnectionsPerHost ) {
				auto connection = std::make_unique<Connection>();
				connection->key = key;
				connection->validateCertificate = request.getValidateCertificate();
				connection->validateHostname = request.getValidateHostname();
				leased = connection.get();
				reused = false;
				connections.emplace_back( std::move( connection ) );
				return true;
			}
			// At the host limit only this host's idle connections (with another TLS policy) make
			// room; at the global limit any idle connection does. Reserved slots of queued work
			// come last, preferring ones that never connected.
			Connection* oldest = nullptr;
			Connection* reservedSlot = nullptr;
			for ( auto& connection : connections ) {
				if ( hostCount >= options.maxConnectionsPerHost && connection->key != key )
					continue;
				if ( !connection->busy ) {
					if ( !oldest || connection->lastUsed < oldest->lastUsed )
						oldest = connection.get();
				} else if ( canTakeReserved && connection->parked &&
							( !reservedSlot || ( reservedSlot->socket && !connection->socket ) ) ) {
					reservedSlot = connection.get();
				}
			}
			if ( !oldest && reservedSlot ) {
				revoke( *reservedSlot );
				oldest = reservedSlot;
			}
			if ( !oldest )
				return false;
			erase( oldest, discarded );
		}
	}

	static void revoke( Connection& connection ) {
		ConnectionLease& lease = *connection.parked;
		lease.connection = nullptr;
		lease.reused = false;
		lease.revoked = true;
		connection.parked = nullptr;
	}

	void expireIdle( Discarded& discarded ) {
		const auto now = MonotonicClock::now();
		const auto lifetime = options.idleTimeout;
		for ( auto it = connections.begin(); it != connections.end(); ) {
			if ( !( *it )->busy && now - ( *it )->lastUsed >= lifetime ) {
				discarded.emplace_back( std::move( *it ) );
				it = connections.erase( it );
			} else {
				++it;
			}
		}
	}

	/** Serves waiters in arrival order. Called with the mutex held whenever capacity may have
	 * changed: a release, a new waiter, a cancellation, or closing. */
	void dispatch( Granted& granted, Discarded& discarded ) {
		if ( waiters.empty() )
			return;
		expireIdle( discarded );
		bool wakeBlocking = false;
		for ( auto it = waiters.begin(); it != waiters.end(); ) {
			Connection* leased = nullptr;
			bool reused = false;
			// An abandoned waiter receives an empty lease; its request observes the cancellation.
			if ( !isAbandoned( *it ) && !reserve( *it, leased, reused, discarded ) ) {
				++it;
				continue;
			}
			if ( it->blocking ) {
				it->blocking->connection = leased;
				it->blocking->reused = reused;
				*it->granted = true;
				wakeBlocking = true;
			} else {
				auto lease = std::make_unique<Lease>( *this );
				lease->connection = leased;
				lease->reused = reused;
				if ( leased )
					leased->parked = lease.get();
				granted.emplace_back( std::move( it->callback ), std::move( lease ) );
			}
			it = waiters.erase( it );
		}
		if ( wakeBlocking )
			condition.notify_all();
	}
};

Http::ConnectionBudget& Http::ConnectionBudget::instance() {
	static ConnectionBudget* budget = new ConnectionBudget();
	return *budget;
}

void Http::ConnectionBudget::registerPool( const std::shared_ptr<ConnectionPool>& pool ) {
	std::lock_guard<std::mutex> lock( mMutex );
	mPools.erase( std::remove_if( mPools.begin(), mPools.end(),
								  []( const auto& item ) { return item.expired(); } ),
				  mPools.end() );
	mPools.emplace_back( pool );
}

std::vector<std::shared_ptr<Http::ConnectionPool>> Http::ConnectionBudget::livePools() {
	std::vector<std::shared_ptr<ConnectionPool>> live;
	std::lock_guard<std::mutex> lock( mMutex );
	live.reserve( mPools.size() );
	for ( const auto& pool : mPools ) {
		if ( auto locked = pool.lock() )
			live.emplace_back( std::move( locked ) );
	}
	return live;
}

bool Http::ConnectionBudget::reclaimOne() {
	// Pool mutexes are only ever taken one at a time, never with the budget mutex held.
	auto pools = livePools();
	ConnectionPool* oldest = nullptr;
	MonotonicClock::TimePoint oldestUse;
	for ( const auto& pool : pools ) {
		const auto used = pool->oldestIdleSocket();
		if ( used && ( !oldest || *used < oldestUse ) ) {
			oldest = pool.get();
			oldestUse = *used;
		}
	}
	if ( oldest && oldest->closeSocketForBudget( false ) )
		return true;
	for ( const auto& pool : pools ) {
		if ( pool->closeSocketForBudget( true ) )
			return true;
	}
	return false;
}

void Http::ConnectionBudget::cancelAll() {
	for ( const auto& pool : livePools() )
		pool->cancelAll();
	wake();
}

void Http::ConnectionBudget::scheduleExpiry( MonotonicClock::TimePoint when ) {
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	std::lock_guard<std::mutex> lock( mMutex );
	if ( mNextExpiry && *mNextExpiry <= when )
		return;
	mNextExpiry = when;
	startServiceThread();
	mServiceCondition.notify_all();
#else
	(void)when; // Without threads, idle connections expire when connections are requested.
#endif
}

void Http::ConnectionBudget::post( std::function<void()> task ) {
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	{
		std::lock_guard<std::mutex> lock( mMutex );
		mTasks.emplace_back( std::move( task ) );
		startServiceThread();
	}
	mServiceCondition.notify_all();
#else
	task(); // Single-threaded: there is no executor lock to avoid.
#endif
}

void Http::ConnectionBudget::startServiceThread() {
	if ( !mServiceThread.joinable() )
		mServiceThread = std::thread( [this] { serviceLoop(); } );
}

void Http::ConnectionBudget::serviceLoop() {
	std::unique_lock<std::mutex> lock( mMutex );
	for ( ;; ) {
		if ( !mTasks.empty() ) {
			auto tasks = std::move( mTasks );
			mTasks.clear();
			lock.unlock();
			for ( auto& task : tasks )
				task();
			// Captures (operations, leases, executor references) are released here too, unlocked.
			tasks.clear();
			lock.lock();
			continue;
		}
		if ( mNextExpiry && MonotonicClock::now() >= *mNextExpiry ) {
			mNextExpiry.reset();
			lock.unlock();
			std::optional<MonotonicClock::TimePoint> next;
			for ( const auto& pool : livePools() ) {
				const auto expiresAt = pool->expireIdleNow();
				if ( expiresAt && ( !next || *expiresAt < *next ) )
					next = expiresAt;
			}
			lock.lock();
			if ( next && ( !mNextExpiry || *next < *mNextExpiry ) )
				mNextExpiry = next;
			continue;
		}
		if ( mNextExpiry )
			mServiceCondition.wait_for( lock, ( *mNextExpiry - MonotonicClock::now() ).toChrono() );
		else
			mServiceCondition.wait( lock );
	}
}

void Http::ConnectionLease::release() {
	ConnectionPool::Discarded discarded;
	ConnectionPool::Granted granted;
	std::optional<MonotonicClock::TimePoint> expiresAt;
	{
		// A reservation can be revoked concurrently, under this mutex: read it only here.
		std::lock_guard<std::mutex> lock( pool.mutex );
		if ( !connection )
			return;
		connection->parked = nullptr;
		// A slot without a socket never connected (its request was cancelled or abandoned first),
		// so it is not an idle connection.
		if ( reusable && connection->socket && !pool.closed.load( std::memory_order_acquire ) ) {
			connection->busy = false;
			connection->lastUsed = MonotonicClock::now();
			expiresAt = connection->lastUsed + pool.options.idleTimeout;
		} else {
			pool.erase( connection, discarded );
		}
		connection = nullptr;
		reused = false;
		pool.dispatch( granted, discarded );
	}
	ConnectionPool::deliver( granted );
	if ( expiresAt ) {
		// An idle socket is reclaimable: budget waiters elsewhere may now proceed.
		ConnectionBudget::instance().wake();
		ConnectionBudget::instance().scheduleExpiry( *expiresAt );
	}
}

void Http::setDefaultUserAgent( const std::string& userAgent ) {
	sDefaultUserAgent = userAgent;
}

std::string Http::getDefaultUserAgent() {
	return sDefaultUserAgent;
}

std::string Http::Request::statusToString( Http::Request::Status status ) {
	switch ( status ) {
		case Connected:
			return "Connected";
		case Sent:
			return "Sent";
		case HeaderReceived:
			return "HeaderReceived";
		case ContentReceived:
			return "ContentReceived";
		case Redirect:
			return "Redirect";
	}
	return "";
}

Http::Request::Method Http::Request::methodFromString( std::string methodString ) {
	String::toLowerInPlace( methodString );
	if ( "get" == methodString )
		return Method::Get;
	else if ( "head" == methodString )
		return Method::Head;
	else if ( "post" == methodString )
		return Method::Post;
	else if ( "put" == methodString )
		return Method::Put;
	else if ( "delete" == methodString )
		return Method::Delete;
	else if ( "options" == methodString )
		return Method::Options;
	else if ( "patch" == methodString )
		return Method::Patch;
	else if ( "connect" == methodString )
		return Method::Connect;
	else
		return Method::Get;
}

std::string Http::Request::methodToString( const Http::Request::Method& method ) {
	switch ( method ) {
		default:
		case Get:
			return "GET";
		case Head:
			return "HEAD";
		case Post:
			return "POST";
		case Put:
			return "PUT";
		case Delete:
			return "DELETE";
		case Options:
			return "OPTIONS";
		case Patch:
			return "PATCH";
		case Connect:
			return "CONNECT";
	}
}

Http::Request::Request( const std::string& uri, Method method, const std::string& body,
						bool validateCertificate, bool validateHostname, bool followRedirect,
						bool compressedResponse ) :
	mValidateCertificate( validateCertificate ),
	mValidateHostname( validateHostname ),
	mFollowRedirect( followRedirect ),
	mCompressedResponse( compressedResponse ),
	mContinue( false ),
	mCancel( std::make_shared<std::atomic<bool>>( false ) ),
	mMaxRedirections( 10 ) {
	setMethod( method );
	setUri( uri );
	setHttpVersion( 1, 1 );
	setBody( body );
}

void Http::Request::setField( const std::string& field, const std::string& value ) {
	mFields[String::toLower( field )] = value;
}

void Http::Request::setHeader( const std::string& field, const std::string& value ) {
	setField( field, value );
}

void Http::Request::setMethod( Http::Request::Method method ) {
	mMethod = method;
}

void Http::Request::setUri( const std::string& uri ) {
	mUri = uri;

	// Make sure it starts with a '/'
	if ( mUri.empty() || ( mUri[0] != '/' ) )
		mUri.insert( 0, "/" );
}

void Http::Request::setHttpVersion( unsigned int major, unsigned int minor ) {
	mMajorVersion = major;
	mMinorVersion = minor;
}

void Http::Request::setBody( const std::string& body ) {
	mBody = body;
}

void Http::Request::setBody( std::string&& body ) {
	mBody = std::move( body );
}

void Http::Request::appendBody( const std::string& body ) {
	mBody.append( body );
}

void Http::Request::appendBody( std::string&& body ) {
	mBody.append( std::move( body ) );
}

const std::string& Http::Request::getUri() const {
	return mUri;
}

const Http::Request::Method& Http::Request::getMethod() const {
	return mMethod;
}

const bool& Http::Request::getValidateCertificate() const {
	return mValidateCertificate;
}

void Http::Request::setValidateCertificate( bool enable ) {
	mValidateCertificate = enable;
}

const bool& Http::Request::getValidateHostname() const {
	return mValidateHostname;
}

void Http::Request::setValidateHostname( bool enable ) {
	mValidateHostname = enable;
}

const bool& Http::Request::getFollowRedirect() const {
	return mFollowRedirect;
}

void Http::Request::setFollowRedirect( bool follow ) {
	mFollowRedirect = follow;
}

const unsigned int& Http::Request::getMaxRedirects() const {
	return mMaxRedirections;
}

void Http::Request::setMaxRedirects( unsigned int maxRedirects ) {
	mMaxRedirections = maxRedirects;
}

void Http::Request::setProgressCallback( const Http::Request::ProgressCallback& progressCallback ) {
	mProgressCallback = progressCallback;
}

void Http::Request::setCancelCallback( const Http::Request::CancelCallback& cancelCallback ) {
	mCancelCallback = cancelCallback;
}

const Http::Request::ProgressCallback& Http::Request::getProgressCallback() const {
	return mProgressCallback;
}

const Http::Request::CancelCallback& Http::Request::getCancelCallback() const {
	return mCancelCallback;
}

void Http::Request::cancel( bool resetCancelCallback ) {
	mCancel->store( true, std::memory_order_release );
	if ( resetCancelCallback ) {
		setProgressCallback( {} );
		setCancelCallback( {} );
	}
}

bool Http::Request::isCancelled() const {
	return mCancel->load( std::memory_order_acquire );
}

std::string Http::Request::prepareTunnel( const Http& http ) {
	std::ostringstream out;

	setMethod( Connect );

	std::string method = methodToString( mMethod );

	out << method << " " << http.getHostName() << ":" << http.getPort() << " ";
	out << "HTTP/" << mMajorVersion << "." << mMinorVersion << "\r\n";

	setField( "Host", String::format( "%s:%d", http.getHostName().c_str(), http.getPort() ) );
	setField( "Proxy-Connection", "Keep-Alive" );
	setField( "User-Agent", sDefaultUserAgent );

	for ( FieldTable::const_iterator i = mFields.begin(); i != mFields.end(); ++i )
		out << i->first << ": " << i->second << "\r\n";

	out << "\r\n";

	return out.str();
}

void Http::onCancel( const Http::Request& request ) {
	if ( request.getCancelCallback() )
		request.getCancelCallback()( *this, request );
}

bool Http::Request::isVerbose() const {
	return mVerbose;
}

void Http::Request::setVerbose( bool verbose ) {
	mVerbose = verbose;
}

void Http::Request::setContinue( const bool& resume ) {
	mContinue = resume;
}

const bool& Http::Request::isContinue() const {
	return mContinue;
}

const bool& Http::Request::isCompressedResponse() const {
	return mCompressedResponse;
}

void Http::Request::setCompressedResponse( const bool& compressedResponse ) {
	mCompressedResponse = compressedResponse;
}

std::string Http::Request::prepare( const Http& http ) const {
	std::ostringstream out;

	// Convert the method to its string representation
	std::string method = methodToString( mMethod );

	// Write the first line containing the request type
	if ( http.getProxy().empty() || http.isSSL() ) {
		out << method << " " << mUri << " ";
	} else {
		URI uri = http.getURI();
		uri.setPathEtc( mUri );
		out << method << " " << uri.toString() << " ";
	}

	out << "HTTP/" << mMajorVersion << "." << mMinorVersion << "\r\n";

	// Write fields
	for ( FieldTable::const_iterator i = mFields.begin(); i != mFields.end(); ++i ) {
		out << i->first << ": " << i->second << "\r\n";
	}

	// Use an extra \r\n to separate the header from the body
	out << "\r\n";

	// Add the body
	out << mBody;

	return out.str();
}

bool Http::Request::hasField( const std::string& field ) const {
	return mFields.find( String::toLower( field ) ) != mFields.end();
}

const std::string& Http::Request::getField( const std::string& field ) const {
	FieldTable::const_iterator it = mFields.find( String::toLower( field ) );
	if ( it != mFields.end() ) {
		return it->second;
	} else {
		static const std::string empty = "";
		return empty;
	}
}

URI Http::getEnvProxyURI() {
	const char* http_proxy = getenv( "http_proxy" );
	URI proxy;

	if ( NULL == http_proxy )
		http_proxy = getenv( "HTTP_PROXY" );

	if ( NULL != http_proxy ) {
		std::string httpProxy;
		httpProxy = std::string( http_proxy );
		if ( !httpProxy.empty() && httpProxy.find( "://" ) == std::string::npos )
			httpProxy = "http://" + httpProxy;
		proxy = URI( httpProxy );
	}
	return proxy;
}

const char* Http::Response::statusToString( const Http::Response::Status& status ) {
	switch ( status ) {
		// 2xx: success
		case Ok:
			return "OK";
		case Created:
			return "Created";
		case Accepted:
			return "Accepted";
		case NoContent:
			return "No Content";
		case ResetContent:
			return "Reset Content";
		case PartialContent:
			return "Partial Content";

		// 3xx: redirection
		case MultipleChoices:
			return "Multiple Choices";
		case MovedPermanently:
			return "Moved Permanently";
		case MovedTemporarily:
			return "Moved Temporarily";
		case NotModified:
			return "Not Modified";
		case TemporaryRedirect:
			return "Temporary Redirect";
		case PermanentRedirect:
			return "Permanent Redirect";

		// 4xx: client error
		case BadRequest:
			return "BadRequest";
		case Unauthorized:
			return "Unauthorized";
		case Forbidden:
			return "Forbidden";
		case NotFound:
			return "Not Found";
		case RangeNotSatisfiable:
			return "Range Not Satisfiable";

		// 5xx: server error
		case InternalServerError:
			return "Internal Server Error";
		case NotImplemented:
			return "Not Implemented";
		case BadGateway:
			return "Bad Gateway";
		case ServiceNotAvailable:
			return "Service Not Available";
		case GatewayTimeout:
			return "Gateway Timeout";
		case VersionNotSupported:
			return "Version Not Supported";

		// 10xx: Custom codes
		case InvalidResponse:
			return "Invalid Response";
		case ConnectionFailed:
			return "Connection Failed";
		default:
			return "";
	}
}

Http::Response::Status Http::Response::intAsStatus( const int& value ) {
	switch ( value ) {
		case Ok:
		case Created:
		case Accepted:
		case NoContent:
		case ResetContent:
		case PartialContent:
		case MultipleChoices:
		case MovedPermanently:
		case MovedTemporarily:
		case TemporaryRedirect:
		case PermanentRedirect:
		case NotModified:
		case BadRequest:
		case Unauthorized:
		case Forbidden:
		case NotFound:
		case RangeNotSatisfiable:
		case InternalServerError:
		case NotImplemented:
		case BadGateway:
		case ServiceNotAvailable:
		case GatewayTimeout:
		case VersionNotSupported:
		case InvalidResponse:
		case ConnectionFailed:
			return (Status)value;
		default:
			return InternalServerError;
	}
}

Http::Response Http::Response::createFakeResponse( const Http::Response::FieldTable& fields,
												   Http::Response::Status& status,
												   const std::string& body,
												   unsigned int majorVersion,
												   unsigned int minorVersion ) {
	Response response;
	response.mStatus = status;
	response.mBody = body;
	response.mFields = fields;
	response.mMajorVersion = majorVersion;
	response.mMinorVersion = minorVersion;
	return response;
}

Http::Response Http::Response::create( Status status, std::string body, FieldTable fields ) {
	Response response;
	response.mStatus = status;
	response.mBody = std::move( body );
	response.mFields = std::move( fields );
	response.mMajorVersion = 1;
	response.mMinorVersion = 1;
	return response;
}

Http::Response::Response() : mStatus( ConnectionFailed ), mMajorVersion( 0 ), mMinorVersion( 0 ) {}

const Http::Response::FieldTable& Http::Response::getHeaders() const {
	return mFields;
}

Http::Response::FieldTable Http::Response::getHeaders() {
	return mFields;
}

const std::string& Http::Response::getField( const std::string& field ) const {
	FieldTable::const_iterator it = mFields.find( String::toLower( field ) );
	if ( it != mFields.end() ) {
		return it->second;
	} else {
		static const std::string empty = "";
		return empty;
	}
}

bool Http::Response::hasField( const std::string& field ) const {
	return mFields.find( String::toLower( field ) ) != mFields.end();
}

Http::Response::Status Http::Response::getStatus() const {
	return mStatus;
}

bool Http::Response::isOK() const {
	return mStatus >= 200 && mStatus < 300;
}

const char* Http::Response::getStatusDescription() const {
	switch ( mStatus ) {
		// 2xx: success
		case Ok:
			return "Successful";
		case Created:
			return "The resource has successfully been created";
		case Accepted:
			return "The request has been accepted, but will be processed later by the server";
		case NoContent:
			return "The server didn't send any data in return";
		case ResetContent:
			return "The server informs the client that it should clear the view (form) that caused "
				   "the request to be sent";
		case PartialContent:
			return "The server has sent a part of the resource, as a response to a partial GET "
				   "request";

		// 3xx: redirection
		case MultipleChoices:
			return "The requested page can be accessed from several locations";
		case MovedPermanently:
		case PermanentRedirect:
			return "The requested page has permanently moved to a new location";
		case MovedTemporarily:
		case TemporaryRedirect:
			return "The requested page has temporarily moved to a new location";
		case NotModified:
			return "For conditional requests, means the requested page hasn't changed and doesn't "
				   "need to be refreshed";

		// 4xx: client error
		case BadRequest:
			return "The server couldn't understand the request (syntax error)";
		case Unauthorized:
			return "The requested page needs an authentication to be accessed";
		case Forbidden:
			return "The requested page cannot be accessed at all, even with authentication";
		case NotFound:
			return "The requested page doesn't exist";
		case RangeNotSatisfiable:
			return "The server can't satisfy the partial GET request (with a \"Range\" header "
				   "field)";

		// 5xx: server error
		case InternalServerError:
			return "The server encountered an unexpected error";
		case NotImplemented:
			return "The server doesn't implement a requested feature";
		case BadGateway:
			return "The gateway server has received an error from the source server";
		case ServiceNotAvailable:
			return "The server is temporarily unavailable (overloaded, in maintenance, ...)";
		case GatewayTimeout:
			return "The gateway server couldn't receive a response from the source server";
		case VersionNotSupported:
			return "The server doesn't support the requested HTTP version";

		// 10xx: Custom codes
		case InvalidResponse:
			return "Response is not a valid HTTP one";
		case ConnectionFailed:
			return "Connection with server failed";
		default:
			return "Unknown response status";
	}
}

unsigned int Http::Response::getMajorHttpVersion() const {
	return mMajorVersion;
}

unsigned int Http::Response::getMinorHttpVersion() const {
	return mMinorVersion;
}

const std::string& Http::Response::getBody() const {
	return mBody;
}

void Http::Response::parse( const std::string& data ) {
	mFields.clear();
	mBody.clear();
	mStatus = InvalidResponse;
	mMajorVersion = mMinorVersion = 0;
	std::istringstream in( data );
	std::string version;
	int status = 0;
	if ( !( in >> version >> status ) || version.size() != 8 || version.substr( 0, 5 ) != "HTTP/" ||
		 version[5] != '1' || version[6] != '.' || ( version[7] != '0' && version[7] != '1' ) ||
		 status < 100 || status > 599 )
		return;
	mMajorVersion = 1;
	mMinorVersion = version[7] - '0';
	in.ignore( std::numeric_limits<std::streamsize>::max(), '\n' );
	if ( parseFields( in ) )
		mStatus = static_cast<Status>( status );
}

bool Http::Response::parseFields( std::istream& in ) {
	std::string line;
	while ( std::getline( in, line ) ) {
		if ( !line.empty() && line.back() == '\r' )
			line.pop_back();
		if ( line.empty() )
			return true;
		const auto colon = line.find( ':' );
		if ( colon == std::string::npos || colon == 0 )
			return false;
		for ( size_t i = 0; i < colon; ++i ) {
			const unsigned char ch = line[i];
			if ( !std::isalnum( ch ) &&
				 std::string_view( "!#$%&'*+-.^_`|~" ).find( ch ) == std::string_view::npos )
				return false;
		}
		auto value = String::trim( std::string_view( line ).substr( colon + 1 ) );
		for ( const unsigned char ch : value ) {
			if ( ( ch < 32 && ch != '\t' ) || ch == 127 )
				return false;
		}
		std::string field = String::toLower( line.substr( 0, colon ) );
		auto it = mFields.find( field );
		if ( it != mFields.end() ) {
			// RFC 9110 5.3: repeated fields combine into one comma-separated list, except
			// Set-Cookie, whose values may themselves contain commas (Expires dates). Keep each
			// Set-Cookie on its own line; field values cannot contain line breaks.
			it->second += field == "set-cookie" ? '\n' : ',';
			it->second.append( value );
		} else {
			mFields[std::move( field )] = std::string( value );
		}
	}
	return true;
}

static Http::Pool sGlobalHttpPool = Http::Pool();

static std::shared_ptr<ThreadPool> sGlobalThreadPool = nullptr;
static std::mutex sGlobalThreadPoolMutex;

#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
// Callers keep only a weak reference: one taken by a worker could otherwise be the executor's
// last owner and destroy it on that worker. Emscripten requests run on the browser instead.
static std::weak_ptr<ThreadPool> getGlobalThreadPool() {
	std::lock_guard<std::mutex> lock( sGlobalThreadPoolMutex );
	return sGlobalThreadPool;
}
#endif

Http::Response Http::request( const URI& uri, Request::Method method, const Time& timeout,
							  const Http::Request::ProgressCallback& progressCallback,
							  const Http::Request::FieldTable& headers, const std::string& body,
							  const bool& validateCertificate, const URI& proxy ) {
	auto http = sGlobalHttpPool.get( uri, proxy );
	Request request( uri.getPathAndQuery(), method, body, validateCertificate, validateCertificate,
					 true, true );
	request.setProgressCallback( progressCallback );

	for ( const auto& field : headers )
		request.setField( field.first, field.second );

	return http->sendRequest( request, timeout );
}

Http::Response Http::get( const URI& uri, const Time& timeout,
						  const Http::Request::ProgressCallback& progressCallback,
						  const Http::Request::FieldTable& headers, const std::string& body,
						  const bool& validateCertificate, const URI& proxy ) {
	return request( uri, Request::Method::Get, timeout, progressCallback, headers, body,
					validateCertificate, proxy );
}

Http::Response Http::post( const URI& uri, const Time& timeout,
						   const Http::Request::ProgressCallback& progressCallback,
						   const Http::Request::FieldTable& headers, const std::string& body,
						   const bool& validateCertificate, const URI& proxy ) {
	return request( uri, Request::Method::Post, timeout, progressCallback, headers, body,
					validateCertificate, proxy );
}

Uint64 Http::requestAsync( const Http::AsyncResponseCallback& cb, const URI& uri,
						   const Time& timeout, Request::Method method,
						   const Http::Request::ProgressCallback& progressCallback,
						   const Http::Request::FieldTable& headers, const std::string& body,
						   const bool& validateCertificate, const URI& proxy,
						   bool followRedirect ) {
	if ( Log::existsSingleton() && Log::instance()->getLogLevelThreshold() == LogLevel::Debug ) {
		Log::debug( "Http::requestAsync: %s \"%s\"", Request::methodToString( method ),
					uri.toString() );
	}

	auto http = sGlobalHttpPool.get( uri, proxy );
	Request request( uri.getPathAndQuery(), method, body, validateCertificate, validateCertificate,
					 true, true );
	request.setProgressCallback( progressCallback );
	request.setFollowRedirect( followRedirect );

	for ( const auto& field : headers )
		request.setField( field.first, field.second );

	return http->sendAsyncRequest( cb, request, timeout );
}

Uint64 Http::getAsync( const Http::AsyncResponseCallback& cb, const URI& uri, const Time& timeout,
					   const Http::Request::ProgressCallback& progressCallback,
					   const Http::Request::FieldTable& headers, const std::string& body,
					   const bool& validateCertificate, const URI& proxy, bool followRedirect ) {
	return requestAsync( cb, uri, timeout, Request::Method::Get, progressCallback, headers, body,
						 validateCertificate, proxy, followRedirect );
}

Uint64 Http::postAsync( const Http::AsyncResponseCallback& cb, const URI& uri, const Time& timeout,
						const Http::Request::ProgressCallback& progressCallback,
						const Http::Request::FieldTable& headers, const std::string& body,
						const bool& validateCertificate, const URI& proxy, bool followRedirect ) {
	return requestAsync( cb, uri, timeout, Request::Method::Post, progressCallback, headers, body,
						 validateCertificate, proxy, followRedirect );
}

Http::Http() : Http( "" ) {}

Http::Http( const std::string& host, unsigned short port, bool useSSL, URI proxy ) :
	mConnections( ConnectionPool::create() ), mPort( 0 ), mIsSSL( false ) {
	setHost( host, port, useSSL, std::move( proxy ) );
}

Http::Http( std::shared_ptr<ConnectionPool> connections, const URI& host, const URI& proxy ) :
	mConnections( std::move( connections ) ), mPort( 0 ), mIsSSL( false ) {
	setHost( host, proxy );
}

Http::~Http() {
	shutdown();
}

void Http::setHost( const std::string& host, unsigned short port, bool useSSL, URI proxy ) {
	constexpr std::string_view httpsPrefix = "https://";
	constexpr std::string_view httpPrefix = "http://";
	std::string_view name = host;
	if ( String::istartsWith( name, httpsPrefix ) ) {
		name.remove_prefix( httpsPrefix.size() );
		useSSL = true;
	} else if ( String::istartsWith( name, httpPrefix ) ) {
		name.remove_prefix( httpPrefix.size() );
		useSSL = false;
	}
	if ( !name.empty() && name.back() == '/' )
		name.remove_suffix( 1 );
	mHostName = String::toLower( std::string{ name } );
	mIsSSL = useSSL;
	mPort = port ? port : ( useSSL ? 443 : 80 );
	mProxy = std::move( proxy );
	mHost = IpAddress();
	mHostSolved = false;
	mConnectionKey = transportKey( getURI(), mProxy );
}

void Http::setHost( const URI& uri, URI proxy ) {
	setHost( uri.getHost(), uri.getPort(), String::iequals( uri.getScheme(), "https" ),
			 std::move( proxy ) );
}

Http::Response Http::sendRequest( const Http::Request& request, Time timeout ) {
	IOStreamString stream;
	Response response = downloadRequest( request, stream, timeout );
	response.mBody = std::move( stream.getStream() );
	return response;
}

static bool sendProgress( const Http& http, const Http::Request& request,
						  const Http::Response& response, const Http::Request::Status& status,
						  const std::size_t& totalBytes, const std::size_t& currentBytes ) {
	if ( request.isCancelled() )
		return false;
	if ( request.getProgressCallback() )
		return request.getProgressCallback()( http, request, response, status, totalBytes,
											  currentBytes );
	return true;
}

Http::Response Http::downloadRequest( const Http::Request& request, IOStream& writeTo,
									  Time timeout ) {
	return transfer( request, writeTo, timeout, nullptr, false );
}

Http::Response Http::transfer( const Http::Request& request, IOStream& writeTo, Time timeout,
							   ConnectionPool::Lease* granted, bool async,
							   MonotonicClock::TimePoint* clockOrigin, Uint64 generation ) {
	// Async requests carry the generation they were created under; a blocking call starts now.
	if ( !generation )
		generation = mConnections->generation.load( std::memory_order_acquire );
	// A blocking call's timeout bounds the whole call, including any wait for a connection. An
	// async request's clock starts once it holds its first connection: like browsers, requests
	// queued behind a busy origin only wait, and leave the queue when cancelled or closed.
	auto started = MonotonicClock::now();
	bool clockStarted = !async;
	if ( clockOrigin )
		*clockOrigin = started;
	auto remaining = [&]() {
		if ( timeout <= Time::Zero )
			return Time::Zero;
		const auto elapsed = ( MonotonicClock::now() - started ).asMicroseconds();
		return Microseconds( std::max<Int64>( 1, timeout.asMicroseconds() - elapsed ) );
	};
	// Ordinary requests need only the prepared wire-header copy below. Own another Request
	// only when resuming or redirecting actually changes it.
	std::optional<Request> modifiedRequest;
	const Request* currentRequest = &request;
	if ( request.isContinue() && writeTo.getSize() > 0 ) {
		Request head( request );
		head.setContinue( false );
		head.setMethod( Request::Head );
		IOStreamString headBody;
		// The probe uses any granted connection, and its time counts against the same timeout:
		// a blocking call keeps its deadline, and an async request's clock starts when the probe
		// holds its connection.
		auto probeStarted = started;
		auto response = transfer( head, headBody, async ? timeout : remaining(), granted, async,
								  &probeStarted, generation );
		granted = nullptr;
		if ( async ) {
			started = probeStarted;
			clockStarted = true;
		}
		Uint64 length = 0;
		const auto offset = writeTo.getSize();
		modifiedRequest.emplace( request );
		currentRequest = &*modifiedRequest;
		if ( response.isOK() && hasToken( response.getField( "accept-ranges" ), "bytes" ) &&
			 parseContentLength( response.getField( "content-length" ), length ) &&
			 static_cast<Uint64>( offset ) < length ) {
			writeTo.seek( offset );
			modifiedRequest->setField( "Range", "bytes=" + String::toString( offset ) + "-" );
		}
		modifiedRequest->setContinue( false );
	}

	Http* target = this;
	std::unique_ptr<Http> redirected;
	for ( unsigned redirects = 0;; ++redirects ) {
		const Request& current = *currentRequest;
		auto connections = target->mConnections;
		auto cancelled = [&]() {
			if ( connections->closed.load( std::memory_order_acquire ) ||
				 connections->generation.load( std::memory_order_acquire ) != generation ||
				 target->mShuttingDown.load( std::memory_order_acquire ) )
				current.mCancel->store( true, std::memory_order_release );
			return current.isCancelled();
		};
		auto expired = [&]() {
			return timeout > Time::Zero && MonotonicClock::now() - started >= timeout;
		};
		auto progress = [&]( const Response& response, Request::Status status, Uint64 total,
							 Uint64 count ) {
			if ( !sendProgress( *target, current, response, status, total, count ) )
				current.mCancel->store( true, std::memory_order_release );
			return !cancelled();
		};

		// Never wait for a connection while holding one: the previous hop's lease and any retry's
		// lease are released before the next acquisition, so waiters cannot deadlock each other.
		auto acquireUsable = [&]( ConnectionPool::Lease& lease ) {
			if ( granted && granted->connection ) {
				lease.adopt( *granted );
			} else {
				std::optional<MonotonicClock::TimePoint> deadline;
				if ( clockStarted && timeout > Time::Zero )
					deadline = started + timeout;
				if ( !connections->acquire( lease, *target, current, deadline ) )
					return false;
			}
			granted = nullptr;
			if ( !clockStarted ) {
				started = MonotonicClock::now();
				clockStarted = true;
				if ( clockOrigin )
					*clockOrigin = started;
			}
			// Idle connections the server already closed are replaced before use, for every
			// method. The slot stays leased, so the replacement does not queue again.
			if ( lease.reused && !isIdleConnectionUsable( *lease.connection->socket ) ) {
				lease.connection->resetSocket();
				lease.reused = false;
			}
			return true;
		};

		Response response;
		// The server can still close a connection between that check and our request. Retry once,
		// only for safe requests and only before any response bytes have arrived; never replay a
		// form submission.
		for ( unsigned attempt = 0; attempt < 2; ++attempt ) {
			ConnectionPool::Lease lease( *connections );
			if ( cancelled() || expired() || !acquireUsable( lease ) )
				break;
			bool responseBytes = false;
			bool retryable = false;
			auto perform = [&]() -> Response {
				Response received;
				auto invalid = [&]() {
					received.mStatus = Response::InvalidResponse;
					return received;
				};
				auto& connection = *lease.connection;
				const bool tunnel = target->isProxied() && target->mIsSSL;
				if ( !connection.socket ) {
					if ( tunnel && target->mProxy.getScheme() == "https" )
						return received; // Nested TLS to an HTTPS CONNECT proxy is unsupported.
					const bool ssl = target->mIsSSL || ( target->isProxied() &&
														 target->mProxy.getScheme() == "https" );
					if ( ssl && !SSLSocket::isSupported() )
						return received;
					// Every open socket counts against the process-wide budget. This request
					// already holds its slot; it only waits on sockets in active use.
					std::optional<MonotonicClock::TimePoint> deadline;
					if ( timeout > Time::Zero )
						deadline = started + timeout;
					if ( !ConnectionBudget::instance().acquire(
							 [&] { return cancelled() || expired(); }, deadline ) )
						return received;
					connection.open( ssl ? SSLSocket::New( tunnel || !target->isProxied()
															   ? target->mHostName
															   : target->mProxy.getHost(),
														   current.getValidateCertificate(),
														   current.getValidateHostname() )
										 : TcpSocket::New() );
					IpAddress address;
					{
						std::lock_guard<std::mutex> lock( target->mHostMutex );
						if ( !target->mHostSolved ) {
							target->mHost =
								IpAddress( target->isProxied() ? target->mProxy.getHost()
															   : target->mHostName );
							target->mHostSolved = target->mHost.toInteger() != 0;
						}
						address = target->mHost;
					}
					if ( expired() || cancelled() || address.toInteger() == 0 )
						return received;
					const auto port =
						target->isProxied() ? target->mProxy.getPort() : target->mPort;
					// Connect TCP first: timeout options have no effect before a socket handle
					// exists.
					if ( connection.socket->TcpSocket::connect( address, port, remaining() ) !=
						 Socket::Done ) {
						std::lock_guard<std::mutex> lock( target->mHostMutex );
						target->mHostSolved = false;
						return received;
					}
					connection.socket->setSendTimeout( remaining() );
					connection.selector.add( *connection.socket );
					if ( tunnel ) {
						auto* socket = static_cast<SSLSocket*>( connection.socket.get() );
						Request connect;
						if ( current.hasField( "Proxy-Authorization" ) ) {
							connect.setField( "Proxy-Authorization",
											  current.getField( "Proxy-Authorization" ) );
						}
						const std::string wire = connect.prepareTunnel( *target );
						std::size_t sent = 0;
						if ( socket->tcpSend( wire.data(), wire.size(), sent ) != Socket::Done )
							return received;
						socket->setBlocking( false );
						std::string header;
						char buffer[1024];
						while ( header.find( "\r\n\r\n" ) == std::string::npos ) {
							if ( cancelled() || expired() || header.size() > MaxHTTPHeaderBytes )
								return received;
							std::size_t count = 0;
							const auto status =
								socket->tcpReceive( buffer, sizeof( buffer ), count );
							if ( status == Socket::NotReady ) {
								connection.selector.wait(
									timeout > Time::Zero
										? std::min( remaining(), CancellationCheckInterval )
										: CancellationCheckInterval );
								continue;
							}
							if ( status != Socket::Done )
								return received;
							header.append( buffer, count );
						}
						Response connected;
						connected.parse( header );
						if ( !connected.isOK() || header.find( "\r\n\r\n" ) + 4 != header.size() )
							return received;
					}
					if ( ssl ) {
						auto* socket = static_cast<SSLSocket*>( connection.socket.get() );
						socket->setBlocking( true );
						connection.socket->setReceiveTimeout( remaining() );
						if ( socket->sslConnect( address, port, remaining() ) != Socket::Done )
							return received;
					}
				}
				auto& socket = *connection.socket;
				socket.setBlocking( true );
				socket.setSendTimeout( remaining() );
				if ( !progress( received, Request::Connected, 0, 0 ) || expired() )
					return received;
				const Request toSend( target->prepareFields( current ) );
				const std::string wire = toSend.prepare( *target );
				if ( current.isVerbose() )
					std::cout << "Request:\n" << wire << std::endl;
				if ( socket.send( wire.data(), wire.size() ) != Socket::Done ) {
					retryable = true;
					return received;
				}
				if ( !progress( received, Request::Sent, 0, 0 ) )
					return received;
				// Read readiness and cancellation use the selector instead of SO_RCVTIMEO:
				// Windows reports receive timeouts as a disconnection, unlike POSIX EAGAIN.
				socket.setBlocking( false );

				std::string pending;
				char buffer[PACKET_BUFFER_SIZE];
				Socket::Status lastStatus = Socket::Done;
				auto readMore = [&]() {
					while ( !cancelled() && !expired() ) {
						std::size_t count = 0;
						lastStatus = socket.receive( buffer, sizeof( buffer ), count );
						if ( lastStatus == Socket::NotReady ||
							 ( lastStatus == Socket::Done && count == 0 ) ) {
							connection.selector.wait(
								timeout > Time::Zero
									? std::min( remaining(), CancellationCheckInterval )
									: CancellationCheckInterval );
							continue;
						}
						if ( lastStatus != Socket::Done )
							return false;
						responseBytes = true;
						pending.append( buffer, count );
						return true;
					}
					return false;
				};
				unsigned informationals = 0;
				for ( ;; ) {
					std::size_t end = pending.find( "\r\n\r\n" );
					std::size_t delimiter = 4;
					if ( end == std::string::npos ) {
						end = pending.find( "\n\n" );
						delimiter = 2;
					}
					if ( end == std::string::npos ) {
						if ( pending.size() > MaxHTTPHeaderBytes )
							return invalid();
						if ( !readMore() ) {
							retryable = !responseBytes && lastStatus == Socket::Disconnected;
							return responseBytes ? invalid() : received;
						}
						continue;
					}
					end += delimiter;
					if ( end > MaxHTTPHeaderBytes )
						return invalid();
					received.parse( pending.substr( 0, end ) );
					pending.erase( 0, end );
					if ( received.getStatus() == Response::InvalidResponse )
						return received;
					if ( received.getStatus() >= 200 )
						break;
					if ( received.getStatus() == 101 ||
						 ++informationals > MaxInformationalResponses )
						return invalid();
				}

				const auto status = received.getStatus();
				if ( current.getMethod() == Request::Connect && received.isOK() )
					return invalid(); // Raw upgraded/tunnel streams are not exposed by this API.
				const bool noBody = current.getMethod() == Request::Head ||
									status == Response::NoContent ||
									status == Response::NotModified;
				const bool hasLength = received.hasField( "content-length" );
				Uint64 length = 0;
				if ( hasLength &&
					 !parseContentLength( received.getField( "content-length" ), length ) )
					return invalid();
				const std::string transfer =
					String::toLower( received.getField( "transfer-encoding" ) );
				const bool chunked = !noBody && transfer == "chunked";
				if ( !noBody && !transfer.empty() && ( !chunked || hasLength ) )
					return invalid();
				bool persistent = !hasToken( toSend.getField( "connection" ), "close" ) &&
								  !hasToken( received.getField( "connection" ), "close" ) &&
								  ( received.mMinorVersion == 1 ||
									hasToken( received.getField( "connection" ), "keep-alive" ) ) &&
								  ( toSend.mMinorVersion == 1 ||
									hasToken( toSend.getField( "connection" ), "keep-alive" ) );
				if ( target->isProxied() && !tunnel &&
					 hasToken( received.getField( "proxy-connection" ), "close" ) )
					persistent = false;
				const bool redirect =
					current.getFollowRedirect() && redirects < current.getMaxRedirects() &&
					isRedirectStatus( status ) && !received.getField( "location" ).empty();
				if ( !progress( received, Request::HeaderReceived, length, 0 ) )
					return received;

				// Redirect bodies are discarded, but fully framed before another request can use
				// this socket. Their content coding need not be decoded for navigation.
				DiscardStream discard;
				IOStream& destination = redirect ? static_cast<IOStream&>( discard ) : writeTo;
				std::optional<IOStreamInflate> inflate;
				if ( !noBody && !redirect ) {
					const auto encoding =
						String::toLower( received.getField( "content-encoding" ) );
					if ( encoding == "gzip" || encoding == "deflate" || encoding == "br" ) {
						inflate.emplace( destination,
										 encoding == "gzip"
											 ? Compression::MODE_GZIP
											 : ( encoding == "br" ? Compression::MODE_BROTLI
																  : Compression::MODE_DEFLATE ) );
					}
				}
				IOStream& decoded = inflate ? static_cast<IOStream&>( *inflate ) : destination;
				std::optional<HttpStreamChunked> chunks;
				if ( chunked )
					chunks.emplace( decoded );
				IOStream& body = chunks ? static_cast<IOStream&>( *chunks ) : decoded;
				Uint64 count = 0;
				bool complete = false;
				for ( ;; ) {
					if ( cancelled() || expired() )
						return invalid();
					if ( !pending.empty() ) {
						// Bytes beyond the framed message cannot belong to it (no pipelining). Like
						// browsers, keep the message and never reuse the connection, instead of
						// failing a response that is complete.
						std::size_t size = pending.size();
						if ( noBody )
							size = 0;
						else if ( !chunked && hasLength && size > length - count )
							size = static_cast<std::size_t>( length - count );
						if ( size != pending.size() )
							persistent = false;
						const ios_size written = size > 0 ? body.write( pending.data(), size ) : 0;
						if ( chunks && chunks->isComplete() && written >= 0 &&
							 static_cast<std::size_t>( written ) < size ) {
							persistent = false;
						} else if ( written != static_cast<ios_size>( size ) ) {
							return invalid();
						}
						count += written;
						pending.clear();
						if ( written > 0 &&
							 !progress( received, Request::ContentReceived, length, count ) )
							return invalid();
					}
					complete =
						noBody || ( chunks ? chunks->isComplete() : hasLength && count == length );
					if ( complete )
						break;
					if ( !readMore() ) {
						complete = !cancelled() && !expired() &&
								   lastStatus == Socket::Disconnected && !chunked && !hasLength;
						persistent = false;
						break;
					}
				}
				// An empty body has no compressed stream to complete, e.g. Content-Length: 0 with
				// Content-Encoding: gzip.
				if ( !complete || ( inflate && inflate->hasInput() &&
									( inflate->hasError() || !inflate->isComplete() ) ) )
					return invalid();
				if ( chunks && !chunks->getHeaderBuffer().empty() ) {
					Response trailers;
					std::istringstream in( chunks->getHeaderBuffer() );
					if ( !trailers.parseFields( in ) )
						return invalid();
					for ( auto& field : trailers.mFields ) {
						if ( field.first == "content-length" ||
							 field.first == "transfer-encoding" || field.first == "connection" ||
							 field.first == "content-encoding" || field.first == "host" )
							return invalid();
						received.mFields.insert_or_assign( field.first, std::move( field.second ) );
					}
				}
				lease.reusable = persistent && !cancelled();
				return received;
			};
			response = perform();
			if ( !retryable || !lease.reused || responseBytes || cancelled() || expired() ||
				 ( current.getMethod() != Request::Get && current.getMethod() != Request::Head &&
				   current.getMethod() != Request::Options ) )
				break;
		}
		if ( cancelled() ) {
			onCancel( current );
			return response;
		}
		if ( !current.getFollowRedirect() || redirects >= current.getMaxRedirects() ||
			 !isRedirectStatus( response.getStatus() ) || response.getField( "location" ).empty() )
			return response;
		if ( !progress( response, Request::Redirect, 0, 0 ) ) {
			onCancel( current );
			return response;
		}
		URI next = target->getURI();
		next.setPathEtc( current.getUri() );
		next.resolve( response.getField( "location" ) );
		if ( next.getScheme() != "http" && next.getScheme() != "https" ) {
			response.mStatus = Response::InvalidResponse;
			return response;
		}
		const bool sameOrigin = originKey( next ) == originKey( target->getURI() );
		Request nextRequest( current );
		nextRequest.mFields.erase( "host" );
		if ( !sameOrigin ) {
			nextRequest.mFields.erase( "authorization" );
			nextRequest.mFields.erase( "cookie" );
		} else if ( response.hasField( "set-cookie" ) ) {
			// Each Set-Cookie line sets one cookie, replacing any previous value of that name.
			std::string cookies = current.getField( "cookie" );
			String::readBySeparator(
				response.getField( "set-cookie" ),
				[&]( std::string_view setCookie ) {
					std::string_view pair =
						String::trim( setCookie.substr( 0, setCookie.find( ';' ) ) );
					const auto equals = pair.find( '=' );
					if ( equals == std::string_view::npos || equals == 0 )
						return;
					const auto name = pair.substr( 0, equals );
					std::string merged( pair );
					String::readBySeparator(
						cookies,
						[&]( std::string_view part ) {
							part = String::trim( part );
							if ( !part.empty() && part.substr( 0, part.find( '=' ) ) != name ) {
								merged += "; ";
								merged.append( part );
							}
						},
						';' );
					cookies = std::move( merged );
				},
				'\n' );
			if ( !cookies.empty() )
				nextRequest.setField( "Cookie", cookies );
		}
		const auto method =
			Request::getRedirectMethodFromStatus( current.getMethod(), response.getStatus() );
		if ( method != current.getMethod() ) {
			nextRequest.setBody( "" );
			nextRequest.mFields.erase( "content-length" );
			nextRequest.mFields.erase( "content-type" );
		}
		nextRequest.setMethod( method );
		nextRequest.setUri( next.getPathAndQuery() );
		modifiedRequest.emplace( std::move( nextRequest ) );
		currentRequest = &*modifiedRequest;
		if ( !sameOrigin ) {
			auto nextHttp = std::unique_ptr<Http>( new Http( connections, next, target->mProxy ) );
			redirected = std::move( nextHttp );
			target = redirected.get();
		}
	}
}

Http::Request::Method
Http::Request::getRedirectMethodFromStatus( Method requestMethod,
											Response::Status responseStatus ) {
	// 1. 307 and 308 ALWAYS preserve the original method.
	if ( responseStatus == Http::Response::PermanentRedirect ||
		 responseStatus == Http::Response::TemporaryRedirect ) {
		return requestMethod;
	}
	// 2. 303 See Other ALWAYS converts to GET (unless it
	// was a HEAD).
	if ( responseStatus == Http::Response::SeeOther ) {
		return requestMethod == Http::Request::Method::Head ? Http::Request::Method::Head
															: Http::Request::Method::Get;
	}
	// 3. 301 and 302 historically convert POST to GET, but
	// preserve others.
	return requestMethod == Http::Request::Method::Post ? Http::Request::Method::Get
														: requestMethod;
}

Http::Response Http::downloadRequest( const Http::Request& request, std::string writePath,
									  Time timeout ) {
	IOStreamFile file( writePath, request.isContinue() ? "ab+" : "wb+" );
	return downloadRequest( request, file, timeout );
}

void Http::cancelAllRequests() {
	ConnectionBudget::instance().cancelAll();
}

bool Http::waitForConnectionsToClose( Time timeout ) {
	return ConnectionBudget::instance().waitUntilClosed( MonotonicClock::now() +
														 std::max( Time::Zero, timeout ) );
}

void Http::setMaxOpenConnections( std::size_t count ) {
	ConnectionBudget::instance().setLimit( count );
}

std::size_t Http::getMaxOpenConnections() {
	return ConnectionBudget::instance().getLimit();
}

void Http::setConnectionBudgetWaitHook( std::function<void()> hook, Time recheckInterval ) {
	ConnectionBudget::instance().setWaitHook( std::move( hook ), recheckInterval );
}

void Http::setThreadPool( std::shared_ptr<ThreadPool> pool ) {
	std::lock_guard<std::mutex> lock( sGlobalThreadPoolMutex );
	sGlobalThreadPool = pool;
}

std::atomic<Uint64> Http::AsyncRequest::IdCounter = 1;
thread_local Http::AsyncRequest* Http::AsyncRequest::sCurrent = nullptr;

Http::AsyncRequest::AsyncRequest( Uint64 id, Http* http, const Http::AsyncResponseCallback& cb,
								  Http::Request request, Time timeout, bool fromLocalPool ) :
	mId( id ),
	mHttp( http ),
	mOwner( fromLocalPool ? http->weak_from_this().lock() : nullptr ),
	mCb( cb ),
	mRequest( std::move( request ) ),
	mTimeout( timeout ),
	mStreamed( false ),
	mStreamOwned( false ),
	mFromLocalPool( fromLocalPool ),
	mStream( NULL ),
	mGeneration( http->mConnections->generation.load( std::memory_order_acquire ) ) {}

Http::AsyncRequest::AsyncRequest( Uint64 id, Http* http, const Http::AsyncResponseCallback& cb,
								  Http::Request request, IOStream& writeTo, Time timeout,
								  bool fromLocalPool ) :
	mId( id ),
	mHttp( http ),
	mOwner( fromLocalPool ? http->weak_from_this().lock() : nullptr ),
	mCb( cb ),
	mRequest( std::move( request ) ),
	mTimeout( timeout ),
	mStreamed( true ),
	mStreamOwned( false ),
	mFromLocalPool( fromLocalPool ),
	mStream( &writeTo ),
	mGeneration( http->mConnections->generation.load( std::memory_order_acquire ) ) {}

Http::AsyncRequest::AsyncRequest( Uint64 id, Http* http, const Http::AsyncResponseCallback& cb,
								  Http::Request request, std::string writePath, Time timeout,
								  bool fromLocalPool ) :
	mId( id ),
	mHttp( http ),
	mOwner( fromLocalPool ? http->weak_from_this().lock() : nullptr ),
	mCb( cb ),
	mRequest( std::move( request ) ),
	mTimeout( timeout ),
	mStreamed( true ),
	mStreamOwned( true ),
	mFromLocalPool( fromLocalPool ),
	mStream( IOStreamFile::New( writePath, "wb" ) ),
	mGeneration( http->mConnections->generation.load( std::memory_order_acquire ) ) {}

Http::AsyncRequest::~AsyncRequest() {
	if ( mStreamOwned )
		eeSAFE_DELETE( mStream );
}

void Http::AsyncRequest::cancel( bool resetCancelCallback ) {
	mRequest.cancel( resetCancelCallback );
}

void Http::AsyncRequest::run() {
	execute( nullptr );
}

void Http::AsyncRequest::execute( ConnectionLease* granted ) {
	AsyncRequest* previousRequest = sCurrent;
	sCurrent = this;

	Http::Response response;
	if ( mStreamed ) {
		response =
			mHttp->transfer( mRequest, *mStream, mTimeout, granted, true, nullptr, mGeneration );
	} else {
		IOStreamString body;
		response = mHttp->transfer( mRequest, body, mTimeout, granted, true, nullptr, mGeneration );
		response.mBody = std::move( body.getStream() );
	}

	if ( !mRequest.isCancelled() )
		mCb( *mHttp, mRequest, response );

	if ( mStreamed && mStreamOwned ) {
		eeSAFE_DELETE( mStream );
	}

	if ( mFromLocalPool && mHttp->removeAsyncRequest( this ) ) {
		auto me = this;
		sCurrent = previousRequest;
		eeSAFE_DELETE( me );
		return;
	}

	sCurrent = previousRequest;
}

Http::AsyncRequest* Http::AsyncRequest::current() {
	return sCurrent;
}

Http::SharedRequestOperation::SharedRequestOperation( Http& http,
													  std::shared_ptr<AsyncRequest> request,
													  std::weak_ptr<ThreadPool> threadPool ) :
	mHttp( http ),
	mOwner( http.weak_from_this().lock() ),
	mRequest( std::move( request ) ),
	mThreadPool( std::move( threadPool ) ) {}

Http::SharedRequestOperation::~SharedRequestOperation() {
	// Never run: return any granted connection to the pool, idle if it is a healthy one. Whether
	// it still holds one is decided under the pool mutex, as a reservation can be revoked.
	if ( mLease )
		mLease->reusable = true;
	mLease.reset();
	mHttp.completeSharedRequest( mRequest );
}

void Http::SharedRequestOperation::run() {
	if ( mLease && !mHttp.mConnections->activate( *mLease ) ) {
		// A running request took the reserved slot. Wait again, ahead of later arrivals.
		mLease.reset();
		queue( true );
		return;
	}
	mRequest->execute( mLease.get() );
}

void Http::SharedRequestOperation::queue( bool first ) {
	// Wait for a connection in the pool's queue, not in a worker: a request queued behind its
	// origin's limit must not keep other origins' requests from running. The queued waiter
	// retains this operation, and through it the Http and the request.
	auto self = shared_from_this();
	mHttp.mConnections->enqueue(
		mHttp, mRequest->mRequest,
		[self]( std::unique_ptr<ConnectionLease> lease ) {
			self->mLease = std::move( lease );
			// On the service thread. The executor is owned only for this call, so it can never
			// be destroyed by one of its own workers; once gone, this operation is discarded.
			if ( auto executor = self->mThreadPool.lock() )
				executor->run( [self] { self->run(); } );
		},
		first );
}

bool Http::removeAsyncRequest( AsyncRequest* req ) {
	{
		std::lock_guard<std::mutex> lock( mRequestsMutex );
		mCurRequests.erase( req->id() );
	}

	Lock l( mThreadsMutex );
	if ( mShuttingDown.load( std::memory_order_acquire ) )
		return false;
	auto found = std::find( mThreads.begin(), mThreads.end(), req );
	if ( found == mThreads.end() )
		return false;
	mThreads.erase( found );
	return true;
}

bool Http::registerSharedRequest( const std::shared_ptr<AsyncRequest>& request ) {
	std::lock_guard<std::mutex> lock( mRequestsMutex );
	if ( mShuttingDown.load( std::memory_order_acquire ) )
		return false;
	mCurRequests[request->id()] = request.get();
	mSharedRequests[request->id()] = request;
	return true;
}

void Http::completeSharedRequest( const std::shared_ptr<AsyncRequest>& request ) {
	{
		std::lock_guard<std::mutex> lock( mRequestsMutex );
		mCurRequests.erase( request->id() );
		mSharedRequests.erase( request->id() );
	}
	mRequestsComplete.notify_all();
}

bool Http::scheduleSharedRequest( const std::weak_ptr<ThreadPool>& threadPool,
								  const std::shared_ptr<AsyncRequest>& request ) {
	if ( !registerSharedRequest( request ) ) {
		request->cancel();
		return false;
	}

	// The executor is externally owned and may discard queued work. The operation reports
	// completion when the queued function releases it, whether or not run() was called.
	std::make_shared<SharedRequestOperation>( *this, request, threadPool )->queue();
	return true;
}

void Http::shutdown( bool waitForSharedRequests ) {
	std::vector<std::shared_ptr<AsyncRequest>> sharedRequests;
	{
		std::lock_guard<std::mutex> lock( mRequestsMutex );
		mShuttingDown.store( true, std::memory_order_release );
		sharedRequests.reserve( mSharedRequests.size() );
		for ( const auto& [_, request] : mSharedRequests )
			sharedRequests.emplace_back( request );
	}

	for ( const auto& request : sharedRequests )
		request->cancel();
	// Queued requests hold no thread: release them now, so they run, observe the cancellation,
	// and complete.
	mConnections->wake();
	ConnectionBudget::instance().wake();

	std::vector<AsyncRequest*> threads;
	{
		Lock l( mThreadsMutex );
		threads.swap( mThreads );
	}
	for ( auto* thread : threads ) {
		thread->cancel();
		thread->wait();
		{
			std::lock_guard<std::mutex> lock( mRequestsMutex );
			mCurRequests.erase( thread->id() );
		}
		eeDelete( thread );
	}
	if ( !waitForSharedRequests )
		return;

	AsyncRequest* currentRequest = AsyncRequest::current();
	std::unique_lock<std::mutex> lock( mRequestsMutex );
	mRequestsComplete.wait( lock, [this, currentRequest] {
		if ( currentRequest && currentRequest->mHttp == this && !currentRequest->mFromLocalPool ) {
			return mSharedRequests.empty() ||
				   ( mSharedRequests.size() == 1 &&
					 mSharedRequests.begin()->second.get() == currentRequest );
		}
		return mSharedRequests.empty();
	} );
}

Http::Request Http::prepareFields( const Http::Request& request ) {
	Request toSend( request );

	if ( !toSend.hasField( "User-Agent" ) )
		toSend.setField( "User-Agent", sDefaultUserAgent );

	if ( !toSend.hasField( "Accept" ) )
		toSend.setField( "Accept", "*/*" );

	if ( !toSend.hasField( "Host" ) ) {
		toSend.setField(
			"Host",
			mHostName + ( mPort != ( mIsSSL ? 443 : 80 ) ? ":" + String::toString( mPort ) : "" ) );
	}

	if ( !toSend.hasField( "Content-Length" ) && toSend.mBody.size() > 0 ) {
		std::ostringstream out;
		out << toSend.mBody.size();
		toSend.setField( "Content-Length", out.str() );
	}

	if ( ( toSend.mMethod == Request::Post ) && !toSend.hasField( "Content-Type" ) )
		toSend.setField( "Content-Type", "application/x-www-form-urlencoded" );

	if ( mIsSSL && isProxied() ) {
		// Proxy credentials belong to CONNECT, never to the origin inside its TLS tunnel.
		toSend.mFields.erase( "proxy-authorization" );
		toSend.mFields.erase( "proxy-connection" );
	}

	// HTTP/1.1 persistence is the default. Respect an explicit Connection: close request.
	if ( request.isCompressedResponse() )
		toSend.setField( "Accept-Encoding", "gzip, deflate, br" );

	return toSend;
}

void Http::setProxy( const URI& uri ) {
	setHost( mHostName, mPort, mIsSSL, uri );
}

const URI& Http::getProxy() const {
	return mProxy;
}

bool Http::isProxied() const {
	return !mProxy.empty();
}

bool Http::setCancelRequest( Uint64 reqId, bool resetCancelCallback ) {
	{
		std::lock_guard<std::mutex> lock( mRequestsMutex );
		auto found = mCurRequests.find( reqId );
		if ( found == mCurRequests.end() )
			return false;
		found->second->cancel( resetCancelCallback );
	}
	// A queued request holds no thread; release it now so it completes. Outside mRequestsMutex:
	// waking may schedule work that completes requests.
	mConnections->wake();
	ConnectionBudget::instance().wake();
	return true;
}

#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
struct WGetAsyncRequest {
	Http* http;
	// Browser fetches, like native async operations, must retain a shared client after a
	// document partition closes. The closed flag suppresses its late completion.
	std::shared_ptr<Http> owner;
	const std::atomic<bool>* closed;
	Http::Request request;
	Http::AsyncResponseCallback cb;
	IOStream* writeTo{ nullptr };

	bool isCancelled() const {
		return request.isCancelled() || closed->load( std::memory_order_acquire );
	}
};

void emscripten_async_wget2_got_data( unsigned, void* vwget, void* buffer, unsigned bufferSize ) {
	auto wget = std::unique_ptr<WGetAsyncRequest>( static_cast<WGetAsyncRequest*>( vwget ) );
	if ( wget->isCancelled() )
		return;
	Http::Response::Status status = Http::Response::Status::Ok;
	if ( wget->writeTo ) {
		wget->writeTo->write( (const char*)buffer, bufferSize );
		Http::Response response =
			Http::Response::createFakeResponse( Http::Response::FieldTable(), status, "" );
		wget->cb( *wget->http, wget->request, response );
	} else {
		std::string responseBody;
		responseBody.insert( 0, (const char*)buffer, bufferSize );
		Http::Response response = Http::Response::createFakeResponse( Http::Response::FieldTable(),
																	  status, responseBody );
		wget->cb( *wget->http, wget->request, response );
	}
}

void emscripten_async_wget2_got_file( unsigned int, void* vwget, const char* ) {
	auto wget = std::unique_ptr<WGetAsyncRequest>( static_cast<WGetAsyncRequest*>( vwget ) );
	if ( wget->isCancelled() )
		return;
	Http::Response::Status status = Http::Response::Status::Ok;
	Http::Response response =
		Http::Response::createFakeResponse( Http::Response::FieldTable(), status, "" );
	wget->cb( *wget->http, wget->request, response );
}

void emscripten_async_wget2_got_error_data( unsigned, void* vwget, int errorCode,
											const char* errorDescription ) {
	auto wget = std::unique_ptr<WGetAsyncRequest>( static_cast<WGetAsyncRequest*>( vwget ) );
	if ( wget->isCancelled() )
		return;
	std::string responseBody;
	Http::Response::Status status = Http::Response::intAsStatus( errorCode );
	Http::Response response =
		Http::Response::createFakeResponse( Http::Response::FieldTable(), status, responseBody );
	wget->cb( *wget->http, wget->request, response );
}

void emscripten_async_wget2_got_error_file( unsigned int, void* vwget, int errorCode ) {
	auto wget = std::unique_ptr<WGetAsyncRequest>( static_cast<WGetAsyncRequest*>( vwget ) );
	if ( wget->isCancelled() )
		return;
	std::string responseBody;
	Http::Response::Status status = Http::Response::intAsStatus( errorCode );
	Http::Response response =
		Http::Response::createFakeResponse( Http::Response::FieldTable(), status, responseBody );
	wget->cb( *wget->http, wget->request, response );
}
#endif

Uint64 Http::sendAsyncRequest( const Http::AsyncResponseCallback& cb, const Http::Request& request,
							   Time timeout ) {
	Uint64 id = Http::AsyncRequest::IdCounter.fetch_add( 1, std::memory_order_relaxed );
#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	WGetAsyncRequest* wget = new WGetAsyncRequest();
	wget->http = this;
	wget->owner = weak_from_this().lock();
	wget->closed = &mConnections->closed;
	wget->cb = cb;
	wget->request = Http::Request( request );
	emscripten_async_wget2_data( ( getURI().toString() + request.getUri() ).c_str(),
								 Request::methodToString( request.getMethod() ).c_str(),
								 URI( request.getUri() ).getQuery().c_str(), wget, 1,
								 emscripten_async_wget2_got_data,
								 emscripten_async_wget2_got_error_data, NULL );
	return id;
#else
	auto threadPool = getGlobalThreadPool();
	if ( !threadPool.expired() ) {
		auto asyncRequest = std::make_shared<AsyncRequest>( id, this, cb, request, timeout, false );
		scheduleSharedRequest( threadPool, asyncRequest );
		return id;
	}
	AsyncRequest* thread = eeNew( AsyncRequest, ( id, this, cb, request, timeout, true ) );
	{
		Lock threadsLock( mThreadsMutex );
		{
			std::lock_guard<std::mutex> requestsLock( mRequestsMutex );
			if ( mShuttingDown.load( std::memory_order_acquire ) ) {
				eeDelete( thread );
				return id;
			}
			mCurRequests[id] = thread;
		}
		mThreads.push_back( thread );
		thread->launch();
	}
	return id;
#endif
}

Uint64 Http::downloadAsyncRequest( const Http::AsyncResponseCallback& cb,
								   const Http::Request& request, IOStream& writeTo, Time timeout ) {
	Uint64 id = Http::AsyncRequest::IdCounter.fetch_add( 1, std::memory_order_relaxed );
#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	WGetAsyncRequest* wget = new WGetAsyncRequest();
	wget->http = this;
	wget->owner = weak_from_this().lock();
	wget->closed = &mConnections->closed;
	wget->cb = cb;
	wget->writeTo = &writeTo;
	wget->request = Http::Request( request );
	emscripten_async_wget2_data( ( getURI().toString() + request.getUri() ).c_str(),
								 Request::methodToString( request.getMethod() ).c_str(),
								 URI( request.getUri() ).getQuery().c_str(), wget, 1,
								 emscripten_async_wget2_got_data,
								 emscripten_async_wget2_got_error_data, NULL );
	return id;
#else
	auto threadPool = getGlobalThreadPool();
	if ( !threadPool.expired() ) {
		auto asyncRequest =
			std::make_shared<AsyncRequest>( id, this, cb, request, writeTo, timeout, false );
		scheduleSharedRequest( threadPool, asyncRequest );
		return id;
	}
	AsyncRequest* thread = eeNew( AsyncRequest, ( id, this, cb, request, writeTo, timeout, true ) );
	{
		Lock threadsLock( mThreadsMutex );
		{
			std::lock_guard<std::mutex> requestsLock( mRequestsMutex );
			if ( mShuttingDown.load( std::memory_order_acquire ) ) {
				eeDelete( thread );
				return id;
			}
			mCurRequests[id] = thread;
		}
		mThreads.push_back( thread );
		thread->launch();
	}
	return id;
#endif
}

Uint64 Http::downloadAsyncRequest( const Http::AsyncResponseCallback& cb,
								   const Http::Request& request, std::string writePath,
								   Time timeout ) {
	Uint64 id = Http::AsyncRequest::IdCounter.fetch_add( 1, std::memory_order_relaxed );
#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	WGetAsyncRequest* wget = new WGetAsyncRequest();
	wget->http = this;
	wget->owner = weak_from_this().lock();
	wget->closed = &mConnections->closed;
	wget->cb = cb;
	wget->request = Http::Request( request );
	emscripten_async_wget2( ( getURI().toString() + request.getUri() ).c_str(), writePath.c_str(),
							Request::methodToString( request.getMethod() ).c_str(),
							URI( request.getUri() ).getQuery().c_str(), wget,
							emscripten_async_wget2_got_file, emscripten_async_wget2_got_error_file,
							NULL );
#else
	auto threadPool = getGlobalThreadPool();
	if ( !threadPool.expired() ) {
		auto asyncRequest =
			std::make_shared<AsyncRequest>( id, this, cb, request, writePath, timeout, false );
		scheduleSharedRequest( threadPool, asyncRequest );
		return id;
	}
	AsyncRequest* thread =
		eeNew( AsyncRequest, ( id, this, cb, request, writePath, timeout, true ) );
	{
		Lock threadsLock( mThreadsMutex );
		{
			std::lock_guard<std::mutex> requestsLock( mRequestsMutex );
			if ( mShuttingDown.load( std::memory_order_acquire ) ) {
				eeDelete( thread );
				return id;
			}
			mCurRequests[id] = thread;
		}
		mThreads.push_back( thread );
		thread->launch();
	}
#endif
	return id;
}

const IpAddress& Http::getHost() const {
	return mHost;
}

const std::string& Http::getHostName() const {
	return mHostName;
}

const unsigned short& Http::getPort() const {
	return mPort;
}

const bool& Http::isSSL() const {
	return mIsSSL;
}

URI Http::getURI() const {
	return URI(
		String::format( "%s://%s:%d", mIsSSL ? "https" : "http", mHostName.c_str(), mPort ) );
}

Http::Pool& Http::Pool::getGlobal() {
	return sGlobalHttpPool;
}

Http::Pool::Pool() : Pool( ConnectionPoolOptions{} ) {}

Http::Pool::Pool( const ConnectionPoolOptions& options ) :
	mConnections( ConnectionPool::create( options ) ) {}

Http::Pool::~Pool() {
	if ( !mClosed )
		clear();
}

void Http::Pool::clear() {
	decltype( mHttps ) clients;
	std::shared_ptr<ConnectionPool> connections;
	{
		Lock lock( mMutex );
		if ( mClosed )
			return;
		clients.swap( mHttps );
		connections = std::move( mConnections );
		mConnections = ConnectionPool::create( connections->options );
	}
	connections->closeIdle( true );
	// Callbacks may re-enter the client pool. Never join while holding its mutex, and never
	// wait on shared-executor work queued behind the callback doing the clearing.
	AsyncRequest* current = AsyncRequest::current();
	const bool wait = !current || current->fromLocalPool();
	for ( const auto& client : clients )
		client.second->shutdown( wait );
}

void Http::Pool::close() {
	decltype( mHttps ) clients;
	std::shared_ptr<ConnectionPool> connections;
	{
		Lock lock( mMutex );
		mClosed = true;
		clients.swap( mHttps );
		connections = mConnections;
	}
	// Async operations retain their clients in both executor modes. Closing their transport
	// makes queued/running work observe cancellation without joining any worker on the UI thread.
	connections->closeIdle( true );
	ConnectionBudget::instance().wake();
}

void Http::Pool::closeIdleConnections() {
	std::shared_ptr<ConnectionPool> connections;
	{
		Lock lock( mMutex );
		connections = mConnections;
	}
	connections->closeIdle();
}

std::string Http::Pool::getHostKey( const URI& host, const URI& proxy ) {
	return transportKey( host, proxy );
}

bool Http::Pool::exists( const URI& host, const URI& proxy ) {
	Lock lock( mMutex );
	return mHttps.find( getHostKey( host, proxy ) ) != mHttps.end();
}

std::shared_ptr<Http> Http::Pool::get( const URI& host, const URI& proxy ) {
	const std::string key = getHostKey( host, proxy );
	Lock lock( mMutex );
	auto found = mHttps.find( key );
	if ( found != mHttps.end() )
		return found->second;
	// The complete key participates in equality; hash collisions cannot alias origins/proxies.
	// Constructing under the lock also prevents concurrent first requests creating two clients.
	auto client = std::shared_ptr<Http>( new Http( mConnections, host, proxy ) );
	if ( !mClosed )
		mHttps.emplace( key, client );
	return client;
}

static constexpr const char* TWO_HYPHENS = "--";
static constexpr const char* LINE_END = "\r\n";

Http::MultipartEntitiesBuilder::MultipartEntitiesBuilder() :
	MultipartEntitiesBuilder( "eepp-client-boundary-" +
							  String::toString( Sys::getUnixTimestamp() ) ) {}

Http::MultipartEntitiesBuilder::MultipartEntitiesBuilder( const std::string& boundary ) :
	mBoundary( boundary ) {}

std::string Http::MultipartEntitiesBuilder::getContentType() {
	return "multipart/form-data;boundary=" + getBoundary();
}

const std::string& Http::MultipartEntitiesBuilder::getBoundary() const {
	return mBoundary;
}

void Http::MultipartEntitiesBuilder::addParameter( const std::string& name,
												   const std::string& value ) {
	mParams[name] = value;
}

void Http::MultipartEntitiesBuilder::addFile( const std::string& parameterName,
											  const std::string& fileName, IOStream* stream ) {
	auto pair = std::make_pair( fileName, stream );

	mStreamParams[parameterName] = pair;
}

void Http::MultipartEntitiesBuilder::addFile( const std::string& parameterName,
											  const std::string& filePath ) {
	mFileParams[parameterName] = filePath;
}

std::string Http::MultipartEntitiesBuilder::build() {
	std::ostringstream ostream;

	for ( auto& file : mStreamParams ) {
		buildFilePart( ostream, file.second.second, file.first, file.second.first, "" );
	}

	for ( auto& file : mFileParams ) {
		IOStreamFile f( file.second );
		buildFilePart( ostream, &f, file.first, FileSystem::fileNameFromPath( file.second ), "" );
	}

	for ( auto& text : mParams ) {
		buildTextPart( ostream, text.first, text.second );
	}

	ostream << TWO_HYPHENS << getBoundary() << TWO_HYPHENS << LINE_END;

	return ostream.str();
}

void Http::MultipartEntitiesBuilder::buildFilePart( std::ostream& ostream, IOStream* stream,
													const std::string& fieldName,
													const std::string& fileName,
													const std::string& contentType ) {
	size_t initialPos = stream->tell();
	stream->seek( 0 );
	int bytesAvailable = stream->getSize();
	int maxBufferSize = 1024 * 1024;
	int bufferSize = eemin( bytesAvailable, maxBufferSize );
	TScopedBuffer<char> buffer( bufferSize );

	ostream << TWO_HYPHENS << getBoundary() << LINE_END;
	ostream << "Content-Disposition: form-data; name=\"" << fieldName << "\"; filename=\""
			<< fileName << "\"" << LINE_END;
	ostream << "Content-Transfer-Encoding: binary" << LINE_END;
	ostream << "Content-Length: " << bytesAvailable << LINE_END;
	if ( !contentType.empty() ) {
		ostream << "Content-Type: " << contentType << LINE_END;
	}
	ostream << LINE_END;

	// read file and write it into form...
	int bytesRead = stream->read( buffer.get(), bufferSize );

	while ( bytesRead > 0 ) {
		ostream.write( buffer.get(), bufferSize );
		bytesAvailable -= bytesRead;
		bufferSize = eemin( bytesAvailable, maxBufferSize );
		bytesRead = stream->read( buffer.get(), bufferSize );
	}

	ostream << LINE_END;
	stream->seek( initialPos );
}

void Http::MultipartEntitiesBuilder::buildTextPart( std::ostream& ostream,
													const std::string& parameterName,
													const std::string& parameterValue ) {
	ostream << TWO_HYPHENS << getBoundary() << LINE_END;
	ostream << "Content-Disposition: form-data; name=\"" << parameterName << "\"" << LINE_END;
	ostream << "Content-Type: text/plain; charset=UTF-8" << LINE_END;
	ostream << LINE_END;
	ostream << parameterValue;
	ostream << LINE_END;
}

}} // namespace EE::Network
