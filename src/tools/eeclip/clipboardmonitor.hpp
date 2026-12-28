#ifndef EECLIP_CLIPBOARDMONITOR_HPP
#define EECLIP_CLIPBOARDMONITOR_HPP

#include "history.hpp"
#include <array>
#include <eepp/clipboard/observer.hpp>
#include <functional>
#include <optional>
#include <string>

namespace EE::UI {
class UISceneNode;
}

namespace EEClip {

using namespace EE;
using System::Clipboard::Selection;

/** Captures what is copied through eepp-clipboard and applies the privacy policy of eeclip: what a
 * password manager marks as secret is never read, and nothing copied while paused is captured.
 *
 * Use it on the application thread. The callbacks run there. */
class ClipboardMonitor {
  public:
	enum class Skipped : Uint8 { Secret, TooLarge, Unreadable };

	struct Callbacks {
		std::function<void( HistoryContent )> captured;
		std::function<void( Skipped )> skipped;
		std::function<void()> statusChanged;
	};

	/** The scene schedules delays and must outlive the monitor, as the executor must. */
	ClipboardMonitor( UI::UISceneNode& scene, Executor& executor, Callbacks callbacks );

	~ClipboardMonitor();

	void setPaused( bool paused );

	/** Largest text that is captured. */
	static constexpr size_t MaxTextBytes{ 4 * 1024 * 1024 };

	static constexpr size_t MaxImageBytes{ 16 * 1024 * 1024 };

	/** Whether selected text (PRIMARY) is captured too. */
	void setCaptureSelection( bool capture );

	void setCaptureImages( bool capture ) { mCaptureImages = capture; }

	void setCaptureFiles( bool capture ) { mCaptureFiles = capture; }

	/** Puts an entry in a selection, or only its text. The change is not captured again. done
	 * receives the result. */
	void publish( Selection selection, const HistoryContent& content, bool onlyText,
				  std::function<void( bool )> done );

	/** Whether to keep what applications copied when they quit, where the desktop allows it. */
	void setManager( bool enabled ) { mObserver.setManager( enabled ); }

	/** Empty until the backend reports. */
	const std::optional<System::Clipboard::ObserverStatus>& status() const { return mStatus; }

	/** Ends the capture, and the publication of the restored entry. */
	void stop();

  private:
	/** The latest change of each selection that waits to be read. */
	std::array<std::optional<Uint64>, 2> mPending;
	std::optional<System::Clipboard::ObserverStatus> mStatus;
	UI::UISceneNode& mScene;
	Executor& mExecutor;
	Callbacks mCallbacks;
	bool mPaused{};
	bool mCaptureSelection{};
	bool mCaptureImages{ true };
	bool mCaptureFiles{ true };
	bool mReading{};
	bool mStopped{};
	System::Clipboard::Observer mObserver;

	bool captures( Selection selection ) const;

	void changed( const System::Clipboard::SelectionChange& change );

	void ready( Selection selection, Uint64 generation );

	void next();

	void read( const System::Clipboard::Offer& offer );

	/** Reads the files, the text and its styles, or else the image. */
	void readContent( const System::Clipboard::Offer& offer );

	void readImage( const System::Clipboard::Offer& offer );

	void finish( Selection selection, std::optional<System::Clipboard::ReadError> error );
};

} // namespace EEClip

#endif
