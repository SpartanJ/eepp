#ifndef EE_EXAMPLES_UI_WIDGET_GALLERY_GALLERY_HPP
#define EE_EXAMPLES_UI_WIDGET_GALLERY_GALLERY_HPP

#include <eepp/core/containers.hpp>
#include <eepp/ui/colorschemepreferences.hpp>
#include <eepp/ui/models/stringmapmodel.hpp>

namespace EE {

class String;

} // namespace EE

namespace EE::UI {

class UIApplication;
class UIListBox;
class UISceneNode;
class UIStackWidget;
class UITreeView;
class UIWidget;

} // namespace EE::UI

using namespace EE;
using namespace EE::UI;

class Gallery;

/** One widget demo. The layout is loaded into the Preview tab and shown verbatim in the Source
 * tab, so it must be self-contained; setup adds the C++ side (models, events) after loading. */
struct GalleryPage {
	using Setup = std::function<void( UIWidget* preview, Gallery& gallery )>;

	std::string name;
	std::string description;
	const char* layout{ nullptr };
	Setup setup;
};

/** Owns the gallery window: the header controls, the category tree, the lazily built demo pages
 * and the event log shared by every page. */
class Gallery {
  public:
	explicit Gallery( UIApplication& app );

	/** Categories appear in the sidebar in the order they are added. */
	void addCategory( std::string name, std::vector<GalleryPage>&& pages );

	/** Builds the sidebar from the added categories and opens the first page. */
	void show();

	/** Appends a line to the event log. */
	void log( const String& message );

	UIApplication& getApplication() const { return mApp; }

	UISceneNode* getUI() const { return mUI; }

  private:
	struct Entry {
		GalleryPage page;
		UIWidget* view{ nullptr };
		UIWidget* preview{ nullptr };
	};

	UIApplication& mApp;
	UISceneNode* mUI{ nullptr };
	UITreeView* mTree{ nullptr };
	UIStackWidget* mStack{ nullptr };
	UIListBox* mLog{ nullptr };
	Entry* mCurrent{ nullptr };
	std::shared_ptr<Models::StringMapModel<std::string>> mModel;
	Models::StringMapModel<std::string>::Categories mCategories;
	// A deque keeps entry addresses stable while categories are added.
	std::deque<Entry> mPages;
	UnorderedMap<std::string, Entry*> mPageByName;
	struct ThemeEntry {
		std::string name;
		ColorSchemePreference scheme;
	};
	std::vector<ThemeEntry> mThemes;
	bool mWidgetsDisabled{ false };

	void createShell();

	void createThemeSelector();

	void createDensitySelector();

	void openPage( Entry& entry );

	void createPageView( Entry& entry );

	void setTheme( size_t index );

	void setWidgetsDisabled( bool disabled );

	static void setPreviewDisabled( UIWidget* preview, bool disabled );
};

#endif
