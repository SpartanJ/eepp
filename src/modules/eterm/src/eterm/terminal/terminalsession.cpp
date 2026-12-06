#include <eterm/terminal/terminalsession.hpp>

#include <eepp/system/color.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/monotonicclock.hpp>
#include <eepp/system/time.hpp>

#include <algorithm>
#include <bitset>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

using namespace EE::System;

namespace eterm { namespace Terminal {

struct TerminalSession::SelectionResponse {
	std::mutex mutex;
	std::condition_variable condition;
	std::string selection;
	bool ready{ false };
};

class TerminalSession::WorkerDisplay final : public ITerminalDisplay {
  public:
	WorkerDisplay( TerminalSession& session, TerminalColorPalette palette ) :
		mSession( session ),
		mInitialPalette( std::move( palette ) ),
		mPalette( mInitialPalette ),
		mGraphics( std::make_shared<TerminalGraphicsPresentation>() ) {
		mMode |= MODE_FOCUSED;
	}

	bool drawBegin( Uint32 columns, Uint32 rows ) {
		const size_t cellCount = static_cast<size_t>( columns ) * rows;
		if ( columns != static_cast<Uint32>( mColumns ) || rows != static_cast<Uint32>( mRows ) ) {
			mColumns = columns;
			mRows = rows;
			mCells.assign( cellCount, TerminalGlyph{} );
			mRowGenerations.assign( rows, mGeneration + 1 );
			mDirtyRows.assign( rows, 1 );
		} else {
			mDirtyRows.assign( rows, 0 );
		}
		mCursorVisible = false;
		return getMode( MODE_VISIBLE );
	}

	void drawLine( Line line, int x1, int y, int x2 ) {
		if ( y < 0 || y >= mRows || x1 < 0 || x2 > mColumns || x1 >= x2 )
			return;
		TerminalGlyph* destination = mCells.data() + static_cast<size_t>( y ) * mColumns + x1;
		std::memcpy( destination, line + x1, static_cast<size_t>( x2 - x1 ) * sizeof( *line ) );
		if ( mEmulator && mEmulator->hasSelection() ) {
			for ( int column = x1; column < x2; ++column ) {
				if ( mEmulator->isSelected( column, y ) )
					mCells[static_cast<size_t>( y ) * mColumns + column].mode |= ATTR_REVERSE;
			}
		}
		mDirtyRows[y] = 1;
		mRowGenerations[y] = mGeneration + 1;
	}

	void drawCursor( int cx, int cy, TerminalGlyph glyph, int, int, TerminalGlyph ) {
		mCursor = { cx, cy };
		mCursorGlyph = glyph;
		mCursorVisible = true;
	}

	void drawGraphics( std::shared_ptr<TerminalGraphicsPresentation> presentation,
					   std::vector<TerminalGraphicsUpdate> updates ) {
		if ( !presentation )
			presentation = std::make_shared<TerminalGraphicsPresentation>();
		presentation->requiredUpdateSequence = mGraphics ? mGraphics->requiredUpdateSequence : 0;
		if ( !updates.empty() && updates.front().type == TerminalGraphicsUpdateType::ResetAll ) {
			mSession.mGraphicsUpdates.replace( std::move( updates ), presentation );
		} else {
			for ( auto& update : updates )
				presentation->requiredUpdateSequence =
					mSession.mGraphicsUpdates.enqueue( std::move( update ) );
		}
		mGraphics = std::move( presentation );
	}

