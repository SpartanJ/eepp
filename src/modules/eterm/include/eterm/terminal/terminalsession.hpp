#ifndef ETERM_TERMINALSESSION_HPP
#define ETERM_TERMINALSESSION_HPP

#include <eterm/config.hpp>

#include <eepp/math/vector2.hpp>
#include <eepp/window/keycodes.hpp>
#include <eterm/system/iprocess.hpp>
#include <eterm/terminal/ipseudoterminal.hpp>
#include <eterm/terminal/terminalemulator.hpp>
#include <eterm/terminal/terminalgraphics.hpp>
#include <eterm/terminal/terminaltypes.hpp>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <eepp/core/chrono.hpp>
#include <eepp/system/time.hpp>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using namespace EE;
using namespace EE::Math;
using namespace EE::Window;
using namespace eterm::System;

namespace eterm { namespace Terminal {

using namespace EE::System;

/** Immutable worker-to-UI presentation state. Cell selection is already applied as ATTR_REVERSE. */
struct TerminalSnapshot {
	struct VisibleHyperlink {
		// Shares the worker registry's immutable URI instead of copying it for every frame.
		std::shared_ptr<const std::string> uri;
		uint16_t id{ 0 };
	};

	struct VisibleCluster {
		// Shares the worker registry's immutable codepoints, like VisibleHyperlink's URI.
		TerminalCluster codepoints;
		uint32_t id{ 0 };
	};

	struct SearchCellRange {
		Vector2i start;
		Vector2i end;
		bool active{ false };
	};

	std::shared_ptr<const TerminalGraphicsPresentation> graphics;
	std::vector<TerminalGlyph> cells;
	std::vector<Uint8> dirtyRows;
	std::vector<SearchCellRange> visibleSearchMatches;
	std::vector<VisibleHyperlink> visibleHyperlinks;
	/** Clusters shown by cells or the cursor, sorted by ID. */
	std::vector<VisibleCluster> visibleClusters;
	std::string title;
	std::string currentWorkingDirectory;
	std::string selection;
	Uint64 generation{ 0 };
	Uint64 lastAppliedScrollCommand{ 0 };
	Vector2i cursor;
	TerminalGlyph cursorGlyph;
	int columns{ 0 };
	int rows{ 0 };
	int historyLength{ 0 };
	int scrollPosition{ 0 };
	int windowMode{ MODE_VISIBLE | MODE_FOCUSED };
	int processId{ 0 };
	int exitCode{ 0 };
	Uint32 presentationRate{ 60 };
	Uint32 searchMatchCount{ 0 };
	Int32 currentSearchMatch{ -1 };
	Uint64 searchRequestId{ 0 };
	TerminalCursorMode cursorMode{ SteadyUnderline };
	TerminalSelectionMode selectionMode{ SEL_IDLE };
	PromptState promptState{ PromptState::Unknown };
	bool cursorVisible{ false };
	bool cursorSelected{ false };
	bool hasSelection{ false };
	bool altScreen{ false };
	bool processExited{ false };

	/** The codepoints of cluster @p id (base first), or nullptr. */
	const std::u32string* findCluster( uint32_t id ) const {
		auto found = std::lower_bound(
			visibleClusters.begin(), visibleClusters.end(), id,
			[]( const VisibleCluster& cluster, uint32_t value ) { return cluster.id < value; } );
		return found != visibleClusters.end() && found->id == id ? found->codepoints.get()
																 : nullptr;
	}

	/** The codepoint a cell shows on its own, or its cluster's base. */
	Rune glyphBaseCodepoint( const TerminalGlyph& glyph ) const {
		if ( !isGlyphCluster( glyph ) )
			return glyph.u;
		const auto* cluster = findCluster( glyphClusterId( glyph ) );
		return cluster && !cluster->empty() ? static_cast<Rune>( ( *cluster )[0] ) : ' ';
	}

