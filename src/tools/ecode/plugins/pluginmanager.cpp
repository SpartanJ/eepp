#include "pluginmanager.hpp"
#include "../filesystemlistener.hpp"
#include "plugin.hpp"
#include <eepp/system/filesystem.hpp>
#include <eepp/system/md5.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uitableview.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>

using json = nlohmann::json;

namespace ecode {

PluginManager::PluginManager( const std::string& resourcesPath, const std::string& pluginsPath,
							  const std::string& configPath, std::shared_ptr<ThreadPool> pool,
							  const OnLoadFileCb& loadFileCb, PluginContextProvider* context ) :
	mResourcesPath( resourcesPath ),
	mPluginsPath( pluginsPath ),
	mConfigPath( configPath ),
	mThreadPool( pool ),
	mPluginContext( context ),
	mLoadFileFn( loadFileCb ) {}

PluginManager::~PluginManager() {
	beginShutdown();
	for ( auto& plugin : mPlugins ) {
		Log::debug( "PluginManager: unloading plugin %s", plugin.second->getTitle() );
		unloadPlugin( plugin.second );
	}
	std::unique_lock<std::mutex> lock( mPendingUnloadsMutex );
	mPendingUnloadsCondition.wait( lock, [this] { return mPendingUnloads == 0; } );
}

bool PluginManager::isClosing() const {
	return mClosing;
}

void PluginManager::beginShutdown() {
	if ( mClosing )
		return;
	mClosing = true;
	mPluginReloadEnabled = false;
	unsubscribeFileSystemListener();
}

void PluginManager::registerPlugin( const PluginDefinition& def ) {
	mDefinitions[def.id] = def;
}

void PluginManager::setUIReady() {
	sendBroadcast( PluginMessageType::UIReady, PluginMessageFormat::Empty, nullptr );
}

void PluginManager::setUIThemeReloaded() {
	sendBroadcast( PluginMessageType::UIThemeReloaded, PluginMessageFormat::Empty, nullptr );
}

Plugin* ecode::PluginManager::get( const std::string& id ) {
	auto findIt = mPlugins.find( id );
	if ( findIt != mPlugins.end() )
		return findIt->second;
	return nullptr;
}

bool PluginManager::setEnabled( const std::string& id, bool enable, bool sync ) {
	if ( mClosing )
		return false;
	mPluginsEnabled[id] = enable;
	Plugin* plugin = get( id );
	if ( enable && plugin == nullptr && hasDefinition( id ) ) {
		Log::debug( "PluginManager: loading plugin %s", mDefinitions[id].name );
		Plugin* newPlugin = sync && mDefinitions[id].creatorSyncFn
								? mDefinitions[id].creatorSyncFn( this )
								: mDefinitions[id].creatorFn( this );
		mPlugins.insert( std::pair<std::string, Plugin*>( id, newPlugin ) );
		if ( onPluginEnabled )
			onPluginEnabled( newPlugin );
		return true;
	}
	if ( !enable && plugin != nullptr ) {
		Log::debug( "PluginManager: unloading plugin %s", mDefinitions[id].name );
		mPlugins.erase( id );
		unloadPlugin( plugin );
	}
	return false;
}

bool PluginManager::isEnabled( const std::string& id ) const {
	return mPluginsEnabled.find( id ) != mPluginsEnabled.end() ? mPluginsEnabled.at( id ) : false;
}

bool PluginManager::reload( const std::string& id ) {
	return reload( id, nullptr );
}

bool PluginManager::reload( const std::string& id,
							std::unique_ptr<Plugin::ConfigSnapshot> config ) {
	if ( mClosing )
		return false;
	if ( !isPluginReloadEnabled() ) {
		Log::warning( "PluginManager: tried to reload a plugin but plugin reload is not enabled." );
		return false;
	}
	if ( isEnabled( id ) ) {
		Log::warning( "PluginManager: reloading plugin %s from process %u", id.c_str(),
					  Sys::getProcessID() );
		setEnabled( id, false );
		mReloadConfig = std::move( config );
		setEnabled( id, true );
		mReloadConfig.reset();
		return true;
	}
	Log::warning( "PluginManager: tried to reload a plugin but plugin is not enabled." );
	return false;
}

const std::string& PluginManager::getResourcesPath() const {
	return mResourcesPath;
}

const std::string& PluginManager::getPluginsPath() const {
	return mPluginsPath;
}

const std::string& PluginManager::getConfigPath() const {
	return mConfigPath;
}

const std::map<std::string, bool>& PluginManager::getPluginsEnabled() const {
	return mPluginsEnabled;
}

void PluginManager::onNewEditor( UICodeEditor* editor ) {
	for ( auto& plugin : mPlugins )
		editor->registerPlugin( plugin.second );
}

void PluginManager::setPluginsEnabled( const std::map<std::string, bool>& pluginsEnabled,
									   bool sync ) {
	mPluginsEnabled = pluginsEnabled;
	for ( const auto& plugin : pluginsEnabled ) {
		if ( plugin.second && get( plugin.first ) == nullptr )
			setEnabled( plugin.first, true, sync );
	}
}

const std::shared_ptr<ThreadPool>& PluginManager::getThreadPool() const {
	return mThreadPool;
}

const std::map<std::string, PluginDefinition>& PluginManager::getDefinitions() const {
	return mDefinitions;
}

const PluginDefinition* PluginManager::getDefinitionIndex( const Int64& index ) const {
	const PluginDefinition* def = nullptr;
	Int64 i = 0;
	for ( const auto& curDef : mDefinitions ) {
		if ( index == i )
			def = &curDef.second;
		++i;
	}
	return def;
}

UICodeEditorSplitter* PluginManager::getSplitter() const {
	return mSplitter;
}

UISplitter* PluginManager::getMainSplitter() const {
	return mMainSplitter;
}

UISceneNode* PluginManager::getUISceneNode() const {
	return mSplitter ? mSplitter->getUISceneNode() : nullptr;
}

const std::string& PluginManager::getWorkspaceFolder() const {
	return mWorkspaceFolder;
}

void PluginManager::setWorkspaceFolder( const std::string& workspaceFolder ) {
	mWorkspaceFolder = workspaceFolder;
	json data{ { "folder", mWorkspaceFolder } };
	sendBroadcast( PluginMessageType::WorkspaceFolderChanged, PluginMessageFormat::JSON, &data );
	// Workspace-scoped plugin filters are snapshots. Re-register after plugins
	// receive the workspace notification and update their own paths.
	unsubscribeFileSystemListener();
	subscribeFileSystemListener();
}

PluginRequestHandle PluginManager::sendRequest( PluginMessageType type, PluginMessageFormat format,
												const void* data ) {
	if ( mClosing )
		return PluginRequestHandle::empty();
	SubscribedPlugins subscribedPlugins;
	{
		Lock l( mSubscribedPluginsMutex );
		subscribedPlugins = mSubscribedPlugins;
	}
	for ( const auto& plugin : subscribedPlugins ) {
		auto handle = plugin.second( { type, format, data } );
		if ( !handle.isEmpty() )
			return handle;
	}
	return PluginRequestHandle::empty();
}

PluginRequestHandle PluginManager::sendRequest( Plugin* pluginWho, PluginMessageType type,
												PluginMessageFormat format, const void* data ) {
	if ( mClosing )
		return PluginRequestHandle::empty();
	SubscribedPlugins subscribedPlugins;
	{
		Lock l( mSubscribedPluginsMutex );
		subscribedPlugins = mSubscribedPlugins;
	}
	for ( const auto& plugin : subscribedPlugins ) {
		if ( pluginWho->getId() != plugin.first ) {
			auto handle = plugin.second( { type, format, data } );
			if ( !handle.isEmpty() )
				return handle;
		}
	}
	return PluginRequestHandle::empty();
}

void PluginManager::sendResponse( Plugin* pluginWho, PluginMessageType type,
								  PluginMessageFormat format, const void* data,
								  const PluginIDType& responseID ) {
	if ( mClosing )
		return;
	SubscribedPlugins subscribedPlugins;
	{
		Lock l( mSubscribedPluginsMutex );
		subscribedPlugins = mSubscribedPlugins;
	}
	for ( const auto& plugin : subscribedPlugins )
		if ( pluginWho->getId() != plugin.first )
			plugin.second( { type, format, data, responseID } );
}

void PluginManager::sendBroadcast( Plugin* pluginWho, PluginMessageType type,
								   PluginMessageFormat format, const void* data ) {
	if ( mClosing )
		return;
	SubscribedPlugins subscribedPlugins;
	{
		Lock l( mSubscribedPluginsMutex );
		subscribedPlugins = mSubscribedPlugins;
	}
	for ( const auto& plugin : subscribedPlugins )
		if ( nullptr == pluginWho || pluginWho->getId() != plugin.first )
			plugin.second( { type, format, data, -1 } );
}

void PluginManager::subscribeMessages(
	const std::string& uniqueComponentId,
	std::function<PluginRequestHandle( const PluginMessage& )> cb ) {
	{
		Lock l( mSubscribedPluginsMutex );
		mSubscribedPlugins[uniqueComponentId] = cb;
	}
	if ( !mWorkspaceFolder.empty() ) {
		json data{ { "folder", mWorkspaceFolder } };
		cb( { PluginMessageType::WorkspaceFolderChanged, PluginMessageFormat::JSON, &data } );
	}
}

void PluginManager::unsubscribeMessages( const std::string& uniqueComponentId ) {
	if ( !mClosing ) {
		Lock l( mSubscribedPluginsMutex );
		mSubscribedPlugins.erase( uniqueComponentId );
	}
}

const PluginManager::OnLoadFileCb& PluginManager::getLoadFileFn() const {
	return mLoadFileFn;
}

bool PluginManager::isPluginReloadEnabled() const {
	return mPluginReloadEnabled;
}

void PluginManager::setPluginReloadEnabled( bool pluginReloadEnabled ) {
	mPluginReloadEnabled = pluginReloadEnabled;
}

void PluginManager::subscribeMessages(
	Plugin* plugin, std::function<PluginRequestHandle( const PluginMessage& )> cb ) {
	if ( plugin && !mWorkspaceFolder.empty() ) {
		std::string projectsPath( mConfigPath + "projects" + FileSystem::getOSSlash() );
		MD5::Result hash = MD5::fromString( mWorkspaceFolder );
		std::string projectPluginsStatePath( projectsPath + "plugins_state" +
											 FileSystem::getOSSlash() + hash.toHexString() +
											 FileSystem::getOSSlash() );
		plugin->onLoadProject( mWorkspaceFolder, projectPluginsStatePath );
	}
	subscribeMessages( plugin->getId(), cb );
}

void PluginManager::unsubscribeMessages( Plugin* plugin ) {
	unsubscribeMessages( plugin->getId() );
}

void PluginManager::setSplitter( UICodeEditorSplitter* splitter ) {
	mSplitter = splitter;
}

void PluginManager::setMainSplitter( UISplitter* splitter ) {
	mMainSplitter = splitter;
}

void PluginManager::setFileSystemListener( FileSystemListener* listener ) {
	if ( listener == mFileSystemListener )
		return;
	unsubscribeFileSystemListener();
	mFileSystemListener = listener;
	sendBroadcast( PluginMessageType::FileSystemListenerReady, PluginMessageFormat::Empty,
				   nullptr );
	subscribeFileSystemListener();
}

void PluginManager::subscribeFileSystemListener( Plugin* plugin ) {
	{
		Lock l( mPluginsFSSubsMutex );
		if ( !mPluginsFSSubs.insert( plugin ).second )
			return;
	}
	registerFileSystemListener( plugin );
}

void PluginManager::unsubscribeFileSystemListener( Plugin* plugin ) {
	Uint64 listenerId{ 0 };
	{
		Lock l( mPluginsFSSubsMutex );
		mPluginsFSSubs.erase( plugin );
		auto it = mPluginFSListenerIds.find( plugin );
		if ( it != mPluginFSListenerIds.end() ) {
			listenerId = it->second;
			mPluginFSListenerIds.erase( it );
		}
	}
	if ( listenerId != 0 && mFileSystemListener )
		mFileSystemListener->removeListener( listenerId );
}

void PluginManager::subscribeFileSystemListener() {
	if ( mFileSystemListener == nullptr )
		return;
	UnorderedSet<Plugin*> plugins;
	{
		Lock l( mPluginsFSSubsMutex );
		plugins = mPluginsFSSubs;
	}
	for ( Plugin* plugin : plugins )
		registerFileSystemListener( plugin );
}

void PluginManager::unsubscribeFileSystemListener() {
	std::vector<Uint64> listenerIds;
	{
		Lock l( mPluginsFSSubsMutex );
		listenerIds.reserve( mPluginFSListenerIds.size() );
		for ( const auto& listener : mPluginFSListenerIds )
			listenerIds.emplace_back( listener.second );
		mPluginFSListenerIds.clear();
	}
	if ( mFileSystemListener ) {
		for ( Uint64 listenerId : listenerIds )
			mFileSystemListener->removeListener( listenerId );
	}
}

void PluginManager::registerFileSystemListener( Plugin* plugin ) {
	if ( mFileSystemListener == nullptr )
		return;
	{
		Lock l( mPluginsFSSubsMutex );
		if ( mPluginsFSSubs.find( plugin ) == mPluginsFSSubs.end() ||
			 mPluginFSListenerIds.find( plugin ) != mPluginFSListenerIds.end() )
			return;
	}
	const Uint64 listenerId = mFileSystemListener->addListener(
		[plugin]( const FileEvent& ev, const FileInfo& file ) {
			plugin->onFileSystemEvent( ev, file );
		},
		plugin->getFileSystemListenerOptions() );
	bool removeListener{ false };
	{
		Lock l( mPluginsFSSubsMutex );
		if ( mPluginsFSSubs.find( plugin ) != mPluginsFSSubs.end() )
			mPluginFSListenerIds[plugin] = listenerId;
		else
			removeListener = true;
	}
	if ( removeListener )
		mFileSystemListener->removeListener( listenerId );
}

void PluginManager::unloadPlugin( Plugin* plugin ) {
	// Complete all application-facing teardown while virtual dispatch still reaches the complete
	// plugin type. The destructor below may run on a worker and must only release owned resources.
	unsubscribeFileSystemListener( plugin );
	{
		Lock l( mSubscribedPluginsMutex );
		mSubscribedPlugins.erase( plugin->getId() );
	}
	plugin->shutdown();
	if ( mClosing ) {
		eeDelete( plugin );
		return;
	}
	{
		std::lock_guard<std::mutex> lock( mPendingUnloadsMutex );
		++mPendingUnloads;
	}
	mThreadPool->run( [this, plugin] {
		eeDelete( plugin );
		{
			std::lock_guard<std::mutex> lock( mPendingUnloadsMutex );
			--mPendingUnloads;
		}
		mPendingUnloadsCondition.notify_one();
	} );
}

void PluginManager::sendBroadcast( const PluginMessageType& notification,
								   const PluginMessageFormat& format, void* data ) {
	if ( mClosing )
		return;
	SubscribedPlugins subscribedPlugins;
	{
		Lock l( mSubscribedPluginsMutex );
		subscribedPlugins = mSubscribedPlugins;
	}
	for ( const auto& plugin : subscribedPlugins )
		plugin.second( { notification, format, data, -1 } );
}

bool PluginManager::hasDefinition( const std::string& id ) {
	return mDefinitions.find( id ) != mDefinitions.end();
}

void PluginManager::forEachPlugin( std::function<void( Plugin* )> fn ) {
	for ( auto& plugin : mPlugins )
		fn( plugin.second );
}

std::shared_ptr<PluginsModel> PluginsModel::New( PluginManager* manager ) {
	return std::make_shared<PluginsModel>( manager );
}

PluginsModel::PluginsModel( PluginManager* manager ) : mManager( manager ) {
	auto ui = manager->getUISceneNode();
	mColumnNames[Columns::Id] = ui->i18n( "pluginsmodel_id", "Id" );
	mColumnNames[Columns::Title] = ui->i18n( "pluginsmodel_title", "Title" );
	mColumnNames[Columns::Enabled] = ui->i18n( "pluginsmodel_enabled", "Enabled" );
	mColumnNames[Columns::Description] = ui->i18n( "pluginsmodel_description", "Description" );
	mColumnNames[Columns::Version] = ui->i18n( "pluginsmodel_version", "Version" );
}

size_t PluginsModel::rowCount( const ModelIndex& ) const {
	return mManager->getDefinitions().size();
}

std::string PluginsModel::columnName( const size_t& col ) const {
	eeASSERT( col < mColumnNames.size() );
	return mColumnNames[col];
}

Variant PluginsModel::data( const ModelIndex& index, ModelRole role ) const {
	if ( role == ModelRole::Display ) {
		const PluginDefinition* def = mManager->getDefinitionIndex( index.row() );
		if ( def == nullptr )
			return {};
		switch ( index.column() ) {
			case Columns::Version:
				return Variant( def->version.getVersionString().c_str() );
			case Columns::Description:
				return Variant( def->description.c_str() );
			case Columns::Title:
				return Variant( def->name.c_str() );
			case Columns::Enabled:
				return Variant( mManager->isEnabled( def->id ) );
			case Columns::Id:
				return Variant( def->id.c_str() );
		}
	}
	return {};
}

PluginManager* PluginsModel::getManager() const {
	return mManager;
}

class UIPluginManagerTable : public UITableView {
  public:
	std::map<std::string, Uint32> readyCbs;
	bool mUpdatingEnabled{ false };

