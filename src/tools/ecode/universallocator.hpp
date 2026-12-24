#ifndef ECODE_UNIVERSALLOCATOR_HPP
#define ECODE_UNIVERSALLOCATOR_HPP

#include "commandpalette.hpp"
#include "plugins/pluginmanager.hpp"
#include "projectdirectorytree.hpp"
#include "widgetcommandexecuter.hpp"
#include <eepp/core/string.hpp>
#include <eepp/scene/mainthreadlifetime.hpp>
#include <eepp/system/mutex.hpp>
#include <eepp/ui/models/itemlistmodel.hpp>
#include <eepp/ui/models/model.hpp>
#include <tuple>
#include <unordered_map>

namespace EE::UI {

class UICodeEditor;
class UISceneNode;
class UITableView;
class UITextInput;

} // namespace EE::UI

namespace EE::UI::Abstract {

class ModelEvent;

} // namespace EE::UI::Abstract

namespace EE::UI::Models {

class Variant;

} // namespace EE::UI::Models

namespace EE::UI::Tools {

class UICodeEditorSplitter;

} // namespace EE::UI::Tools

using namespace EE;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::Tools;

namespace ecode {

class App;
class LSPSymbolInfoModel;
class OpenDocumentsModel;

class UniversalLocator {
  public:
	struct LocatorProvider {
		using ModelReadyFn = std::function<void( std::shared_ptr<Model> )>;
		using ModelFn = std::function<void( const String&, ModelReadyFn )>;

		LocatorProvider(
			String&& symbol, String&& description, std::function<bool( const String& )> switchFn,
			std::function<void( const Variant& var, const ModelEvent* modelEvent )> openFn,
			std::function<bool( const String& )> pressEnterFn = nullptr, bool projectNeeded = true,
			bool spaceOptional = false, ModelFn modelFn = nullptr ) :
			symbol( std::move( symbol ) ),
			symbolTrigger( this->symbol + " " ),
			description( std::move( description ) ),
			switchFn( std::move( switchFn ) ),
			openFn( std::move( openFn ) ),
			pressEnterFn( std::move( pressEnterFn ) ),
			projectNeeded( projectNeeded ),
			spaceOptional( spaceOptional ),
			modelFn( std::move( modelFn ) ) {}

		bool matches( const String& txt ) const {
			return String::startsWith( txt, symbolTrigger ) ||
				   ( spaceOptional && String::startsWith( txt, symbol ) );
		}

		size_t triggerSize( const String& txt ) const {
			return String::startsWith( txt, symbolTrigger ) ? symbolTrigger.size() : symbol.size();
		}

		String symbol;
		String symbolTrigger;
		String description;
		std::function<bool( const String& )> switchFn;
		std::function<void( const Variant&, const ModelEvent* )> openFn;
		std::function<bool( const String& )> pressEnterFn{ nullptr };
		bool projectNeeded{ true };
		bool spaceOptional{ false };
		ModelFn modelFn;
		Uint64 id{ 0 };
	};

	UniversalLocator( UICodeEditorSplitter* editorSplitter, UISceneNode* sceneNode, App* app );

	void initLocateBar( UILocateBar* locateBar, UITextInput* locateInput );

	void showLocateBar( bool useGlob = false );

	void hideLocateBar();

	void toggleLocateBar();

	void showCommandPalette();

	void goToLine();

	void updateFilesTable( bool useGlob = false );

	void updateCommandPaletteTable();

	void showLocateTable();

	void showLocateTableGlob();

	void showWorkspaceSymbol();

	void showDocumentSymbol();

	void onCodeEditorFocusChange( UICodeEditor* editor );

	bool usesProjectTreeContext() const;

	void showOpenDocuments();

	void showSwitchBuild();

	void showSwitchBuildType();

	void showSwitchRunTarget();

	void showSwitchFileType();

	void showCalculator();

	/** Registers a locator provider and returns its opaque ownership handle, or zero when the
	 * provider is invalid or its symbol is already registered. */
	Uint64 registerLocatorProvider( LocatorProvider provider );

	/** Unregisters the locator provider associated with @p providerId. */
	bool unregisterLocatorProvider( Uint64 providerId );

  protected:
	UILocateBar* mLocateBarLayout{ nullptr };
	UITableView* mLocateTable{ nullptr };
	UITextInput* mLocateInput{ nullptr };
	UICodeEditorSplitter* mSplitter{ nullptr };
	UISceneNode* mUISceneNode{ nullptr };
	MainThreadLifetime<UniversalLocator> mLifetime;
	std::shared_ptr<LSPSymbolInfoModel> mWorkspaceSymbolModel{ nullptr };
	std::string mWorkspaceSymbolQuery;
	App* mApp{ nullptr };
	CommandPalette mCommandPalette;
	bool mOpenedFromProjectTree{ false };
	std::string mCurDocURI;
	std::string mCurDocQuery;
	std::shared_ptr<LSPSymbolInfoModel> mTextDocumentSymbolModel{ nullptr };
	std::shared_ptr<OpenDocumentsModel> mOpenDocumentsModel{ nullptr };
	PluginIDType mQueryWorkspaceLastId;
	std::vector<LocatorProvider> mLocatorProviders;
	mutable Mutex mLocatorProvidersMutex;
	Uint64 mLastLocatorProviderId{ 0 };
	Uint64 mLocatorModelGeneration{ 0 };
	std::unordered_map<std::string, double> mCalculatorVariables;
	std::vector<std::tuple<std::string, std::string, std::string>> mCalculatorHistory;

	void updateLocateBar();

	void updateLocateBarSync();

	void showBar();

	PluginRequestHandle processResponse( const PluginMessage& msg );

	void updateWorkspaceSymbol( const LSPSymbolInformationList& info );

	void updateDocumentSymbol( const LSPSymbolInformationList& info );

	void updateOpenDocumentsTable();

	void updateSwitchBuildTable();

	void updateSwitchBuildTypeTable();

	void updateSwitchRunTargetTable();

	void updateSwitchFileTypeTable();

	void requestWorkspaceSymbol();

	void requestDocumentSymbol();

	std::string getCurDocURI();

	std::vector<ProjectDirectoryTree::CommandInfo> getLocatorCommands() const;

	std::shared_ptr<LSPSymbolInfoModel> emptyModel( const String& defTxt,
													const std::string& query = "" );

	std::shared_ptr<FileListModel> openDocumentsModel( const std::string& pattern );

	std::shared_ptr<ItemListOwnerModel<std::string>> openBuildModel( const std::string& pattern );

	std::shared_ptr<ItemListOwnerModel<std::string>>
	openBuildTypeModel( const std::string& pattern );

	std::shared_ptr<ItemListOwnerModel<std::string>>
	openRunTargetModel( const std::string& pattern );

	std::shared_ptr<ItemListOwnerModel<std::string>>
	openFileTypeModel( const std::string& pattern );

	void updateCalculatorTable();

	bool saveCalculatorResult();

	bool openCalculatorHistorySelection();

	bool findCapability( PluginCapability );

	String getDefQueryText( PluginCapability );

	nlohmann::json pluginID( const PluginIDType& id );

	bool isCommand( const std::string& filename );

	std::optional<LocatorProvider> getLocator( const String& txt );

	bool isLocator( const String& txt );

	bool tryLocator( const String& txt );

	bool openLocator( const String& txt, const Variant& vName, const ModelEvent* modelEvent );

	bool pressEnterLocator( const String& txt );
};

} // namespace ecode

#endif // ECODE_UNIVERSALLOCATOR_HPP
