#pragma once

#include "../pluginmanager.hpp"
#include "acp/agentsession.hpp"
#include "llmchatcompletionrequest.hpp"
#include "llmcompaction.hpp"
#include "llmtools.hpp"
#include "localmodeldiscovery.hpp"
#include "protocol.hpp"

#include <eepp/scene/mainthreadlifetime.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/widgetcommandexecuter.hpp>

#include <eepp/core/containers.hpp>
#include <eepp/thirdparty/nlohmann/json_fwd.hpp>

namespace EE { namespace UI {
class UIWidget;
class UICodeEditor;
class UIScrollView;
class UISceneNode;
class UIDropDownList;
class UIPushButton;
class UITableView;
class UIVLinearLayoutCommandExecuter;
}} // namespace EE::UI

namespace EE { namespace Graphics {
class Drawable;
}} // namespace EE::Graphics

using namespace EE;
using namespace EE::UI;
using namespace EE::Graphics;

namespace ecode {

class AIAssistantPlugin;

class LLMChat {
  public:
	enum class Role {
		User,
		Assistant,
		System,
		Tool,
	};

	static const char* roleToString( Role role );

	static LLMChat::Role stringToRole( const std::string& roleStr );

	static LLMChat::Role stringToRole( UIPushButton* userBut );
};

class LLMChatUI : public UILinearLayout, public WidgetCommandExecuter {
	friend class AIAssistantPlugin;

  public:
	static LLMChatUI* New( PluginManager* manager ) { return eeNew( LLMChatUI, ( manager ) ); }

	virtual ~LLMChatUI();

	nlohmann::json serialize();

	std::string unserialize( const nlohmann::json& payload ); // returns the input value

	UISplitter* getSplitter() const;

	const LLMModel& getCurModel() const;

	const UUID& getUUID() const { return mUUID; }

	const std::string& getSummary() const { return mSummary; }

	long getTimestamp() const { return mTimestamp; }

	bool hasChat() const { return getTimestamp() && !getSummary().empty(); }

	std::string getNewFilePath( const std::string& uuid, const std::string& summary,
								bool isLocked ) const;

	std::string getFilePath() const;

	void updateTabTitle();

	void renameChat( const std::string& newName, bool invertLockedState = false );

	virtual Uint32 onKeyDown( const KeyEvent& event ) {
		return WidgetCommandExecuter::onKeyDown( event );
	}

	UICodeEditor* getChatInput() const { return mChatInput; }

	bool isLocked() const { return mChatLocked; }

	void setManager( PluginManager* manager );

	bool chatExistsInDisk() const;

	const std::string& getCurAgent() const { return mCurAgent; }

	bool isToolsEnabled() const { return mToolsEnabled; }

  protected:
	// What the file picker does with the chosen file: insert its contents, insert a link to it, or
	// replace the typed "@" with its path.
	enum class LocateMode : Uint8 { Attach, Link, Mention };

	enum class ToolStatus : Uint8 { Pending, Running, Done, Failed };

	struct ToolRun {
		LLMToolCall call;
		ToolStatus status{ ToolStatus::Pending };
		std::string result;
	};

	// What an assistant message had besides the text its bubble shows, and its tool calls.
	struct AssistantTurn {
		nlohmann::json message;
		std::string provider;
		std::vector<ToolRun> tools;
	};

	UUID mUUID;
	std::string mSummary;
	long mTimestamp{ 0 };
	PluginManager* mManager{ nullptr };
	MainThreadLifetime<LLMChatUI> mLifetime;
	CancellationSource mLocalModelCancel;
	Uint64 mLocalModelGeneration{ 0 };
	UISplitter* mChatSplitter{ nullptr };
	UIWidget* mChatsList{ nullptr };
	UICodeEditor* mChatInput{ nullptr };
	UIPushButton* mChatAdd{ nullptr };
	UIPushButton* mChatSettings{ nullptr };
	UIPushButton* mChatUserRole{ nullptr };
	UIPushButton* mChatRun{ nullptr };
	UIPushButton* mChatStop{ nullptr };
	UIPushButton* mChatHistory{ nullptr };
	UIPushButton* mChatMore{ nullptr };
	UIPushButton* mRefreshModels{ nullptr };
	UIPushButton* mChatAttach{ nullptr };
	UISelectButton* mChatPrivate{ nullptr };
	UISelectButton* mChatAgentMode{ nullptr };
	UISelectButton* mChatTools{ nullptr };
	UIScrollView* mChatScrollView{ nullptr };
	UIPushButton* mModelBtn{ nullptr };
	UIDropDownList* mReasoningEffort{ nullptr };
	UIPushButton* mAgentBtn{ nullptr };
	UIPushButton* mAgentConfigBtn{ nullptr };

