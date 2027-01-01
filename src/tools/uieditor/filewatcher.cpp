#include "filewatcher.hpp"

#include <algorithm>
#include <atomic>
#include <eepp/core/containers.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <efsw/efsw.hpp>
#include <mutex>

using namespace EE;
using namespace EE::System;

namespace uieditor {

struct FileWatcher::Impl : efsw::FileWatchListener {
	struct Path {
		std::string file;
		bool directory{ false };
	};
	struct Listener {
		SmallVector<Path, 4> paths;
		FileChanged callback;
		std::atomic<bool> active{ true };
	};
	std::unique_ptr<efsw::FileWatcher> watcher;
	std::mutex mutex;
	UnorderedMap<Uint64, std::shared_ptr<Listener>> listeners;
	UnorderedMap<std::string, efsw::WatchID> watches;
	Uint64 nextId{ 0 };

	Impl( bool polling, unsigned int frequency ) :
		watcher( std::make_unique<efsw::FileWatcher>( polling, frequency ) ) {}

	~Impl() {
		// Stop and join efsw while its listener and callback state still exist.
		watcher.reset();
	}

	void updateWatches() {
		SmallVector<std::string, 8> folders;
		{
			std::lock_guard<std::mutex> lock( mutex );
			for ( const auto& listener : listeners ) {
				for ( const auto& path : listener.second->paths ) {
					auto folder =
						path.directory ? path.file : FileSystem::fileRemoveFileName( path.file );
					if ( std::find( folders.begin(), folders.end(), folder ) == folders.end() )
						folders.emplace_back( std::move( folder ) );
				}
			}
		}
		// Do not hold our mutex across backend calls: efsw invokes us while holding its watch lock.
		for ( auto it = watches.begin(); it != watches.end(); ) {
			if ( std::find( folders.begin(), folders.end(), it->first ) == folders.end() ) {
				watcher->removeWatch( it->second );
				it = watches.erase( it );
			} else {
				++it;
			}
		}
		for ( auto& folder : folders ) {
			if ( watches.find( folder ) == watches.end() ) {
				auto id = watcher->addWatch( folder, this );
				if ( id > 0 ) {
					watches.emplace( std::move( folder ), id );
				} else {
					Log::warning( "Design preview couldn't watch %s: %s", folder.c_str(),
								  efsw::Errors::Log::getLastErrorLog().c_str() );
				}
			}
		}
		if ( !watches.empty() )
			watcher->watch();
	}

	void emit( const std::string& dir, const std::string& name ) {
		SmallVector<std::shared_ptr<Listener>, 4> callbacks;
		{
			std::lock_guard<std::mutex> lock( mutex );
			for ( const auto& listener : listeners ) {
				for ( const auto& path : listener.second->paths ) {
					const bool match =
						path.directory
							? path.file == dir
							: path.file.size() == dir.size() + name.size() &&
								  path.file.compare( 0, dir.size(), dir ) == 0 &&
								  path.file.compare( dir.size(), name.size(), name ) == 0;
					if ( match ) {
						callbacks.push_back( listener.second );
						break;
					}
				}
			}
		}
		if ( callbacks.empty() )
			return;
		const URI file = URI::fromFSPath( dir + name );
		// Call outside the subscription lock. Controllers capture only weak thread-safe mailboxes.
		for ( const auto& listener : callbacks ) {
			if ( listener->active.load( std::memory_order_acquire ) )
				listener->callback( file );
		}
	}

	void handleFileAction( efsw::WatchID, const std::string& dir, const std::string& name,
						   efsw::Action action, const std::string& oldName ) override {
		if ( action != efsw::Actions::Modified && action != efsw::Actions::Add &&
			 action != efsw::Actions::Moved && action != efsw::Actions::Delete )
			return;
		emit( dir, name );
		if ( action == efsw::Actions::Moved && !oldName.empty() )
			emit( dir, oldName );
	}
};

FileWatcher::FileWatcher( bool polling, unsigned int frequency ) :
	mImpl( std::make_shared<Impl>( polling, frequency ) ) {}

FileWatcher::~FileWatcher() = default;

FileWatcher::Disconnect FileWatcher::subscribe( const WatchList& paths, FileChanged callback ) {
	auto listener = std::make_shared<Impl::Listener>();
	listener->callback = std::move( callback );
	for ( const auto& uri : paths ) {
		if ( uri.getScheme() != "file" )
			continue;
		auto path = uri.getFSPath();
		const bool directory = FileSystem::isDirectory( path ) ||
							   ( !path.empty() && ( path.back() == '/' || path.back() == '\\' ) );
		if ( directory )
			FileSystem::dirAddSlashAtEnd( path );
		listener->paths.push_back( { std::move( path ), directory } );
	}
	const Uint64 id = ++mImpl->nextId;
	{
		std::lock_guard<std::mutex> lock( mImpl->mutex );
		mImpl->listeners.emplace( id, std::move( listener ) );
	}
	mImpl->updateWatches();
	return [impl = mImpl, id] {
		{
			std::lock_guard<std::mutex> lock( impl->mutex );
			auto it = impl->listeners.find( id );
			if ( it == impl->listeners.end() )
				return;
			it->second->active.store( false, std::memory_order_release );
			impl->listeners.erase( it );
		}
		impl->updateWatches();
	};
}

} // namespace uieditor