	UIPluginManagerTable() : UITableView() {
		setOnUpdateCellCb( [this]( UITableCell* cell, Model* model ) {
			if ( mUpdatingEnabled )
				return;
			if ( !cell->getTextView()->isType( UI_TYPE_CHECKBOX ) )
				return;
			UICheckBox* chk = cell->getTextView()->asType<UICheckBox>();
			PluginsModel* pModel = static_cast<PluginsModel*>( model );
			bool enabled = pModel
							   ->data( model->index( cell->getCurIndex().row(),
													 PluginsModel::Columns::Enabled ),
									   ModelRole::Display )
							   .asBool();
			if ( enabled != chk->isChecked() )
				chk->setChecked( enabled );
		} );
	}

	std::function<void( const std::string&, bool )> onModelEnabledChange;

	std::function<UITextView*( UIPushButton* )> getCheckBoxFn( const ModelIndex& index,
															   const PluginsModel* model ) {
		return [index, model, this]( UIPushButton* ) -> UITextView* {
			UICheckBox* chk = UICheckBox::New();
			chk->setChecked(
				model->data( model->index( index.row(), PluginsModel::Enabled ) ).asBool() );
			chk->setCheckMode( UICheckBox::Button );
			chk->on( Event::OnValueChange, [this, chk]( const Event* ) {
				if ( mUpdatingEnabled )
					return;
				BoolScopedOp op( mUpdatingEnabled, true );
				UITableCell* parent = chk->getParent()->asType<UITableCell>();
				auto index = parent->getCurIndex();
				UIPluginManagerTable* tableView =
					parent->getParent()->getParent()->asType<UIPluginManagerTable>();
				auto model = static_cast<PluginsModel*>( tableView->getModel() );
				bool checked = chk->isChecked();
				std::string id(
					model->data( model->index( index.row(), PluginsModel::Id ) ).asCStr() );
				model->getManager()->setEnabled( id, checked );
				if ( onModelEnabledChange )
					onModelEnabledChange( id, checked );
			} );
			return chk;
		};
	}

