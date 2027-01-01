#ifndef ECODE_GLOBALSEARCHCONTROLLER_HPP
#define ECODE_GLOBALSEARCHCONTROLLER_HPP

#include "appconfig.hpp"
#include "plugins/pluginmanager.hpp"
#include "projectsearch.hpp"
#include <eepp/core/string.hpp>
#include <eepp/scene/mainthreadlifetime.hpp>
#include <eepp/ui/doc/textdocument.hpp>

namespace EE::UI {

class UIDropDownList;
class UILayout;
class UISceneNode;
class UITextInput;

} // namespace EE::UI

namespace EE::UI::Doc {

class SyntaxColorScheme;

} // namespace EE::UI::Doc

namespace EE::UI::Models {

class Variant;

} // namespace EE::UI::Models

namespace EE::UI::Tools {

class UICodeEditorSplitter;

} // namespace EE::UI::Tools

using namespace EE;
using namespace EE::Scene;
using namespace EE::UI;
using namespace EE::UI::Tools;

namespace ecode {

class UIGlobalSearchBar;
class UITreeViewGlobalSearch;
class App;

class GlobalSearchController {
  public:
	std::vector<std::string> getCommandList() const;

	void reloadKeybindings( const std::unordered_map<std::string, std::string>& bindings );

	static std::unordered_map<std::string, std::string> getDefaultKeybindings() {
		return {
			{ "escape", "close-global-searchbar" },
			{ "mod+s", "change-case" },
			{ "mod+w", "change-whole-word" },
			{ "mod+p", "toggle-regex" },
			{ "mod+l", "toggle-lua-pattern" },
			{ "mod+r", "search-replace-in-files" },
			{ "mod+g", "search-again" },
			{ "mod+a", "expand-all" },
			{ "mod+shift+e", "collapse-all" },
			{ "mod+e", "change-escape-sequence" },
			{ "mod+h", "global-search-clear-history" },
			{ "mod+b", "buffer-only-mode" },
		};
	}

	GlobalSearchController( UICodeEditorSplitter*, UISceneNode*, App* );

	void updateGlobalSearchBar();

	void setPreviewOnClick( bool previewOnClick );

	void initGlobalSearchBar(
		UIGlobalSearchBar* globalSearchBar, const GlobalSearchBarConfig& globalSearchBarConfig,
		std::unordered_map<std::string, std::string> keybindings = getDefaultKeybindings() );

	void hideGlobalSearchBar();

	void toggleGlobalSearchBar();

	void updateGlobalSearchBarResults( const std::string& search,
									   std::shared_ptr<ProjectSearch::ResultModel> model,
									   bool searchReplace, bool isEscaped );

	void initGlobalSearchTree( UITreeViewGlobalSearch* searchTree );

	void doGlobalSearch( String text, String filter, bool caseSensitive, bool wholeWord,
						 TextDocument::FindReplaceType searchType, bool escapeSequence,
						 bool searchReplace, bool searchAgain = false );

	void showGlobalSearch();

	void showGlobalSearch( bool searchAndReplace, std::optional<std::string> pathFilters = {} );

	void updateColorScheme( const SyntaxColorScheme& colorScheme );

	bool isUsingSearchReplaceTree();

	void clearHistory();

	GlobalSearchBarConfig getGlobalSearchBarConfig() const;

  protected:
	UICodeEditorSplitter* mSplitter{ nullptr };
	UISceneNode* mUISceneNode{ nullptr };
	MainThreadLifetime<GlobalSearchController> mLifetime;
	App* mApp{ nullptr };

	UIGlobalSearchBar* mGlobalSearchBarLayout{ nullptr };
	UILayout* mGlobalSearchLayout{ nullptr };
	UITreeViewGlobalSearch* mGlobalSearchTree{ nullptr };
	UITreeViewGlobalSearch* mGlobalSearchTreeSearch{ nullptr };
	UITreeViewGlobalSearch* mGlobalSearchTreeReplace{ nullptr };
	UITextInput* mGlobalSearchInput{ nullptr };
	UITextInput* mGlobalSearchWhereInput{ nullptr };
	UIDropDownList* mGlobalSearchHistoryList{ nullptr };
	Uint32 mGlobalSearchHistoryOnItemSelectedCb{ 0 };
	struct SearchHistoryItem {
		std::string search;
		std::string filter;
		std::shared_ptr<ProjectSearch::ResultModel> result;
	};
	std::deque<SearchHistoryItem> mGlobalSearchHistory;
	bool mValueChanging{ false };
	ProjectSearch::SearchConfig mLastSearchConfig;
	ProjectSearch::FindData* mCurSearch{ nullptr };

	struct OpeningResult {
		std::string path;
		Variant line;
		Variant column;
		bool preview{ false };
	};
	// The last result opened by the user.
	OpeningResult mOpeningResult;

	void openResult( OpeningResult&& result );

	void onResultLoaded( UICodeEditor* editor, const OpeningResult& result );

	PluginRequestHandle processMessage( const PluginMessage& msg );

	void updateGlobalSearchHistory( std::shared_ptr<ProjectSearch::ResultModel> model,
									const std::string& search, const std::string& filter,
									bool searchReplace, bool searchAgain, bool escapeSequence );

	std::vector<GlobMatch> parseGlobMatches( const String& str );

	void replaceInFiles( std::string replaceText, std::shared_ptr<ProjectSearch::ResultModel> model,
						 std::function<void( int )> onDoneCb, bool bufferOnlyMode,
						 ProjectSearch::SearchConfig searchConfig );

	void processNextReplaceInBuffer( std::string&& replaceText,
									 ProjectSearch::SearchConfig&& searchConfig,
									 std::function<void( int )>&& onDoneCb, int count,
									 std::vector<ProjectSearch::ResultData>&& pendingRes,
									 bool hasCaptures );
};

} // namespace ecode

#endif // ECODE_GLOBALSEARCHCONTROLLER_HPP
