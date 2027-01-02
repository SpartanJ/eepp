#ifndef EE_UI_TOOLS_DESIGNPREVIEWCONTROLLER_HPP
#define EE_UI_TOOLS_DESIGNPREVIEWCONTROLLER_HPP

#include <eepp/ui/tools/designproject.hpp>
#include <eepp/ui/tools/uidesignpreview.hpp>
#include <functional>
#include <memory>

namespace EE { namespace UI { namespace Doc {

class TextDocument;

}}} // namespace EE::UI::Doc

namespace EE { namespace UI { namespace Tools {

/** The preview session of a UIDesignPreview, independent of tabs, menus, saving and native window
 * management. The view creates, drives and destroys it: get it with
 * UIDesignPreview::getController() and do not keep it longer than the view. Configuration runs on
 * the UI thread. Callbacks only signal changes, and the view processes them once per frame. No host
 * refresh loop is required. */
class EE_API DesignPreviewController {
  public:
	using URI = Network::URI;
	using Changed = std::function<void()>;
	using Disconnect = std::function<void()>;
	using FileChanged = std::function<void( const URI& )>;
	using WatchList = SmallVector<URI, 8>;

	struct HostServices {
		/** Lookup without opening a tab. Bound documents always supply buffer contents. */
		std::function<std::shared_ptr<Doc::TextDocument>( const URI& )> findDocument;
		/** Notify when documents become available/unavailable. Text is observed directly. */
		std::function<Disconnect( Changed )> subscribeDocuments;
		/** Establish coverage and return cancellation. Callbacks may run on workers; captured
		 * session mailboxes are weak and never touch UI state. Paths can be files or directories.
		 * Without it, only changes in bound documents are detected. */
		std::function<Disconnect( const WatchList&, FileChanged )> subscribeFiles;
		/** Standalone editor convenience. On external file events, reload clean bound documents if
		 * their file hash changed. Leave false when the host already manages external reloads. */
		bool reloadUnmodifiedDocuments{ false };
	};

	~DesignPreviewController();

	DesignPreviewController( const DesignPreviewController& ) = delete;

	DesignPreviewController& operator=( const DesignPreviewController& ) = delete;

	/** Set it before opening sources. Services must outlive the view, or be replaced first. */
	void setHostServices( HostServices services );

	/** Pins a buffer without requiring a file, project or editor. For untitled documents, the
	 * optional resource base supplies relative URL resolution and is replaced by Save As. */
	bool openDocument( const std::shared_ptr<Doc::TextDocument>& document,
					   const URI& resourceBase = URI{} );

	/** Selects a standalone layout, preserving theme and attached stylesheet configuration. */
	bool openLayout( const URI& source );

	/** Parses uiproject resources, layouts, styles and viewport. Observes the project file too.
	 * Opening an invalid project preserves the previous configuration and rendered document. If the
	 * open project becomes invalid its last valid version stays active. */
	bool openProject( const URI& source );

	bool selectLayout( const URI& source );

	const URI& getLayoutSource() const;

	const URI& getProjectSource() const;

	const SmallVector<URI, 4>& getLayouts() const;

	/** Supplies the skins, fonts and stylesheet of the theme. Set another theme to update them. */
	void setBaseTheme( UIThemePtr theme );

	/** Ordered base stylesheet sources, observed just like layout/project styles. They replace the
	 * stylesheet of the base theme: use them to preview the changes of its files. */
	void setThemeSources( const SmallVector<URI, 2>& sources );

	SmallVector<URI, 2> getThemeSources() const;

	void setUseBaseTheme( bool enabled );

	bool getUseBaseTheme() const;

	/** Replaces the project stylesheets, until another project is opened or the session closed. */
	void setStyleSheetSources( const SmallVector<URI, 2>& sources );

	/** Attaches a stylesheet after the active ones. */
	void addStyleSheet( const URI& source );

	SmallVector<URI, 2> getStyleSheetSources() const;

	/** Overrides the project viewport, until another project is opened or the session closed. */
	void setViewportSize( Sizef size );

	Sizef getViewportSize() const;

	void setUseProjectViewport( bool enabled );

	bool getUseProjectViewport() const;

	void addFonts( std::string path );

	void addImages( std::string path );

	void setWidgetReplacement( std::string name, std::string replacement );

	void setRefreshDelay( Time delay );

	/** Requests a rebuild even if no source changed. Thread-safe while this object remains alive.
	 * Host subscriptions use weak mailboxes instead. */
	void invalidate();

	/** Rebuilds now. Returns false if the last valid view was kept. */
	bool refresh();

	/** Problems found by the last refresh. Can be set when it succeeded: a missing stylesheet or a
	 * broken project manifest do not prevent rendering the layout. */
	const std::string& getLastError() const;

	/** Number of finished refreshes, including the ones that kept the last valid view or found
	 * nothing to rebuild. It tells when a change in the sources was processed. */
	Uint64 getRefreshCount() const;

	/** UI-thread callback for layout/source/settings changes and refresh diagnostics. Called once
	 * per operation, when the whole state is already updated. */
	void setOnStateChanged( Changed callback );

	/** Ends the project/layout session, preserving base theme configuration and host services. */
	void close();

  private:
	friend class UIDesignPreview;
	struct Impl;
	std::unique_ptr<Impl> mImpl;

	explicit DesignPreviewController( UIDesignPreview& view );

	void update();
};

}}} // namespace EE::UI::Tools

#endif