	void drawEnd() {
		const auto pool = mCellPool;
		std::shared_ptr<TerminalSnapshot> snapshot(
			new TerminalSnapshot(), [pool]( TerminalSnapshot* released ) {
				pool->release( std::move( released->cells ), released->generation );
				delete released;
			} );
		snapshot->graphics = mGraphics;
		snapshot->generation = ++mGeneration;
		acquireCells( *snapshot );
		snapshot->dirtyRows = mDirtyRows;
		snapshot->title = mTitle;
		snapshot->lastAppliedScrollCommand = mLastAppliedScrollCommand;
		snapshot->cursor = mCursor;
		snapshot->cursorGlyph = mCursorGlyph;
		snapshot->columns = mColumns;
		snapshot->rows = mRows;
		snapshot->windowMode = mMode;
		snapshot->presentationRate = mPresentationRate;
		snapshot->cursorMode = mCursorMode;
		snapshot->cursorVisible = mCursorVisible;
		if ( mEmulator ) {
			if ( mEmulator->getOsc8HyperlinksEnabled() && mEmulator->hasHyperlinks() ) {
				// Own the mapping alongside the cells: later worker GC/ID reuse cannot change it.
				SmallVector<uint16_t, 16> ids;
				std::bitset<GLYPH_LINK_MAX + 1> seen;
				for ( const auto& glyph : snapshot->cells ) {
					const auto id = glyphLinkId( glyph );
					if ( id != 0 && !seen.test( id ) ) {
						seen.set( id );
						ids.push_back( id );
					}
				}
				std::sort( ids.begin(), ids.end() );
				snapshot->visibleHyperlinks.reserve( ids.size() );
				for ( auto id : ids ) {
					if ( const auto* link = mEmulator->getHyperlink( id ) )
						snapshot->visibleHyperlinks.push_back( { link->uri, id } );
				}
			}
			if ( mEmulator->hasClusters() ) {
				// Like hyperlinks: the snapshot owns its mapping, so later ID reuse cannot change
				// it.
				SmallVector<uint32_t, 16> ids;
				const auto addCluster = [&ids]( const TerminalGlyph& glyph ) {
					if ( isGlyphCluster( glyph ) )
						ids.push_back( glyphClusterId( glyph ) );
				};
				for ( const auto& glyph : snapshot->cells )
					addCluster( glyph );
				addCluster( snapshot->cursorGlyph );
				std::sort( ids.begin(), ids.end() );
				ids.erase( std::unique( ids.begin(), ids.end() ), ids.end() );
				snapshot->visibleClusters.reserve( ids.size() );
				for ( auto id : ids ) {
					if ( const auto* cluster = mEmulator->getCluster( id ) )
						snapshot->visibleClusters.push_back( { *cluster, id } );
				}
			}
			snapshot->historyLength = mEmulator->scrollSize();
			snapshot->scrollPosition = mEmulator->scrollPos();
			snapshot->hasSelection = mEmulator->hasSelection();
			snapshot->selectionMode = mEmulator->getSelectionMode();
			snapshot->cursorSelected =
				snapshot->cursorVisible && mEmulator->isSelected( mCursor.x, mCursor.y );
			if ( snapshot->hasSelection )
				snapshot->selection = mEmulator->getSelection();
			snapshot->altScreen = mEmulator->tisaltscr();
			snapshot->processExited = mEmulator->hasExited();
			snapshot->exitCode = mEmulator->getExitCode();
			snapshot->currentWorkingDirectory = mEmulator->getCurrentWorkingDirectory();
			snapshot->promptState = mEmulator->getPromptState();
			const auto& searchMatches = mEmulator->getSearchMatches();
			snapshot->searchMatchCount = static_cast<Uint32>( searchMatches.size() );
			snapshot->currentSearchMatch = mEmulator->getCurrentSearchMatch();
			snapshot->searchRequestId = mEmulator->getSearchRequestId();
			for ( size_t index = 0; index < searchMatches.size(); ++index ) {
				const auto& match = searchMatches[index];
				for ( Int64 row = match.start.row; row <= match.end.row; ++row ) {
					const int visibleRow =
						static_cast<int>( row ) +
						( match.start.source == TerminalBufferSource::AlternateScreen
							  ? 0
							  : snapshot->scrollPosition );
					if ( visibleRow < 0 || visibleRow >= snapshot->rows )
						continue;
					const int startColumn = row == match.start.row ? match.start.column : 0;
					const int endColumn =
						row == match.end.row ? match.end.column : snapshot->columns - 1;
					snapshot->visibleSearchMatches.push_back(
						{ { startColumn, visibleRow },
						  { endColumn, visibleRow },
						  static_cast<Int32>( index ) == snapshot->currentSearchMatch } );
					for ( int column = std::max( 0, startColumn );
						  column <= std::min( snapshot->columns - 1, endColumn ); ++column ) {
						auto& glyph = snapshot->cells[visibleRow * snapshot->columns + column];
						glyph.mode |= static_cast<Int32>( index ) == snapshot->currentSearchMatch
										  ? ATTR_SEARCH_ACTIVE
										  : ATTR_SEARCH_MATCH;
					}
					// Highlights exist only in these cells: whoever reuses them must rewrite the
					// row.
					mRowGenerations[visibleRow] = snapshot->generation + 1;
				}
			}
			if ( auto* process = mEmulator->getProcess() )
				snapshot->processId = process->pid();
		}
		mSession.publishSnapshot( std::move( snapshot ),
								  mEmulator ? mEmulator->getProgramResume() : nullptr );
	}

	void bell() { mSession.enqueueEvent( { EventType::Bell }, false ); }

	void resetColors() {
		mPalette = mInitialPalette;
		if ( mEmulator )
			mEmulator->notifyColorSchemeChanged();
		Event event{ EventType::Color };
		event.value = -1;
		mSession.enqueueEvent( std::move( event ), false );
	}