	UIWidget* createCell( UIWidget* rowWidget, const ModelIndex& index ) {
		if ( index.column() == PluginsModel::Title ) {
			UITableCell* widget = UITableCell::NewWithOpt(
				mTag + "::cell", getCheckBoxFn( index, (const PluginsModel*)getModel() ) );
			widget->getTextView()->setEnabled( true );
			return setupCell( widget, rowWidget, index );
		}
		return UITableView::createCell( rowWidget, index );
	}
};

UIWindow* UIPluginManager::New( UISceneNode* sceneNode, PluginManager* manager,
								std::function<void( const std::string& )> loadFileCb ) {
	if ( !UIWidgetCreator::isWidgetRegistered( "UIPluginManagerTable" ) )
		UIWidgetCreator::registerWidget( "UIPluginManagerTable",
										 [] { return eeNew( UIPluginManagerTable, () ); } );

	UIWindow* win = sceneNode
						->loadLayoutFromString( R"xml(
	<window
		id="plugin-manager-window"
		lw="800dp" lh="400dp"
		window-title="@string(plugin_manager, Plugins Manager)"
		window-flags="default|maximize|shadow"
		window-min-size="300dp 300dp">
		<vbox lw="mp" lh="mp" margin="8dp">
			<UIPluginManagerTable id="plugin-manager-table" lw="mp" lh="fixed" layout_weight="1" />
			<vbox lw="mp" lh="wc">
				<hbox margin-top="4dp" layout-gravity="right">
					<pushbutton id="plugin-manager-preferences" enabled="false" text="@string(preferences, Preferences)" />
					<pushbutton id="plugin-manager-close" text="@string(close, Close)" icon="close" margin-left="4dp" />
				</hbox>
			</vbox>
		</vbox>
	</window>
	)xml" )
						->asType<UIWindow>();
	UIWidget* cont = win->getContainer();
	UIPushButton* close = cont->find<UIPushButton>( "plugin-manager-close" );
	UIPushButton* prefs = cont->find<UIPushButton>( "plugin-manager-preferences" );
	UIPluginManagerTable* tv =
		win->getContainer()->find<UIPluginManagerTable>( "plugin-manager-table" );
	close->onClick( [win]( const MouseEvent* ) { win->closeWindow(); } );
	tv->setModel( PluginsModel::New( manager ) );
	tv->setColumnsVisible(
		{ PluginsModel::Title, PluginsModel::Description, PluginsModel::Version } );
	tv->setAutoColumnsWidth( true );
	tv->setFitAllColumnsToWidget( true );
	tv->setMainColumn( PluginsModel::Description );
	prefs->onClick( [tv, manager, loadFileCb]( const MouseEvent* event ) {
		if ( !tv->getSelection().isEmpty() ) {
			const PluginDefinition* def =
				manager->getDefinitionIndex( tv->getSelection().first().row() );
			if ( def == nullptr || !manager->isEnabled( def->id ) )
				return;
			auto* plugin = manager->get( def->id );
			if ( !plugin->hasFileConfig() )
				return;
			if ( FileSystem::fileExists( plugin->getFileConfigPath() ) )
				loadFileCb( plugin->getFileConfigPath() );
		}
	} );
	tv->setOnSelection( [prefs, manager]( const ModelIndex& index ) {
		const PluginDefinition* def = manager->getDefinitionIndex( index.row() );
		if ( def == nullptr )
			return;
		prefs->setEnabled( manager->isEnabled( def->id ) &&
						   manager->get( def->id )->hasFileConfig() );
	} );
	tv->onModelEnabledChange = [prefs, manager, tv]( const std::string& id, bool enabled ) {
		auto* plugin = manager->get( id );
		if ( enabled && !plugin->isReady() ) {
			tv->readyCbs[id] = plugin->addOnReadyCallback(
				[manager, prefs, tv]( UICodeEditorPlugin* plugin, const Uint32& cbId ) {
					prefs->runOnMainThread( [prefs, manager, plugin]() {
						prefs->setEnabled( manager->isEnabled( plugin->getId() ) &&
										   plugin->hasFileConfig() );
					} );
					tv->readyCbs.erase( plugin->getId() );
					plugin->removeReadyCallback( cbId );
				} );
		} else {
			prefs->setEnabled( enabled && plugin->hasFileConfig() );
		}
	};
	tv->on( Event::OnClose, [manager, tv]( const Event* ) {
		if ( tv->readyCbs.empty() )
			return;
		for ( const auto& cb : tv->readyCbs ) {
			auto* plugin = manager->get( cb.first );
			if ( plugin )
				plugin->removeReadyCallback( cb.second );
		}
	} );
	win->on( Event::KeyDown, [win]( const Event* event ) {
		const KeyEvent* kevent = event->asKeyEvent();
		if ( kevent->getKeyCode() == EE::Window::KEY_ESCAPE )
			win->close();
	} );
	win->center();
	win->on( Event::OnWindowReady, [close]( auto ) { close->setFocus(); } );
	return win;
}

} // namespace ecode
