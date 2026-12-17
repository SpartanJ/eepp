#ifndef ECODE_STATUSBUILDOUTPUTCONTROLLER_HPP
#define ECODE_STATUSBUILDOUTPUTCONTROLLER_HPP

#include "projectbuild.hpp"
#include "uistatusbar.hpp"
#include <eepp/scene/mainthreadlifetime.hpp>
#include <eepp/system/luapattern.hpp>
#include <eepp/ui/tools/uicodeeditorsplitter.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uirelativelayout.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uisplitter.hpp>
#include <eepp/ui/uitableview.hpp>
#include <optional>

using namespace EE;
using namespace EE::UI;
using namespace EE::UI::Tools;

namespace EE::UI {

class UIRelativeLayoutCommandExecuter;
class UIHLinearLayoutCommandExecuter;

} // namespace EE::UI

namespace ecode {

struct StatusMessage {
	ProjectOutputParserTypes type;
	String output;
	String message;
	std::string file;
	std::string fileName;
	Int64 line{ 0 };
	Int64 col{ 0 };
};

struct PatternHolder {
	LuaPatternStorage pattern;
	ProjectBuildOutputParserConfig config;
};

class StatusBuildOutputController : public StatusBarElement {
  public:
	StatusBuildOutputController( UISplitter* mainSplitter, UISceneNode* uiSceneNode,
								 PluginContextProvider* pluginContext );

	virtual ~StatusBuildOutputController();

	void registerEditor( UICodeEditor* editor );

	void updateErrorDisplay();

	void clearBuildDiagnostics();

	void cancelBuildDiagnostics();

	bool hasInlineDiagnostic( UICodeEditor* editor, Int64 line ) const;

	void runBuild( const std::string& buildName, const std::string& buildType,
				   const ProjectBuildOutputParser& outputParser = {}, bool isClean = false,
				   std::function<void( int exitStatus )> doneFn = {} );

	UIWidget* getWidget();

	UIWidget* createWidget();

	UICodeEditor* getContainer();

	void showIssues( bool focus = true );

	void showBuildOutput();

  protected:
	UIHLinearLayoutCommandExecuter* mContainer{ nullptr };
	UIRelativeLayoutCommandExecuter* mRelLayCE{ nullptr };
	UICodeEditor* mBuildOutput{ nullptr };
	UISelectButton* mButOutput{ nullptr };
	UISelectButton* mButIssues{ nullptr };
	UITableView* mTableIssues{ nullptr };
	UIPushButton* mClearButton{ nullptr };
	UIPushButton* mBuildButton{ nullptr };
	UIPushButton* mStopButton{ nullptr };
	UIPushButton* mFindButton{ nullptr };
	UIPushButton* mConfigureButton{ nullptr };

	std::vector<StatusMessage> mStatusResults;
	class BuildDiagnostics;
	std::unique_ptr<BuildDiagnostics> mDiagnostics;
	Uint64 mBuildGeneration{ 0 };
	bool mBuildCancelled{ false };
	bool mIssuesFromBuild{ false };
	bool mScrollLocked{ true };
	MainThreadLifetime<StatusBuildOutputController> mLifetime;

	void createContainer();

	UIPushButton* getBuildButton();

	UIPushButton* getBuildAndRunButton();

	UIPushButton* getCleanButton();

	static std::optional<StatusMessage>
	parseStatusResult( const std::vector<PatternHolder>& patterns, const std::string& text,
					   const std::string& workingDir );

	void appendStatusResults( std::vector<StatusMessage> messages );

	void suggestIssueFile( std::string reportedPath );

	void onLoadDone( const Variant& lineNum, const Variant& colNum );

	void setHeaderWidth();

	void updateSelectedDiagnostic();
};

} // namespace ecode

#endif // ECODE_STATUSBUILDOUTPUTCONTROLLER_HPP