	int resetColor( const Uint32& index, const char* name ) {
		Uint32 color = 0;
		bool parsed = false;
		if ( name && String::startsWith( name, "rgb:" ) ) {
			auto components = String::split( std::string( name + 4 ), '/' );
			if ( components.size() == 3 ) {
				char* ends[3]{};
				long rgb[3]{};
				for ( size_t i = 0; i < 3; ++i )
					rgb[i] = std::strtol( components[i].c_str(), &ends[i], 16 );
				if ( ends[0] && ends[1] && ends[2] ) {
					color = Color( rgb[0], rgb[1], rgb[2] ).getValue();
					parsed = true;
				}
			}
		} else if ( name && Color::isColorString( std::string_view{ name }, true ) ) {
			color = Color::fromString( name ).getValue();
			parsed = true;
		} else if ( !name || String::iequals( "default", name ) ) {
			if ( index < mInitialPalette.colors.size() ) {
				color = mInitialPalette.colors[index];
				parsed = true;
			} else if ( index == 256 || index == 257 ) {
				color = mInitialPalette.cursor;
				parsed = true;
			} else if ( index == GLYPH_COLOR_DEFAULT_FG ) {
				color = mInitialPalette.foreground;
				parsed = true;
			} else if ( index == GLYPH_COLOR_DEFAULT_BG ) {
				color = mInitialPalette.background;
				parsed = true;
			}
		}
		if ( !parsed )
			return 1;
		setPaletteColor( index, color );
		if ( mEmulator )
			mEmulator->notifyColorSchemeChanged();
		Event event{ EventType::Color };
		event.data = name ? name : "";
		event.value = static_cast<int>( index );
		mSession.enqueueEvent( std::move( event ), false );
		return 0;
	}

	bool getColor( const Uint32& index, unsigned char* red, unsigned char* green,
				   unsigned char* blue ) {
		Uint32 color = 0;
		if ( index < mPalette.colors.size() )
			color = mPalette.colors[index];
		else if ( index == 256 || index == 257 )
			color = mPalette.cursor;
		else if ( index == GLYPH_COLOR_DEFAULT_FG )
			color = mPalette.foreground;
		else if ( index == GLYPH_COLOR_DEFAULT_BG )
			color = mPalette.background;
		else
			return false;
		*red = ( color >> 24 ) & 0xFF;
		*green = ( color >> 16 ) & 0xFF;
		*blue = ( color >> 8 ) & 0xFF;
		return true;
	}

	void setTitle( const char* title ) {
		mTitle = title ? title : "";
		mSession.enqueueEvent( { EventType::Title, mTitle }, true );
	}

	void setIconTitle( const char* title ) {
		mSession.enqueueEvent( { EventType::IconTitle, title ? title : "" }, true );
	}

	void setClipboard( const char* text ) {
		if ( text )
			mSession.enqueueEvent( { EventType::Clipboard, text }, false );
	}

	void onProcessExit( int exitCode ) {
		Event event{ EventType::ProcessExit };
		event.value = exitCode;
		mSession.enqueueEvent( std::move( event ), false );
	}

	void onProgramStatusChange( std::shared_ptr<const ProgramStatusSnapshot> status ) {
		Event event{ EventType::ProgramStatus };
		event.programStatus = std::move( status );
		mSession.enqueueEvent( std::move( event ), true );
	}

	void setPalette( TerminalColorPalette palette ) {
		mInitialPalette = palette;
		mPalette = std::move( palette );
		if ( mEmulator )
			mEmulator->notifyColorSchemeChanged();
	}

	void setFocused( bool focused ) {
		if ( focused )
			mMode |= MODE_FOCUSED;
		else
			mMode &= ~MODE_FOCUSED;
	}

	void setLastAppliedScrollCommand( Uint64 commandId ) { mLastAppliedScrollCommand = commandId; }

	void setPresentationRate( Uint32 framesPerSecond ) { mPresentationRate = framesPerSecond; }

  private:
	void setPaletteColor( Uint32 index, Uint32 color ) {
		if ( index < mPalette.colors.size() )
			mPalette.colors[index] = color;
		else if ( index == 256 || index == 257 )
			mPalette.cursor = color;
		else if ( index == GLYPH_COLOR_DEFAULT_FG )
			mPalette.foreground = color;
		else if ( index == GLYPH_COLOR_DEFAULT_BG )
			mPalette.background = color;
	}

	TerminalSession& mSession;
	TerminalColorPalette mInitialPalette;
	TerminalColorPalette mPalette;
	/** Cell storage of snapshots nobody holds, kept to copy only what changed since them. */
	struct SnapshotCellPool {
		static constexpr size_t MaxEntries = 4;

		void release( std::vector<TerminalGlyph>&& cells, Uint64 generation ) {
			std::lock_guard<std::mutex> lock( mutex );
			if ( entries.size() == MaxEntries )
				entries.erase( entries.begin() );
			entries.push_back( { std::move( cells ), generation } );
		}

		bool acquire( std::vector<TerminalGlyph>& cells, Uint64& generation ) {
			std::lock_guard<std::mutex> lock( mutex );
			if ( entries.empty() )
				return false;
			cells = std::move( entries.back().cells );
			generation = entries.back().generation;
			entries.pop_back();
			return true;
		}

		struct Entry {
			std::vector<TerminalGlyph> cells;
			Uint64 generation{ 0 };
		};
		std::mutex mutex;
		SmallVector<Entry, MaxEntries> entries;
	};