	/** Dirty rows describe only the transition from the immediately preceding generation. */
	bool dirtyRowsFollow( Uint64 previousGeneration ) const {
		return generation == previousGeneration + 1;
	}
};

struct TerminalColorPalette {
	std::vector<Uint32> colors;
	Uint32 cursor{ 0 };
	Uint32 foreground{ 0 };
	Uint32 background{ 0 };
};

/** Parser configuration applied before reading child output. */
struct TerminalSessionOptions {
	bool allowOsc52ClipboardWrite{ true };
	bool enableOsc8Hyperlinks{ true };
	/** DEC mode 2027 at startup and after a reset. */
	bool graphemeClustering{ true };
	/** Effective UI scale of the host scene, or zero when the session has no UI. */
	Float hostUIScale{ 0.f };
	/** TerminalDisplay gives each PTY a fresh OSC 7577 token and accepts its reports. */
	bool programResume{ false };
};

/**
 * Per-terminal worker/session.
 *
 * After create() returns, the worker thread exclusively owns the emulator, PTY, process, parser,
 * history, selection, and cursor. UI code may only enqueue commands, drain events, or retain an
 * immutable snapshot returned by snapshot(). No session callback is invoked by the worker.
 */
class EE_ETERM_API TerminalSession final : public std::enable_shared_from_this<TerminalSession> {
  public:
	using PtyPtr = std::unique_ptr<IPseudoTerminal>;
	using ProcPtr = std::unique_ptr<IProcess>;

	enum class EventType : Uint8 {
		Title = 0,
		IconTitle = 1,
		// Values 2 and 3 were retired; keep later values stable for ABI compatibility.
		Bell = 4,
		Clipboard = 5,
		ProcessExit = 6,
		RestartFailure = 7,
		SnapshotReady = 8,
		Data = 9,
		PromptState = 10,
		Color = 11,
		Error = 12,
		ProgramStatus = 13
	};

	struct Event {
		EventType type{ EventType::Error };
		std::string data;
		std::shared_ptr<const ProgramStatusSnapshot> programStatus;
		Uint64 generation{ 0 };
		int value{ 0 };
		PromptState promptState{ PromptState::Unknown };
	};

	static std::shared_ptr<TerminalSession> create( PtyPtr&& pty, ProcPtr&& process,
													size_t historySize,
													TerminalColorPalette palette = {} );

	/**
	 * Initial policy is applied before the worker can parse any child output.
	 * @param programResumeToken OSC 7577 token given to the child. Empty ignores its reports.
	 */
	static std::shared_ptr<TerminalSession>
	create( PtyPtr&& pty, ProcPtr&& process, size_t historySize, TerminalColorPalette palette,
			TerminalSessionOptions options, std::string programResumeToken = {} );

	~TerminalSession();

	TerminalSession( const TerminalSession& ) = delete;
	TerminalSession( TerminalSession&& ) = delete;
	TerminalSession& operator=( const TerminalSession& ) = delete;
	TerminalSession& operator=( TerminalSession&& ) = delete;

	void write( std::string data, bool mayEcho = true );
	void writeRaw( std::string data );
	void keyEvent( KittyKeyEvent event );
	void textInput( Uint32 codepoint );
	void resize( int columns, int rows );
	void resize( int columns, int rows, int pixelWidth, int pixelHeight );
	void scrollUp( int amount );
	void scrollDown( int amount );
	/** Returns an ordered command id that is copied into snapshots after the scroll is applied. */
	Uint64 scrollTo( int position );
	void selectionStart( int column, int row, int snap );
	void selectionExtend( int column, int row, int type, bool done );
	void selectionClear();
	void mouseReport( TerminalMouseEventType type, Vector2i cellPosition, Vector2i pixelPosition,
					  Uint32 flags, Uint32 modifiers );

	void mouseWheel( Vector2f offset, Vector2i cellPosition, Vector2i pixelPosition,
					 Uint32 modifiers );

	void setFocus( bool focus );
	void setCursorMode( TerminalCursorMode mode );
	void setColorPalette( TerminalColorPalette palette );
	void setAllowMemoryTrimming( bool allow );

