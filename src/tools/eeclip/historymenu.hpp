#ifndef EECLIP_HISTORYMENU_HPP
#define EECLIP_HISTORYMENU_HPP

#include "clipboardmonitor.hpp"
#include "historymodel.hpp"
#include "thumbnails.hpp"
#include <chrono>
#include <eepp/core/string.hpp>
#include <eepp/math/rect.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace EE::UI {
class UIApplication;
class UIImage;
class UIPushButton;
class UISceneNode;
class UITableView;
class UITextInput;
class UITextView;
class UIWidget;
} // namespace EE::UI

namespace EE::Scene {
class KeyEvent;
}

namespace EE::Window {
class Window;
}

namespace EEClip {

/** The menu that opens from the tray icon and the shortcut: a popup, in the main window of the
 * application, that scrolls and filters the whole history with the options always in view. The
 * search field keeps the keyboard focus and moves the selection. */
class HistoryMenu {
  public:
	struct Callbacks {
		/** The menu is already closed when it reports these, except for the pin, the removal and
		 * the pause. */
		/** The last argument asks for the plain text only. */
		std::function<void( Uint64, Selection, bool )> copy;
		std::function<void( Uint64 )> togglePin;
		std::function<void( Uint64 )> remove;
		std::function<void()> togglePaused;
		std::function<void()> unlock;
		std::function<void()> clear;
		std::function<void()> showPreferences;
		std::function<void()> quit;
	};

	HistoryMenu( UI::UIApplication& app, Executor& executor, const History& history,
				 Callbacks callbacks );

	~HistoryMenu();

	/** Lays the hidden menu out, so that it opens at once. */
	void prepare( unsigned rows );

	/** Opens next to a point on the screen, or centered and larger without one. Shows up to a
	 * number of rows, and fewer if the display has no room for them. */
	void show( std::optional<Math::Vector2i> position, unsigned rows,
			   std::string_view activationToken );

	/** Whether the desktop has a selection that middle click pastes. */
	void setPrimarySelection( bool available ) { mPrimarySelection = available; }

	/** Like show(), but closes an open menu. */
	void toggle( Math::Vector2i position, unsigned rows, std::string_view activationToken );

	/** The history changed. */
	void update();

	void setPaused( bool paused );

	/** Offers to unlock the saved history. */
	void setLocked( bool locked );

	/** Shows a message, or none if empty. */
	void setStatus( const String& status );

  private:
	using Clock = std::chrono::steady_clock;

	EE::Window::Window& mWindow;
	UI::UISceneNode& mScene;
	const History& mHistory;
	Callbacks mCallbacks;
	Thumbnails mThumbnails;
	/** Of the open tooltip only. */
	Thumbnails mPreviews;
	std::shared_ptr<HistoryModel> mModel;
	UI::UIWidget* mLayout{};
	UI::UITextInput* mSearch{};
	UI::UITableView* mList{};
	UI::UITextView* mStatus{};
	UI::UIPushButton* mPause{};
	UI::UIImage* mPreview{};
	HistoryContentPtr mPreviewed;
	Clock::time_point mClosedOnFocusLoss{};
	Uint32 mInputCallback{};
	bool mOpen{};
	bool mPrimarySelection{ true };

	void refresh();

	/** Sizes the window for its contents. */
	void resize( const Math::Rect& area, unsigned rows, bool large );

	/** Returns false if it was closed. A late event of a closed menu must have no effect. */
	bool close();

	void copy( Uint64 id, Selection selection, bool onlyText = false );

	/** Makes the thumbnails fit the rows. */
	void updateThumbnailSize();

	/** The content of the tooltip of an image, or null for the other entries. */
	UI::UIWidget* createPreview( const UI::Models::ModelIndex& index );

	void updatePreview();

	/** Without a fade, so that the next menu does not open with them. */
	void closeTooltips();

	Uint64 selected() const;

	void selectRow( int row );

	void keyDown( const Scene::KeyEvent& event );

	void showEntryMenu( Uint64 id );
};

} // namespace EEClip

#endif