	void acquireCells( TerminalSnapshot& snapshot ) {
		Uint64 generation = 0;
		if ( !mCellPool->acquire( snapshot.cells, generation ) ||
			 snapshot.cells.size() != mCells.size() ) {
			snapshot.cells = mCells;
			return;
		}
		for ( int row = 0; row < mRows; ++row ) {
			if ( mRowGenerations[row] > generation ) {
				const size_t offset = static_cast<size_t>( row ) * mColumns;
				std::memcpy( snapshot.cells.data() + offset, mCells.data() + offset,
							 mColumns * sizeof( TerminalGlyph ) );
			}
		}
	}

	std::vector<TerminalGlyph> mCells;
	/** The first generation that shows each row as it is now. */
	std::vector<Uint64> mRowGenerations;
	/** Shared with the deleters of snapshots, which can outlive this display. */
	std::shared_ptr<SnapshotCellPool> mCellPool{ std::make_shared<SnapshotCellPool>() };
	std::vector<Uint8> mDirtyRows;
	std::string mTitle;
	std::shared_ptr<const TerminalGraphicsPresentation> mGraphics;
	Uint64 mGeneration{ 0 };
	Uint64 mLastAppliedScrollCommand{ 0 };
	Vector2i mCursor;
	TerminalGlyph mCursorGlyph;
	int mColumns{ 0 };
	int mRows{ 0 };
	Uint32 mPresentationRate{ 60 };
	bool mCursorVisible{ false };
};

std::shared_ptr<TerminalSession> TerminalSession::create( PtyPtr&& pty, ProcPtr&& process,
														  size_t historySize,
														  TerminalColorPalette palette ) {
	return create( std::move( pty ), std::move( process ), historySize, std::move( palette ),
				   TerminalSessionOptions{} );
}

std::shared_ptr<TerminalSession> TerminalSession::create( PtyPtr&& pty, ProcPtr&& process,
														  size_t historySize,
														  TerminalColorPalette palette,
														  TerminalSessionOptions options,
														  std::string programResumeToken ) {
	if ( !pty || !process )
		return nullptr;
	auto session = std::shared_ptr<TerminalSession>(
		new TerminalSession( std::move( pty ), std::move( process ), historySize,
							 std::move( palette ), options, std::move( programResumeToken ) ) );
	session->start();
	return session;
}

TerminalSession::TerminalSession( PtyPtr&& pty, ProcPtr&& process, size_t historySize,
								  TerminalColorPalette palette, TerminalSessionOptions options,
								  std::string programResumeToken ) {
	mWorkerDisplay = std::make_shared<WorkerDisplay>( *this, std::move( palette ) );
	mEmulator = TerminalEmulator::create( std::move( pty ), std::move( process ), mWorkerDisplay,
										  historySize );
	// Establish a complete generation before the session becomes concurrently visible.
	mEmulator->setAllowOsc52ClipboardWrite( options.allowOsc52ClipboardWrite );
	mEmulator->setOsc8HyperlinksEnabled( options.enableOsc8Hyperlinks );
	mEmulator->setGraphemeClusteringEnabled( options.graphemeClustering );
	mEmulator->setHostUIScale( options.hostUIScale );
	mEmulator->setProgramResumeToken( std::move( programResumeToken ) );
	mEmulator->redraw();
#ifdef _WIN32
	mWakeupEvent = CreateEventW( nullptr, FALSE, FALSE, nullptr );
#else
	int descriptors[2];
	if ( ::pipe( descriptors ) == 0 ) {
		for ( int descriptor : descriptors ) {
			::fcntl( descriptor, F_SETFL, ::fcntl( descriptor, F_GETFL ) | O_NONBLOCK );
			::fcntl( descriptor, F_SETFD, ::fcntl( descriptor, F_GETFD ) | FD_CLOEXEC );
		}
		mWakeupRead = descriptors[0];
		mWakeupWrite = descriptors[1];
	}
#endif
}

TerminalSession::~TerminalSession() {
	shutdown();
	// The worker has exited, so nothing waits on or signals the wakeup any more.
#ifdef _WIN32
	if ( mWakeupEvent )
		CloseHandle( mWakeupEvent );
#else
	if ( mWakeupRead >= 0 )
		::close( mWakeupRead );
	if ( mWakeupWrite >= 0 )
		::close( mWakeupWrite );
#endif
}

void TerminalSession::start() {
	mWorker = std::thread( [this] { workerLoop(); } );
}

void TerminalSession::shutdown() {
	std::lock_guard<std::mutex> shutdownLock( mShutdownMutex );
	if ( !mShutdownRequested.exchange( true, std::memory_order_acq_rel ) ) {
		mCommandCondition.notify_all();
		wakeWorker();
	}
	if ( mWorker.joinable() && mWorker.get_id() != std::this_thread::get_id() )
		mWorker.join();
}

bool TerminalSession::enqueue( Command&& command ) {
	{
		std::lock_guard<std::mutex> lock( mCommandMutex );

		if ( mShutdownRequested.load( std::memory_order_relaxed ) )
			return false;

		mCommands.emplace_back( std::move( command ) );
	}

	mCommandCondition.notify_one();
	wakeWorker();
	return true;
}

void TerminalSession::wakeWorker() {
#ifdef _WIN32
	if ( mWakeupEvent )
		SetEvent( mWakeupEvent );
#else
	// One byte per wakeup: the worker clears the flag after draining the pipe and before taking the
	// queue, so a command queued after that clear writes again, and one queued before it is taken.
	// A full pipe already guarantees a wakeup.
	if ( mWakeupWrite >= 0 && !mWakeupPending.exchange( true, std::memory_order_acq_rel ) ) {
		const char byte = 1;
		while ( ::write( mWakeupWrite, &byte, 1 ) < 0 && errno == EINTR ) {
		}
	}
#endif
}

bool TerminalSession::waitForActivity() {
	const std::intptr_t ptyHandle = mEmulator->getPtyWaitHandle();
#ifdef _WIN32
	if ( !mWakeupEvent || ptyHandle == -1 )
		return false;
#else
	if ( mWakeupRead < 0 || ptyHandle < 0 )
		return false;
#endif
	{
		std::lock_guard<std::mutex> lock( mCommandMutex );
		if ( !mCommands.empty() || mShutdownRequested.load( std::memory_order_relaxed ) )
			return true;
	}
	// After a hangup the PTY stays ready forever (Linux may also report it readable, with reads
	// failing). Every wait follows an update() that drained it, so its buffered output has been
	// read: wait for commands and timers only. While the child still runs, its exit is found by
	// polling at the former idle interval (Windows also waits on the process).
	if ( mPtyHangupReported || mEmulator->hasPtyHungUp() )
		mPtyHungUp = true;
	Time wait = mEmulator->getMaximumIdleWait();
	if ( mPtyHungUp && mEmulator->isRunning() )
		wait = eemin( wait, Milliseconds( 8 ) );
	const auto timeout = static_cast<int>( ( wait.asMicroseconds() + 999 ) / 1000 );
#ifdef _WIN32
	HANDLE handles[3];
	DWORD count = 0;
	handles[count++] = mWakeupEvent;
	if ( !mPtyHungUp )
		handles[count++] = reinterpret_cast<HANDLE>( ptyHandle );
	// Signaled once the child exits; no longer offered after update() noticed that.
	if ( const std::intptr_t process = mEmulator->getProcessWaitHandle(); process != -1 )
		handles[count++] = reinterpret_cast<HANDLE>( process );
	WaitForMultipleObjects( count, handles, FALSE, static_cast<DWORD>( timeout ) );
#else
	pollfd descriptors[2] = { { mWakeupRead, POLLIN, 0 },
							  { static_cast<int>( ptyHandle ), POLLIN, 0 } };
	if ( mEmulator->hasPtyPendingWrites() )
		descriptors[1].events |= POLLOUT;
	const nfds_t count = mPtyHungUp ? 1 : 2;
	if ( ::poll( descriptors, count, timeout ) <= 0 )
		return true;
	if ( descriptors[0].revents & POLLIN ) {
		char buffer[64];
		while ( ::read( mWakeupRead, buffer, sizeof( buffer ) ) > 0 ) {
		}
		mWakeupPending.store( false, std::memory_order_release );
	}
	if ( count == 2 && ( descriptors[1].revents & ( POLLHUP | POLLERR | POLLNVAL ) ) )
		mPtyHangupReported = true;
#endif
	return true;
}

void TerminalSession::write( std::string data, bool mayEcho ) {
	enqueue( WriteCommand{ std::move( data ), mayEcho } );
}

void TerminalSession::writeRaw( std::string data ) {
	enqueue( WriteRawCommand{ std::move( data ) } );
}

void TerminalSession::keyEvent( KittyKeyEvent event ) {
	enqueue( KeyCommand{ std::move( event ) } );
}

void TerminalSession::textInput( Uint32 codepoint ) {
	enqueue( TextInputCommand{ codepoint } );
}

void TerminalSession::resize( int columns, int rows ) {
	resize( columns, rows, 0, 0 );
}

void TerminalSession::resize( int columns, int rows, int pixelWidth, int pixelHeight ) {
	enqueue( ResizeCommand{ columns, rows, pixelWidth, pixelHeight } );
}

void TerminalSession::setHostUIScale( Float scale ) {
	enqueue( HostUIScaleCommand{ scale } );
}

void TerminalSession::scrollUp( int amount ) {
	enqueue( ScrollCommand{ amount, -1 } );
}

void TerminalSession::scrollDown( int amount ) {
	enqueue( ScrollCommand{ amount, 1 } );
}

Uint64 TerminalSession::scrollTo( int position ) {
	const Uint64 commandId = mNextScrollCommand.fetch_add( 1, std::memory_order_relaxed ) + 1;

	if ( !enqueue( ScrollCommand{ position, 0, commandId } ) )
		return 0;

	return commandId;
}

void TerminalSession::selectionStart( int column, int row, int snap ) {
	enqueue( SelectionStartCommand{ column, row, snap } );
}

void TerminalSession::selectionExtend( int column, int row, int type, bool done ) {
	enqueue( SelectionExtendCommand{ column, row, type, done } );
}

void TerminalSession::selectionClear() {
	enqueue( SelectionClearCommand{} );
}

void TerminalSession::mouseReport( TerminalMouseEventType type, Vector2i cellPosition,
								   Vector2i pixelPosition, Uint32 flags, Uint32 modifiers ) {
	enqueue( MouseCommand{ type, cellPosition, pixelPosition, flags, modifiers } );
}

void TerminalSession::mouseWheel( Vector2f offset, Vector2i cellPosition, Vector2i pixelPosition,
								  Uint32 modifiers ) {
	enqueue( WheelCommand{ offset, cellPosition, pixelPosition, modifiers } );
}

void TerminalSession::setFocus( bool focus ) {
	enqueue( FocusCommand{ { focus } } );
}

void TerminalSession::setCursorMode( TerminalCursorMode mode ) {
	enqueue( CursorModeCommand{ mode } );
}

void TerminalSession::setColorPalette( TerminalColorPalette palette ) {
	enqueue( PaletteCommand{ std::move( palette ) } );
}

void TerminalSession::setAllowMemoryTrimming( bool allow ) {
	enqueue( AllowTrimCommand{ { allow } } );
}

void TerminalSession::setAllowOsc52ClipboardWrite( bool allow ) {
	enqueue( Osc52PolicyCommand{ { allow } } );
}

void TerminalSession::setOsc8HyperlinksEnabled( bool enabled ) {
	enqueue( Osc8PolicyCommand{ { enabled } } );
}

void TerminalSession::setGraphemeClusteringEnabled( bool enabled ) {
	enqueue( GraphemeClusteringCommand{ { enabled } } );
}

void TerminalSession::setPresentationRate( Uint32 framesPerSecond ) {
	enqueue( PresentationRateCommand{ framesPerSecond } );
}

void TerminalSession::setDataEventsEnabled( bool enabled ) {
	enqueue( DataEventsCommand{ { enabled } } );
}

void TerminalSession::setPromptEventsEnabled( bool enabled ) {
	enqueue( PromptEventsCommand{ { enabled } } );
}

void TerminalSession::reset() {
	enqueue( ResetCommand{} );
}

void TerminalSession::terminate() {
	enqueue( TerminateCommand{} );
}

void TerminalSession::restart( PtyPtr&& pty, ProcPtr&& process, std::string programResumeToken ) {
	if ( !pty || !process ) {
		enqueueEvent( { EventType::RestartFailure, "Invalid PTY or process" }, false );
		return;
	}
	enqueue(
		RestartCommand{ std::move( pty ), std::move( process ), std::move( programResumeToken ) } );
}

void TerminalSession::requestGraphicsResync() {
	enqueue( GraphicsResyncCommand{} );
}

void TerminalSession::setSearchQuery( TerminalSearchQuery query ) {
	mLatestSearchRequest.store( query.requestId, std::memory_order_release );
	enqueue( SearchQueryCommand{ std::move( query ) } );
}

void TerminalSession::navigateSearch( int direction ) {
	enqueue( SearchNavigateCommand{ direction < 0 ? -1 : 1 } );
}

void TerminalSession::clearSearch() {
	mLatestSearchRequest.store( 0, std::memory_order_release );
	enqueue( SearchClearCommand{} );
}

std::shared_ptr<const TerminalSnapshot> TerminalSession::snapshot() const {
	std::lock_guard<std::mutex> lock( mPublishedSnapshotMutex );
	return mPublishedSnapshot;
}

std::optional<std::string> TerminalSession::requestSelection( Time timeout ) {
	if ( mShutdownRequested.load( std::memory_order_acquire ) )
		return std::nullopt;
	auto response = std::make_shared<SelectionResponse>();
	enqueue( SelectionRequestCommand{ response } );
	std::unique_lock<std::mutex> lock( response->mutex );
	if ( !response->condition.wait_for( lock, timeout.toChrono(),
										[&response] { return response->ready; } ) )
		return std::nullopt;
	return std::move( response->selection );
}

std::optional<std::string> TerminalSession::requestSelection( std::chrono::milliseconds timeout ) {
	return requestSelection( Milliseconds( timeout.count() ) );
}

std::vector<TerminalSession::Event> TerminalSession::drainEvents() {
	std::vector<Event> events;
	std::lock_guard<std::mutex> lock( mEventMutex );
	events.reserve( mEvents.size() );
	while ( !mEvents.empty() ) {
		events.emplace_back( std::move( mEvents.front() ) );
		mEvents.pop_front();
	}
	return events;
}

std::vector<TerminalGraphicsUpdate> TerminalSession::drainGraphicsUpdates() {
	auto updates = mGraphicsUpdates.drain();
	// The drain is bounded, and queued updates announce nothing themselves (the SnapshotReady that
	// needs them may be drained already): a drain that took some asks for one more, which takes
	// the rest or finds none.
	if ( !updates.empty() ) {
		std::shared_ptr<const std::function<void()>> notifier;
		{
			std::lock_guard<std::mutex> lock( mEventMutex );
			notifier = mEventNotifier;
		}
		if ( notifier )
			( *notifier )();
	}
	return updates;
}

void TerminalSession::setEventNotifier( std::function<void()> notifier ) {
	std::lock_guard<std::mutex> lock( mEventMutex );
	mEventNotifier =
		notifier ? std::make_shared<const std::function<void()>>( std::move( notifier ) ) : nullptr;
}

void TerminalSession::enqueueEvent( Event event, bool coalescable ) {
	std::shared_ptr<const std::function<void()>> notifier;
	{
		std::lock_guard<std::mutex> lock( mEventMutex );
		if ( coalescable ) {
			for ( auto it = mEvents.rbegin(); it != mEvents.rend(); ++it ) {
				const bool replaceable =
					it->type == EventType::Title || it->type == EventType::IconTitle ||
					it->type == EventType::SnapshotReady || it->type == EventType::ProgramStatus;
				if ( !replaceable )
					break;
				if ( it->type == event.type ) {
					*it = std::move( event );
					return;
				}
			}
		}
		// A non-empty queue was announced already and has not been drained since.
		if ( mEvents.empty() )
			notifier = mEventNotifier;
		mEvents.emplace_back( std::move( event ) );
	}
	// Outside the lock: the notifier may take locks of its own.
	if ( notifier )
		( *notifier )();
}

std::shared_ptr<const ProgramResumeRecord> TerminalSession::programResume() const {
	std::lock_guard<std::mutex> lock( mPublishedSnapshotMutex );
	return mPublishedProgramResume;
}

void TerminalSession::publishSnapshot( std::shared_ptr<const TerminalSnapshot> snapshot,
									   std::shared_ptr<const ProgramResumeRecord> resume ) {
	const Uint64 generation = snapshot->generation;
	{
		std::lock_guard<std::mutex> lock( mPublishedSnapshotMutex );
		mPublishedSnapshot = std::move( snapshot );
		mPublishedProgramResume = std::move( resume );
	}
	Event event{ EventType::SnapshotReady };
	event.generation = generation;
	enqueueEvent( std::move( event ), true );
}

void TerminalSession::workerLoop() {
	auto lastInput = MonotonicClock::now();
	while ( !mShutdownRequested.load( std::memory_order_acquire ) ) {
		processCommands();
		if ( mShutdownRequested.load( std::memory_order_acquire ) )
			break;

		const bool inputDrained = mEmulator->update();
		if ( !inputDrained ) {
			lastInput = MonotonicClock::now();
			continue;
		}

		if ( waitForActivity() )
			continue;

		// Without a handle to wait on (mock PTYs, or a ConPTY reader that failed to start), poll
		// on a timer. Short producer pauses are common
		// during TUI repaints. An 8 ms sleep on each one backpressures the child; keep polling
		// promptly for 15 ms after input, then restore the idle wait so quiet tabs do not keep
		// waking at the active rate.
		const auto wait = MonotonicClock::now() - lastInput < Milliseconds( 15 )
							  ? Milliseconds( 1 )
							  : Milliseconds( 8 );
		std::unique_lock<std::mutex> lock( mCommandMutex );
		if ( mCommands.empty() && !mShutdownRequested.load( std::memory_order_relaxed ) )
			mCommandCondition.wait_for( lock, wait.toChrono() );
	}
	mShutdownRequested.store( true, std::memory_order_release );
	mEmulator.reset();
	mWorkerDisplay.reset();
}

void TerminalSession::processCommands() {
	std::deque<Command> commands;
	{
		std::lock_guard<std::mutex> lock( mCommandMutex );
		commands.swap( mCommands );
	}
	while ( !commands.empty() && !mShutdownRequested.load( std::memory_order_relaxed ) ) {
		processCommand( std::move( commands.front() ) );
		commands.pop_front();
	}
}

void TerminalSession::processCommand( Command&& command ) {
	std::visit(
		[this]( auto&& value ) {
			using T = std::decay_t<decltype( value )>;
			if constexpr ( std::is_same_v<T, WriteCommand> ) {
				mEmulator->ttywrite( value.data.data(), value.data.size(), value.mayEcho );
			} else if constexpr ( std::is_same_v<T, WriteRawCommand> ) {
				mEmulator->write( value.data.data(), value.data.size() );
			} else if constexpr ( std::is_same_v<T, KeyCommand> ) {
				mEmulator->keyEvent( value.event );
			} else if constexpr ( std::is_same_v<T, TextInputCommand> ) {
				mEmulator->textInput( value.codepoint );
			} else if constexpr ( std::is_same_v<T, ResizeCommand> ) {
				mEmulator->resize( value.columns, value.rows, value.pixelWidth, value.pixelHeight );
			} else if constexpr ( std::is_same_v<T, HostUIScaleCommand> ) {
				mEmulator->setHostUIScale( value.scale );
			} else if constexpr ( std::is_same_v<T, ScrollCommand> ) {
				TerminalArg argument( value.amount );
				if ( value.direction < 0 )
					mEmulator->kscrollup( &argument );
				else if ( value.direction > 0 )
					mEmulator->kscrolldown( &argument );
				else {
					mEmulator->kscrollto( &argument );
					mWorkerDisplay->setLastAppliedScrollCommand( value.commandId );
				}
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, SelectionStartCommand> ) {
				mEmulator->selstart( value.column, value.row, value.snap );
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, SelectionExtendCommand> ) {
				mEmulator->selextend( value.column, value.row, value.type, value.done );
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, SelectionClearCommand> ) {
				mEmulator->selclear();
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, MouseCommand> ) {
				mEmulator->mousereport( value.type, value.cellPosition, value.pixelPosition,
										value.flags, value.modifiers );
			} else if constexpr ( std::is_same_v<T, WheelCommand> ) {
				mEmulator->mouseWheel( value.offset, value.cellPosition, value.pixelPosition,
									   value.modifiers );
			} else if constexpr ( std::is_same_v<T, FocusCommand> ) {
				mEmulator->reportFocus( value.value );
				mWorkerDisplay->setFocused( value.value );
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, CursorModeCommand> ) {
				mEmulator->setDefaultCursorMode( value.mode );
				mWorkerDisplay->setCursorMode( value.mode );
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, PaletteCommand> ) {
				mWorkerDisplay->setPalette( std::move( value.palette ) );
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, PresentationRateCommand> ) {
				const Uint32 framesPerSecond = eeclamp<Uint32>( value.framesPerSecond, 1, 1000 );
				mEmulator->setPresentationInterval(
					Microseconds( 1000000.0 / static_cast<double>( framesPerSecond ) ) );
				mWorkerDisplay->setPresentationRate( framesPerSecond );
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, AllowTrimCommand> ) {
				mEmulator->setAllowMemoryTrimnming( value.value );
			} else if constexpr ( std::is_same_v<T, Osc52PolicyCommand> ) {
				mEmulator->setAllowOsc52ClipboardWrite( value.value );
			} else if constexpr ( std::is_same_v<T, Osc8PolicyCommand> ) {
				mEmulator->setOsc8HyperlinksEnabled( value.value );
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, GraphemeClusteringCommand> ) {
				mEmulator->setGraphemeClusteringEnabled( value.value );
			} else if constexpr ( std::is_same_v<T, DataEventsCommand> ) {
				if ( value.value ) {
					mEmulator->setDataCb( [this]( const char* data, size_t size ) {
						enqueueEvent( { EventType::Data, std::string( data, size ) }, false );
					} );
				} else {
					mEmulator->setDataCb( {} );
				}
			} else if constexpr ( std::is_same_v<T, PromptEventsCommand> ) {
				if ( value.value ) {
					mEmulator->setPromptStateChangedCb(
						[this]( PromptState state, std::string_view data ) {
							Event event{ EventType::PromptState, std::string( data ) };
							event.promptState = state;
							enqueueEvent( std::move( event ), false );
						} );
				} else {
					mEmulator->setPromptStateChangedCb( {} );
				}
			} else if constexpr ( std::is_same_v<T, TerminateCommand> ) {
				mEmulator->terminate();
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, ResetCommand> ) {
				mEmulator->reset();
			} else if constexpr ( std::is_same_v<T, RestartCommand> ) {
				mEmulator->clearHistory();
				mEmulator->setPtyAndProcess( std::move( value.pty ), std::move( value.process ) );
				mEmulator->setProgramResumeToken( std::move( value.resumeToken ) );
				mPtyHangupReported = false;
				mPtyHungUp = false;
				mEmulator->redraw();
			} else if constexpr ( std::is_same_v<T, SelectionRequestCommand> ) {
				std::lock_guard<std::mutex> lock( value.response->mutex );
				value.response->selection = mEmulator->getSelection();
				value.response->ready = true;
				value.response->condition.notify_one();
			} else if constexpr ( std::is_same_v<T, GraphicsResyncCommand> ) {
				mEmulator->requestGraphicsResync();
			} else if constexpr ( std::is_same_v<T, SearchQueryCommand> ) {
				if ( value.query.requestId ==
					 mLatestSearchRequest.load( std::memory_order_acquire ) )
					mEmulator->setSearchQuery( std::move( value.query ) );
			} else if constexpr ( std::is_same_v<T, SearchNavigateCommand> ) {
				mEmulator->navigateSearch( value.direction );
			} else if constexpr ( std::is_same_v<T, SearchClearCommand> ) {
				mEmulator->clearSearch();
			}
		},
		std::move( command ) );
}

}} // namespace eterm::Terminal