	// Locate file
	UIVLinearLayoutCommandExecuter* mLocateBarLayout{ nullptr };
	UITextInput* mLocateInput{ nullptr };
	UITableView* mLocateTable{ nullptr };

	// Select model
	UIVLinearLayoutCommandExecuter* mLocateModelBarLayout{ nullptr };
	UITextInput* mLocateModelInput{ nullptr };
	UITableView* mLocateModelTable{ nullptr };

	// Select agent
	UIVLinearLayoutCommandExecuter* mLocateAgentBarLayout{ nullptr };
	UITextInput* mLocateAgentInput{ nullptr };
	UITableView* mLocateAgentTable{ nullptr };

	std::unique_ptr<LLMChatCompletionRequest> mRequest;
	std::unique_ptr<LLMChatCompletionRequest> mSummaryRequest;
	LLMProviders mProviders;
	LLMModel mCurModel;
	std::vector<LLMModel> mModels;

	std::map<std::string, ACPAgent> mAgents;
	std::string mCurAgent;

	struct SlashCommand {
		std::string name;
		std::string description;
	};
	std::vector<SlashCommand> mAvailableCommands;

	UnorderedMap<std::string, UIWidget*> mToolCallBubbles;
	UnorderedMap<std::string, UIWidget*> mTerminalBubbles;
	std::unique_ptr<acp::AgentSession> mAgentSession;
	UIWidget* mThinkingBubble{ nullptr };
	std::string mCurThinking;
	std::string mCurToolCall;
	bool mChatIsPrivate{ false };
	bool mIsAgentMode{ false };
	bool mChatLocked{ false };
	LocateMode mLocateMode{ LocateMode::Attach };
	bool mDisplayReasoning{ false };
	bool mInReasoning{ false };
	bool mReasoningEnabled{ false };
	std::string mSelectedReasoningEffort;
	std::size_t mReasoningBudgetTokens{ 0 };

	// Tools of the chats without an agent
	std::unique_ptr<LLMTools> mTools;
	UnorderedMap<UIWidget*, AssistantTurn> mAssistantTurns;
	// What the user allowed is only valid in the project where it was allowed.
	std::string mAllowedProject;
	UnorderedSet<std::string> mAllowedCommands;
	UnorderedSet<std::string> mAllowedPrefixes;
	CancellationSource mToolCancel;
	std::string mToolPrompt;
	UIWidget* mToolPermission{ nullptr };
	Uint64 mTurnGeneration{ 0 };
	Uint32 mToolRounds{ 0 };
	bool mToolsEnabled{ true };
	bool mToolsRunning{ false };
	bool mEditsAllowed{ false };
	bool mCommandsAllowed{ false };

	// The chats before the last one of these widgets are not sent: its summary replaces them.
	UnorderedMap<UIWidget*, LLMCompaction> mCompactions;
	// Tokens that the conversation used after it was compacted.
	std::size_t mCompactedTokens{ 0 };
	double mTokensPerByte{ 0.3 };

	LLMModel findModel( const std::string& provider, const std::string& model );

	LLMModel getDefaultModel();

	LLMChatUI( PluginManager* manager );

	AIAssistantPlugin* getPlugin() const;

	void showMsg( String msg );

	// The summary of a compacted conversation has to be merged before sending the prompt. Sources
	// gets the first widget of each message.
	LLMPrompt getPrompt( std::vector<UIWidget*>& sources );

	nlohmann::json chatToJson( bool forRequest, std::vector<UIWidget*>* sources = nullptr );

	std::string prepareApiUrl( const std::string& apiKey );

	void doRequest();

	// Sends the conversation to the model. A turn sends it again after each round of tools.
	void sendRequest( bool canCompact = true );

	std::string getRequestError( const std::string& statusDescription ) const;

	// Learns the size of the context from the error of a server that rejected a longer request.
	bool learnContextSize( std::size_t promptSize );

	void compactChat();

	// Asks for a summary of the messages before split, and continues the turn if it is automatic.
	void startCompaction( LLMPrompt&& prompt, const std::vector<UIWidget*>& sources,
						  std::size_t split, bool automatic );