	void setAllowOsc52ClipboardWrite( bool allow );

	void setOsc8HyperlinksEnabled( bool enabled );

	void setGraphemeClusteringEnabled( bool enabled );
	void setPresentationRate( Uint32 framesPerSecond );

	void setHostUIScale( Float scale );
	void setDataEventsEnabled( bool enabled );
	void setPromptEventsEnabled( bool enabled );
	void reset();
	void terminate();
	void restart( PtyPtr&& pty, ProcPtr&& process, std::string programResumeToken = {} );
	void shutdown();

	std::shared_ptr<const TerminalSnapshot> snapshot() const;

	std::shared_ptr<const ProgramResumeRecord> programResume() const;

	std::vector<Event> drainEvents();
	std::vector<TerminalGraphicsUpdate> drainGraphicsUpdates();

	/** Called when there is work for the UI loop, so an event-driven loop can wake instead of
	 * polling: on the worker thread when events become available to drainEvents() after it found
	 * none (snapshots and graphics updates come with a SnapshotReady event), and on the thread
	 * calling drainGraphicsUpdates() when that drain took any update (the drain is bounded; the
	 * next one takes the rest or finds none). The two can run at the same time: the notifier
	 * must be thread-safe and nonblocking. Replaces the previous notifier; an empty one removes
	 * it. */
	void setEventNotifier( std::function<void()> notifier );
	void requestGraphicsResync();
	void setSearchQuery( TerminalSearchQuery query );
	void navigateSearch( int direction );
	void clearSearch();

	/** Bounded exact-selection request. Returns no value on timeout or during shutdown. */
	std::optional<std::string> requestSelection( Time timeout = Milliseconds( 50 ) );

	/** Compatibility overload for callers using standard durations. */
	std::optional<std::string> requestSelection( std::chrono::milliseconds timeout );

  private:
	class WorkerDisplay;
	struct SelectionResponse;

	struct WriteCommand {
		std::string data;
		bool mayEcho{ true };
	};
	struct WriteRawCommand {
		std::string data;
	};
	struct KeyCommand {
		KittyKeyEvent event;
	};
	struct TextInputCommand {
		Uint32 codepoint{ 0 };
	};
	struct ResizeCommand {
		int columns{ 0 };
		int rows{ 0 };
		int pixelWidth{ 0 };
		int pixelHeight{ 0 };
	};
	struct ScrollCommand {
		int amount{ 0 };
		int direction{ 0 };
		Uint64 commandId{ 0 };
	};
	struct SelectionStartCommand {
		int column{ 0 };
		int row{ 0 };
		int snap{ 0 };
	};
	struct SelectionExtendCommand {
		int column{ 0 };
		int row{ 0 };
		int type{ 0 };
		bool done{ false };
	};
	struct MouseCommand {
		TerminalMouseEventType type{ TerminalMouseEventType::MouseMotion };
		Vector2i cellPosition;
		Vector2i pixelPosition;
		Uint32 flags{ 0 };
		Uint32 modifiers{ 0 };
	};
	struct WheelCommand {
		Vector2f offset;
		Vector2i cellPosition;
		Vector2i pixelPosition;
		Uint32 modifiers{ 0 };
	};
	struct BoolCommand {
		bool value{ false };
	};
	struct CursorModeCommand {
		TerminalCursorMode mode{ SteadyUnderline };
	};
	struct PaletteCommand {
		TerminalColorPalette palette;
	};
	struct PresentationRateCommand {
		Uint32 framesPerSecond{ 60 };
	};
	struct HostUIScaleCommand {
		Float scale;
	};
	struct RestartCommand {
		PtyPtr pty;
		ProcPtr process;
		std::string resumeToken;
	};
	struct SelectionRequestCommand {
		std::shared_ptr<SelectionResponse> response;
	};
	struct SelectionClearCommand {};
	struct GraphicsResyncCommand {};
	struct SearchQueryCommand {
		TerminalSearchQuery query;
	};
	struct SearchNavigateCommand {
		int direction{ 1 };
	};
	struct SearchClearCommand {};
	struct ResetCommand {};
	struct TerminateCommand {};
	struct AllowTrimCommand : BoolCommand {};
	struct Osc52PolicyCommand : BoolCommand {};
	struct Osc8PolicyCommand : BoolCommand {};
	struct GraphemeClusteringCommand : BoolCommand {};
	struct DataEventsCommand : BoolCommand {};
	struct PromptEventsCommand : BoolCommand {};
	struct FocusCommand : BoolCommand {};

