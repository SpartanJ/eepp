#ifndef EE_UIEDITOR_FILEWATCHER_HPP
#define EE_UIEDITOR_FILEWATCHER_HPP

#include <eepp/ui/tools/designpreviewcontroller.hpp>
#include <memory>

namespace uieditor {

/** efsw service for DesignPreviewController::HostServices::subscribeFiles. Directory subscriptions
 * include their immediate children, and file subscriptions share the watch of their directory.
 * Subscribe and cancel on the UI thread. Callbacks run on the efsw worker. */
class FileWatcher {
  public:
	using URI = EE::Network::URI;
	using Disconnect = EE::UI::Tools::DesignPreviewController::Disconnect;
	using FileChanged = EE::UI::Tools::DesignPreviewController::FileChanged;
	using WatchList = EE::UI::Tools::DesignPreviewController::WatchList;

	explicit FileWatcher( bool usePolling = false, unsigned int pollingFrequencyMs = 1000 );

	~FileWatcher();

	FileWatcher( const FileWatcher& ) = delete;

	FileWatcher& operator=( const FileWatcher& ) = delete;

	/** The returned callback cancels the subscription and can outlive this object. */
	Disconnect subscribe( const WatchList& paths, FileChanged callback );

  private:
	struct Impl;
	std::shared_ptr<Impl> mImpl;
};

} // namespace uieditor

#endif