	UIWidget* addCompaction();

	void setCompaction( UIWidget* widget, LLMCompaction&& compaction );

	void clearAllowed();

	void updateAllowedProject();

	void finishTurn( bool success );

	bool supportsTools() const;

	bool usesTools() const;

	void updateToolsControl();

	UIWidget* addToolStep( AssistantTurn&& turn );

	void updateToolStep( UIWidget* step );

	void runTool( UIWidget* step, std::size_t index );

	void approveTool( UIWidget* step, std::size_t index );

	void executeTool( UIWidget* step, std::size_t index );

	void finishTool( UIWidget* step, std::size_t index, LLMToolResult&& result );

	void stopTools();

	// Runs callback in the UI thread once the task completes, unless the turn was stopped.
	void onToolResult( LLMTools::ResultTask&& task,
					   std::function<void( LLMChatUI*, LLMToolResult&& )> callback );

	void doAgentRequest();

	void sendAgentPrompt();

	void toggleEnableChat( UIWidget* chat, bool enabled );

	void toggleEnableChats( bool enabled );

	DrawablePtr findIcon( const std::string& name, const size_t iconSize );

	UIWidget* addChatUI( LLMChat::Role role );

	UIWidget* addMarkdownBubble( const std::string& layout, const std::string& markdown );

	void addPlanBubble( const std::string& markdown );

	void addPlanUpdate( const nlohmann::json& msg );

	void addToolCallBubble( const std::string& markdown );

	void addToolCallUpdate( const nlohmann::json& msg );

	void addThinkingBubble();

	void updateThinkingBubble( std::string chunk );

	UIWidget* addPermissionUI( const std::string& description,
							   const std::vector<acp::PermissionOption>& options,
							   std::function<void( const std::string& optionId )> cb );

	void addPermissionUI( const acp::RequestPermissionRequest& req,
						  std::function<void( const acp::RequestPermissionResponse& )> cb );

	void cancelLocalModelRefresh();

	void refreshLocalModels();

	void applyDiscoveredLocalModels( LocalModelDiscovery::Batch&& batch );

	String getModelDisplayName( const LLMModel& model ) const;

	bool selectModel( std::optional<LLMModel> model );

	void updateReasoningControl();

	bool selectAgent( const std::string& agent );

	void rebuildModelList( bool keepUndiscoveredModel = true );

	void loadSelectAgent();

	void showSelectAgent();

	void initSelectAgent();

	void hideSelectAgent();

	void updateLocateAgentBarColumns();

	void updateAgentModeUI();

	void setupAgentSession();

	void resizeToFit( UICodeEditor* editor );

	void showSlashCommands();

	UIWidget* addChat( LLMChat::Role role, const std::string& conversation );

	void addChat( LLMChat::Role role, const String& conversation );

	void writeToLastChat( const std::string& text );

	void removeLastChat();

	void setProviders( LLMProviders&& providers, bool refreshModels = false );

	virtual Uint32 onMessage( const NodeMessage* );

	const LLMModel& getCheapestModelFromCurrentProvider() const;

	std::optional<LLMModel> getModel( const std::string& provider, const std::string& modelName );

	std::optional<LLMModel> getModel( Uint64 hash );

	void saveChat();

	void showChatHistory();

	void bindCmds( UICodeEditor* editor, bool bindToChatUI );

	void addKb( UICodeEditor* editor, std::string kb, const std::string& cmd,
				bool bindToChatUI = false, bool searchDefined = true );

	void deleteOldConversations( int days );

	void initAttachFile();

	void initSelectModel();

	void updateLocateBarColumns();

	void showAttachFile();

	void onChatInputText( const String& text );

	void insertFileLink( const std::string& path );

	void insertFileMention( const std::string& path );

	void hideAttachFile();

	void updateLocateModelBarColumns();

	void loadSelectModel();

	void showSelectModel();

	void hideSelectModel();

	void showAgentConfigWindow();

	void insertFileToDocument( std::string path, std::shared_ptr<TextDocument> cdoc );

	void replaceFileLinksToContents( std::string& text );

	nlohmann::json promptToContentBlocks( std::string text );

	void generateChatName( bool isRenaming );

	void regenerateChatName();

	void removeWaitingBubble();

	UIWidget* getLastConversation( bool skipEmpty = false ) const;
};

} // namespace ecode
