#ifndef ECODE_UIDESIGNPREVIEWTAB_HPP
#define ECODE_UIDESIGNPREVIEWTAB_HPP

#include <eepp/scene/eventconnection.hpp>
#include <eepp/ui/tools/designpreviewcontroller.hpp>
#include <eepp/ui/uilayoutcommandexecuter.hpp>

using namespace EE;
using namespace EE::UI;
using namespace EE::UI::Tools;

namespace ecode {

class App;

/** Tab with the live preview of a native eepp XML layout. */
class UIDesignPreviewTab : public UIVLinearLayoutCommandExecuter {
  public:
	/** The class that identifies the widget in the splitter tabs. */
	static constexpr auto ClassName = "design-preview";

	/** @return If the root element is a widget known by eepp and it isn't an Android layout. */
	static bool isLayout( const Doc::TextDocument& doc );

	UIDesignPreviewTab( App& app, const std::shared_ptr<Doc::TextDocument>& doc );

	/** Restores the preview of a layout, that can be closed in the editor. */
	UIDesignPreviewTab( App& app, const std::string& layoutPath,
						const std::vector<std::string>& styleSheetPaths );

	~UIDesignPreviewTab();

	/** Follows the changes of the theme and color scheme of the application. */
	void refreshAppearance();

	/** Must be called when a document is opened: it can be a source of the preview. */
	void onDocumentOpened();

	/** @return The path of the layout. Empty if it was never saved. */
	std::string getLayoutPath() const;

	std::vector<std::string> getStyleSheetPaths() const;

	/** @return If the document is the layout or one of the stylesheets of the preview. */
	bool usesDocument( const Doc::TextDocument& doc ) const;

	/** Stops using the application services. The preview can outlive the application. */
	void disconnect();

  private:
	App& mApp;
	UIDesignPreview* mPreview{ nullptr };
	DesignPreviewController::Changed mDocumentsChanged;
	UIThemePtr mTheme;
	EventConnection mFileDialogConnection;
	/** Identifiers of the selector items: App::getThemePath() resolves the ones of the themes. */
	std::vector<std::string> mThemeIds;
	std::string mThemeId;
	std::string mThemeKey;
	ColorSchemeExtPreference mColorScheme;
	/** The application setting last seen: the selector moves with it when it changes. */
	ColorSchemeExtPreference mAppColorScheme;

	explicit UIDesignPreviewTab( App& app );

	DesignPreviewController::HostServices createHostServices();

	void loadThemeList();

	void loadColorSchemeList();

	void setThemeId( const std::string& id );

	void showStyleSheetsMenu( UIWidget* button );

	void attachStyleSheet();

	void detachStyleSheet( const URI& uri );

	/** Opens the file at the side of the preview. */
	void editStyleSheet( const URI& uri );
};

} // namespace ecode

#endif // ECODE_UIDESIGNPREVIEWTAB_HPP
