#ifndef EECLIP_CLIPBOARDMONITOR_HPP
#define EECLIP_CLIPBOARDMONITOR_HPP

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

/** Captures copied text through eepp-clipboard and applies the privacy policy of eeclip: what a
 * password manager marks as secret is never read, and nothing copied while paused is captured.
 *
 * Use it on the application thread. The callbacks run there. */
class ClipboardMonitor {
  public:
	enum class Skipped : Uint8 { Secret, TooLarge, Unreadable };

	struct Callbacks {
		/** Receives valid UTF-8. */
		std::function<void( std::string )> captured;
		std::function<void( Skipped )> skipped;
		std::function<void()> statusChanged;
	};

	/** The scene schedules delays and must outlive the monitor, as the executor must. */
	ClipboardMonitor( UI::UISceneNode& scene, Executor& executor, Callbacks callbacks );

	~ClipboardMonitor();

	void setPaused( bool paused );

	/** Whether selected text (PRIMARY) is captured too. */
	void setCaptureSelection( bool capture );

	/** Puts text in a selection. The change is not captured again. done receives the result. */
	void publish( Selection selection, std::string text, std::function<void( bool )> done );

	/** Empty until the backend reports. */
	const std::optional<System::Clipboard::ObserverStatus>& status() const { return mStatus; }

	/** Ends the capture, and the publication of restored text. */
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
	bool mReading{};
	bool mStopped{};
	System::Clipboard::Observer mObserver;

	bool captures( Selection selection ) const;

	void changed( const System::Clipboard::SelectionChange& change );

	void ready( Selection selection, Uint64 generation );

	void next();

	void read( const System::Clipboard::Offer& offer );

	void readText( const System::Clipboard::Offer& offer );

	void finish( Selection selection, std::optional<System::Clipboard::ReadError> error );
};

} // namespace EEClip

#endif