	using Command = std::variant<
		WriteCommand, WriteRawCommand, KeyCommand, TextInputCommand, ResizeCommand, ScrollCommand,
		SelectionStartCommand, SelectionExtendCommand, SelectionClearCommand, MouseCommand,
		WheelCommand, FocusCommand, CursorModeCommand, PaletteCommand, PresentationRateCommand,
		AllowTrimCommand, DataEventsCommand, PromptEventsCommand, TerminateCommand, RestartCommand,
		ResetCommand, SelectionRequestCommand, GraphicsResyncCommand, SearchQueryCommand,
		SearchNavigateCommand, SearchClearCommand, Osc52PolicyCommand, Osc8PolicyCommand,
		GraphemeClusteringCommand, HostUIScaleCommand>;

	TerminalSession( PtyPtr&& pty, ProcPtr&& process, size_t historySize,
					 TerminalColorPalette palette, TerminalSessionOptions options,
					 std::string programResumeToken );

	void start();
	bool enqueue( Command&& command );
	void workerLoop();
	void processCommands();
	/* Waits until output, pending input can be written (POSIX), a command arrives, the child exits
	 * (Windows) or update()'s next timer. Returns false where the PTY has no handle to wait on
	 * (mock PTYs, or a ConPTY reader that failed to start); the worker then polls on a timer. */
	bool waitForActivity();
	void wakeWorker();
	void processCommand( Command&& command );
	void enqueueEvent( Event event, bool coalescable );
	void publishSnapshot( std::shared_ptr<const TerminalSnapshot> snapshot,
						  std::shared_ptr<const ProgramResumeRecord> resume );
	std::shared_ptr<WorkerDisplay> mWorkerDisplay;
	std::unique_ptr<TerminalEmulator> mEmulator;
	std::thread mWorker;
	std::mutex mShutdownMutex;
	mutable std::mutex mCommandMutex;
	std::condition_variable mCommandCondition;
	std::deque<Command> mCommands;
	std::mutex mEventMutex;
	std::deque<Event> mEvents;
	/** Guarded by mEventMutex. */
	std::shared_ptr<const std::function<void()>> mEventNotifier;
	TerminalGraphicsUpdateQueue mGraphicsUpdates;
	mutable std::mutex mPublishedSnapshotMutex;
	std::shared_ptr<const TerminalSnapshot> mPublishedSnapshot;
	std::atomic<bool> mShutdownRequested{ false };
#ifdef _WIN32
	/* An auto-reset event that interrupts the worker's wait: enqueue() sets it. */
	void* mWakeupEvent{ nullptr };
#else
	/* A self-pipe that interrupts the worker's poll(): enqueue() writes one byte while no wakeup
	 * is pending. */
	int mWakeupRead{ -1 };
	int mWakeupWrite{ -1 };
	std::atomic<bool> mWakeupPending{ false };
#endif
	/* The PTY reported a hangup; at the next wait, which follows an update() that read everything
	 * buffered, it stops being polled. Both are cleared on restart. */
	bool mPtyHangupReported{ false };
	bool mPtyHungUp{ false };
	std::atomic<Uint64> mNextScrollCommand{ 0 };
	std::atomic<Uint64> mLatestSearchRequest{ 0 };
	std::shared_ptr<const ProgramResumeRecord> mPublishedProgramResume;
};

}} // namespace eterm::Terminal

#endif
