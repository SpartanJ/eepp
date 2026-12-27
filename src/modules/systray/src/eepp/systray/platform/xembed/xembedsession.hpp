#ifndef EE_SYSTRAY_PLATFORM_XEMBED_XEMBEDSESSION_HPP
#define EE_SYSTRAY_PLATFORM_XEMBED_XEMBEDSESSION_HPP

#include "../../traybackend.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <eepp/system/xcb/xcbapi.hpp>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace EE::System::SystemTray::Private {

/** The worker of an XEmbedSession, shared with its thread: a thread stuck connecting to a stalled
 * server outlives the session. */
class XEmbedClient final : public std::enable_shared_from_this<XEmbedClient> {
  public:
	XEmbedClient( std::shared_ptr<IconLink> link, Uint64 epoch,
				  std::shared_ptr<const IconSnapshot> snapshot );

	~XEmbedClient();

	/** The worker thread's body. */
	void run();

	void update( std::shared_ptr<const IconSnapshot> snapshot );

	/** Asks run() to withdraw the icon and return. */
	void stop();

	/** Waits up to timeout for run() to return. */
	bool waitFinished( std::chrono::milliseconds timeout );

	/** Breaks the connection, so waits for replies fail. False before a connection exists. */
	bool interrupt();

  private:
	enum Atom : Uint8 {
		Selection,
		Opcode,
		Manager,
		XEmbed,
		XEmbedInfo,
		TrayVisual,
		WmName,
		Utf8String,
		WmPid,
		WmIcon,
		AtomCount
	};

	/** A server pixmap format: how draw() packs pixels. */
	struct PixelFormat {
		/** 16, 24 or 32; 0 when draw() cannot produce the format. */
		Uint8 bitsPerPixel{ 0 };
		Uint8 scanlinePad{ 32 };
		bool lsbFirst{ true };

		size_t stride( Uint16 width ) const;

		Uint32 load( const Uint8* pixel ) const;

		void store( Uint8* pixel, Uint32 value ) const;
	};

	/** A color channel of the window's visual. */
	struct Channel {
		Uint32 mask{ 0 };
		Uint32 max{ 0 };
		int shift{ 0 };

		Uint32 pack( Uint32 value ) const;

		Uint32 unpack( Uint32 pixel ) const;
	};

	bool connect();

	bool stopping();

	void wake();

	void findManager();

	void createWindow( xcb_visualid_t visual );

	void destroyWindow();

	/** The manager embedded the window: claims the presentation, or withdraws. */
	void docked();

	/** Withdraws a dock request the manager left unanswered, so the other protocol may present
	 * the icon. */
	void dockTimedOut();

	/** Destroys the icon window, and reports diagnostic, releasing the presentation, once the
	 * X server confirms it processed that (or after WithdrawTimeout): a manager cannot map the
	 * window after the other protocol shows the icon. */
	void withdraw( TrayDiagnostic diagnostic );

	/** Completes withdraw() when the X server answered, or it waited long enough. */
	void checkWithdrawal( bool expired );

	/** Drops a pending withdrawal without releasing the presentation. */
	void cancelWithdrawal();

	/** Milliseconds poll() may wait before the next deadline, or -1 without one. */
	int pollTimeout() const;

	/** Wakes this worker when another session releases the presentation. */
	std::function<void()> retry();

	void handle( const xcb_generic_event_t& event );

	void button( const xcb_button_release_event_t& event, bool press );

	void setTitle();

	void setWindowIcon();

	void draw();

	void report( TrayState state, TrayDiagnostic diagnostic = {} );

	std::shared_ptr<IconLink> mLink;
	std::mutex mMutex;
	std::shared_ptr<const IconSnapshot> mPending;
	std::condition_variable mFinishedChanged;
	bool mStop{ false };
	bool mFinished{ false };
	/** The connection's socket, -1 without one: destruction may shut it down. */
	int mSocket{ -1 };
	int mWake[2]{ -1, -1 };
	/** Another session released the presentation: try to dock again. */
	std::atomic<bool> mRetry{ false };

	// Worker state.
	std::shared_ptr<const IconSnapshot> mIcon;
	const Xcb::XcbApi* mXcb{ nullptr };
	xcb_connection_t* mConnection{ nullptr };
	xcb_screen_t* mScreen{ nullptr };
	xcb_atom_t mAtoms[AtomCount]{};
	Uint64 mEpoch;
	xcb_window_t mManager{ XCB_NONE };
	xcb_window_t mWindow{ XCB_NONE };
	xcb_gcontext_t mGc{ XCB_NONE };
	xcb_colormap_t mColormap{ XCB_NONE };
	Channel mChannels[3];
	PixelFormat mFormat;
	TrayState mReported{ TrayState::Hidden };
	TrayErrorCode mReportedCode{ TrayErrorCode::None };
	Uint16 mWidth{ 22 };
	Uint16 mHeight{ 22 };
	Uint8 mDepth{ 0 };
	bool mArgb{ false };
	bool mDocked{ false };
	/** When a pending dock request expires. */
	std::optional<std::chrono::steady_clock::time_point> mDockDeadline;
	struct Withdrawal {
		/** A request after the destruction: its reply confirms the destruction. */
		unsigned int sequence;
		std::chrono::steady_clock::time_point deadline;
		TrayDiagnostic diagnostic;
	};
	std::optional<Withdrawal> mWithdrawal;
};

/** A legacy X11 tray icon: an XEmbed client docked into the freedesktop System Tray manager.
 *
 * Each session owns a private XCB connection serviced by its own worker thread; it never shares
 * the application's X11 connection. The icon window uses the manager's ARGB visual when it
 * advertises one, and otherwise draws over its parent's background. The session follows manager
 * replacement through MANAGER broadcasts and DestroyNotify, docking again into a new manager.
 * There is no native menu: a right click asks the icon's menu presenter, if any.
 *
 * Replies are awaited synchronously on the worker. Destruction gives the worker a moment to
 * withdraw the icon, then breaks its connection, or leaves a worker still connecting behind, so
 * a stalled X server cannot hold the main thread: the server withdraws the icon of a closed
 * connection itself.
 */
class XEmbedSession final : public TrayBackendSession {
  public:
	XEmbedSession( std::shared_ptr<IconLink> link, Uint64 epoch,
				   std::shared_ptr<const IconSnapshot> snapshot );

	~XEmbedSession() override;

	void update( std::shared_ptr<const IconSnapshot> snapshot ) override;

  private:
	std::shared_ptr<IconLink> mLink;
	Uint64 mEpoch;
	std::shared_ptr<XEmbedClient> mClient;
	std::thread mThread;
};

} // namespace EE::System::SystemTray::Private

#endif
