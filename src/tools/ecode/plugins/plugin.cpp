#include "plugin.hpp"
#include "pluginmanager.hpp"
#include <eepp/system/filesystem.hpp>
#include <eepp/ui/uieventdispatcher.hpp>
#include <eepp/ui/uilistview.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <stdexcept>

namespace ecode {

static constexpr auto CONFIG_RELOAD_DELAY = Milliseconds( 100 );

Plugin::Plugin( PluginManager* manager ) :
	mManager( manager ),
	mThreadPool( manager->getThreadPool() ),
	mReady( false ),  // All plugins will start as "not ready" until proven the contrary
	mLoading( true ), // All plugins will start as "loading" until the load is complete, this is to
					  // avoid concurrency issues
	mConfigSnapshot( std::move( manager->mReloadConfig ) ) {}

bool Plugin::isReady() const {
	return mReady;
}

bool Plugin::isLoading() const {
	return mLoading;
}

bool Plugin::isShuttingDown() const {
	return mShuttingDown;
}

void Plugin::shutdown() {
	if ( mShuttingDown.exchange( true ) )
		return;
	waitUntilLoaded();
	if ( auto* scene = getUISceneNode() )
		scene->removeActionsByTag( configReloadTag() );
	unsubscribeFileSystemListener();
	mManager->unsubscribeMessages( this );
	mUnregistering = true;
	unregisterEditors();
	mUnregistering = false;
}

bool Plugin::hasFileConfig() {
	return !mConfigPath.empty();
}

void Plugin::subscribeFileSystemListener() {
	mManager->subscribeFileSystemListener( this );
	if ( mConfigSnapshot ) {
		mConfigSnapshot.reset();
		// A write after the snapshot was read may have happened between subscriptions.
		if ( auto* scene = getUISceneNode() )
			scene->runOnMainThread( [this] { reloadConfig(); }, CONFIG_RELOAD_DELAY,
									configReloadTag() );
	}
}

void Plugin::unsubscribeFileSystemListener() {
	mManager->unsubscribeFileSystemListener( this );
}

std::string Plugin::getFileConfigPath() {
	return mConfigPath;
}

PluginManager* Plugin::getManager() const {
	return mManager;
}

PluginContextProvider* Plugin::getPluginContext() const {
	return mManager ? mManager->getPluginContext() : nullptr;
}

UISceneNode* Plugin::getUISceneNode() const {
	return mManager->getUISceneNode();
}

String Plugin::i18n( const std::string& key, const String& def ) const {
	return getManager()->getUISceneNode()->i18n( key, def );
}

UIIcon* Plugin::findIcon( const std::string& iconName ) {
	return getManager()->getUISceneNode()->findIcon( iconName );
}

DrawablePtr Plugin::iconDrawable( const std::string& iconName, Float dpSize ) {
	auto* scene = getUISceneNode();
	auto* icon = scene->findIcon( iconName );
	return icon ? icon->createDrawableDp( dpSize, scene->getPixelDensity() ) : DrawablePtr{};
}

void Plugin::showMessage( LSPMessageType type, const std::string& message,
						  const std::string& title ) {
	if ( !mManager )
		return;
	LSPShowMessageParams msgReq{ type, message, { { title } } };
	mManager->sendBroadcast( PluginMessageType::ShowMessage, PluginMessageFormat::ShowMessage,
							 &msgReq );
}

void Plugin::waitUntilLoaded() {
	while ( mLoading )
		Sys::sleep( Milliseconds( 1 ) );
}

void Plugin::onFileSystemEvent( const FileEvent& ev, const FileInfo& file ) {
	if ( mShuttingDown || !mManager->isPluginReloadEnabled() || mConfigPath.empty() ||
		 file.getFilepath() != mConfigPath )
		return;

	if ( ev.type != FileSystemEventType::Modified && ev.type != FileSystemEventType::Add &&
		 ev.type != FileSystemEventType::Moved )
		return;

	if ( auto* scene = getUISceneNode() )
		scene->debounce( [this] { reloadConfig(); }, CONFIG_RELOAD_DELAY, configReloadTag() );
}

Action::UniqueID Plugin::configReloadTag() const {
	return String::hash( "Plugin::reloadConfig" ) ^ reinterpret_cast<std::uintptr_t>( this );
}

void Plugin::reloadConfig() {
	if ( mShuttingDown || !mManager->isPluginReloadEnabled() )
		return;
	if ( isLoading() ) {
		getUISceneNode()->runOnMainThread( [this] { reloadConfig(); }, CONFIG_RELOAD_DELAY,
										   configReloadTag() );
		return;
	}
	if ( !isReady() )
		return;

	std::string contents;
	if ( !FileSystem::fileGet( mConfigPath, contents ) ||
		 getConfigFileHash() == String::hash( contents ) )
		return;

	using Type = nlohmann::json::value_t;
	const auto config = nlohmann::json::parse( contents, nullptr, false, true );
	if ( !config.is_object() )
		return;
	try {
		validateConfigFields( config,
							  { { "config", Type::object }, { "keybindings", Type::object } } );
		for ( const auto& [key, binding] : configSection( config, "keybindings" ).items() ) {
			if ( !binding.empty() )
				requireConfigType( binding, Type::string, key.c_str() );
		}
		validateConfigValues( config );
	} catch ( const std::exception& error ) {
		Log::warning( "Keeping current plugin settings for %s: %s", mConfigPath.c_str(),
					  error.what() );
		return;
	}

	// Load the bytes we validated even if the editor starts another write during plugin startup.
	mManager->reload( getId(), std::make_unique<ConfigSnapshot>(
								   ConfigSnapshot{ mConfigPath, std::move( contents ) } ) );
}

bool Plugin::hasConfigSnapshot( const std::string& path ) const {
	return mConfigSnapshot && mConfigSnapshot->path == path;
}

bool Plugin::configFileExists( const std::string& path ) const {
	return hasConfigSnapshot( path ) || FileSystem::fileExists( path );
}

bool Plugin::readConfigFile( const std::string& path, std::string& contents ) const {
	if ( !hasConfigSnapshot( path ) )
		return FileSystem::fileGet( path, contents );
	contents = mConfigSnapshot->contents;
	return true;
}

bool Plugin::writeConfigFile( const std::string& path, const std::string& contents ) const {
	// Hot reload applies defaults in memory. The disk may already contain a newer edit.
	return !hasConfigSnapshot( path ) && FileSystem::fileWrite( path, contents );
}

const nlohmann::json& Plugin::configSection( const nlohmann::json& config, const char* key ) {
	static const auto empty = nlohmann::json::object();
	const auto section = config.find( key );
	return section == config.end() ? empty : *section;
}

void Plugin::requireConfigType( const nlohmann::json& value, nlohmann::json::value_t type,
								const char* key ) {
	if ( value.type() != type &&
		 !( type == nlohmann::json::value_t::number_integer && value.is_number_integer() ) )
		throw std::runtime_error( std::string( "Invalid type for " ) + key );
}

void Plugin::validateConfigFields(
	const nlohmann::json& fields,
	std::initializer_list<std::pair<const char*, nlohmann::json::value_t>> types ) {
	for ( const auto& [key, type] : types ) {
		if ( auto field = fields.find( key ); field != fields.end() )
			requireConfigType( *field, type, key );
	}
}

void Plugin::validateStringList( const nlohmann::json& value, const char* key ) {
	if ( value.is_string() )
		return;
	requireConfigType( value, nlohmann::json::value_t::array, key );
	for ( const auto& entry : value )
		requireConfigType( entry, nlohmann::json::value_t::string, key );
}

FileSystemListenerOptions Plugin::getFileSystemListenerOptions() const {
	FileSystemListenerOptions options;
	FileSystemListenerFilter filter;
	filter.eventTypes = fileEventTypeMask( FileSystemEventType::Modified ) |
						fileEventTypeMask( FileSystemEventType::Add ) |
						fileEventTypeMask( FileSystemEventType::Moved );
	filter.path = mConfigPath;
	filter.pathMatch = FileEventPathMatch::Exact;
	options.filters.emplace_back( std::move( filter ) );
	return options;
}

void Plugin::setReady( Time loadTime ) {
	if ( mReady ) {
		if ( loadTime != Time::Zero ) {
			Log::info( "Plugin: %s (PID %u) loaded in %s", getTitle(), Sys::getProcessID(),
					   loadTime.toString() );
		} else {
			Log::info( "Plugin: %s (PID %u) loaded", getTitle(), Sys::getProcessID() );
		}
	}
}

bool Plugin::editorExists( UICodeEditor* editor ) {
	return mManager->getSplitter() && mManager->getSplitter()->editorExists( editor );
}

UIListView* Plugin::createListViewHelper( UICodeEditor* editor, std::shared_ptr<Model> model,
										  const ModelEventCallback& onModelEventCb ) {
	auto lvs = editor->findAllByClass( "editor_listview" );
	for ( auto* ilv : lvs )
		ilv->close();
	UIListView* lv = UIListView::New();
	lv->setParent( editor );
	lv->addClass( "editor_listview" );
	lv->setVisible( true );
	lv->reloadStyle( true, true, true );
	lv->setAutoExpandOnSingleColumn( false );
	lv->setModel( model );
	Float colWidth = lv->getMaxColumnContentWidth( 0 ) + PixelDensity::dpToPx( 4 );
	auto updateBounds = [lv, editor, colWidth] {
		if ( lv->isClosing() )
			return;
		Float contentHeight = lv->getContentSize().y;
		Float maxHeight = lv->getRowHeight() * 8;
		const auto& padding = lv->getPixelsPadding();
		Float height = std::min( contentHeight, maxHeight ) + padding.Top + padding.Bottom;
		bool needsVScroll = contentHeight > maxHeight;
		Float width = colWidth + padding.Left + padding.Right +
					  ( needsVScroll ? lv->getVerticalScrollBar()->getPixelsSize().getWidth() : 0 );
		lv->setPixelsSize( { width, height } );
		lv->setColumnWidth( 0, colWidth );
		lv->setScrollMode( needsVScroll ? ScrollBarMode::Auto : ScrollBarMode::AlwaysOff,
						   ScrollBarMode::AlwaysOff );
		auto pos =
			editor->getRelativeScreenPosition( editor->getDocumentRef()->getSelection().start() );
		lv->setPixelsPosition( { pos.x, pos.y + editor->getLineHeight() } );
		if ( !editor->getLocalBounds().contains(
				 lv->getLocalBounds().setPosition( lv->getPixelsPosition() ) ) ) {
			lv->setPixelsPosition( { pos.x, pos.y - lv->getPixelsSize().getHeight() } );
		}
	};
	updateBounds();
	// Cell measurement queues automatic row-height resolution. Resize again after it runs.
	lv->runOnMainThread( updateBounds );
	lv->on( Event::OnModelEvent, [onModelEventCb]( const Event* event ) {
		const ModelEvent* modelEvent = static_cast<const ModelEvent*>( event );
		if ( onModelEventCb )
			onModelEventCb( modelEvent );
	} );
	lv->setSelection( model->index( 0 ) );
	lv->setFocus();
	return lv;
}

void Plugin::createListView( UICodeEditor* editor, std::shared_ptr<Model> model,
							 const ModelEventCallback& onModelEventCb,
							 const std::function<void( UIListView* )> onCreateCb ) {
	UICodeEditorSplitter* splitter = getManager()->getSplitter();

	if ( nullptr == splitter || !editorExists( editor ) ) {
		if ( editor->getId().empty() )
			return;

		UISceneNode* uiSceneNode = getUISceneNode();
		editor->runOnMainThread( [model, editor, onModelEventCb, onCreateCb, uiSceneNode] {
			UIListView* lv = createListViewHelper( editor, model, onModelEventCb );
			std::string id = editor->getId();
			if ( onCreateCb )
				onCreateCb( lv );
			Uint32 focusCb = lv->getUISceneNode()->getUIEventDispatcher()->addFocusEventCallback(
				[lv]( const auto&, Node* focus, Node* ) {
					if ( !lv->inParentTreeOf( focus ) && !lv->isClosing() )
						lv->close();
				} );
			Uint32 cursorCb = editor->on( Event::OnCursorPosChange,
										  [lv, editor, id, uiSceneNode]( const Event* ) {
											  if ( !lv->isClosing() ) {
												  lv->close();
												  if ( uiSceneNode->find( id ) )
													  editor->setFocus();
											  }
										  } );
			lv->on( Event::KeyDown, [lv, uiSceneNode, editor, id]( const Event* event ) {
				if ( event->asKeyEvent()->getKeyCode() == EE::Window::KEY_ESCAPE &&
					 !lv->isClosing() )
					lv->close();
				if ( uiSceneNode->find( id ) )
					editor->setFocus();
			} );
			lv->on( Event::OnClose, [lv, editor, cursorCb, focusCb]( const Event* ) {
				lv->getUISceneNode()->getUIEventDispatcher()->removeFocusEventCallback( focusCb );
				editor->removeEventListener( cursorCb );
			} );
		} );
		return;
	}

	editor->runOnMainThread( [model, editor, splitter, onModelEventCb, onCreateCb] {
		UIListView* lv = createListViewHelper( editor, model, onModelEventCb );
		if ( onCreateCb )
			onCreateCb( lv );
		Uint32 focusCb = lv->getUISceneNode()->getUIEventDispatcher()->addFocusEventCallback(
			[lv]( const auto&, Node* focus, Node* ) {
				if ( !lv->inParentTreeOf( focus ) && !lv->isClosing() )
					lv->close();
			} );
		Uint32 cursorCb =
			editor->on( Event::OnCursorPosChange, [lv, editor, splitter]( const Event* ) {
				if ( !lv->isClosing() ) {
					lv->close();
					if ( splitter->editorExists( editor ) )
						editor->setFocus();
				}
			} );
		lv->on( Event::KeyDown, [lv, splitter, editor]( const Event* event ) {
			if ( event->asKeyEvent()->getKeyCode() == EE::Window::KEY_ESCAPE && !lv->isClosing() )
				lv->close();
			if ( splitter->editorExists( editor ) )
				editor->setFocus();
		} );
		lv->on( Event::OnClose, [lv, editor, cursorCb, focusCb]( const Event* ) {
			lv->getUISceneNode()->getUIEventDispatcher()->removeFocusEventCallback( focusCb );
			editor->removeEventListener( cursorCb );
		} );
	} );
}

PluginBase::~PluginBase() {
	mShuttingDown = true;
}

void PluginBase::onRegister( UICodeEditor* editor ) {
	Lock l( mMutex );

	std::vector<Uint32> listeners;

	listeners.push_back( editor->on( Event::OnDocumentLoaded, [this, editor]( const Event* event ) {
		Lock l( mMutex );
		const DocEvent* docEvent = static_cast<const DocEvent*>( event );
		mDocs.insert( docEvent->getDoc() );
		mEditorDocs[editor] = docEvent->getDoc();
		onDocumentLoaded( docEvent->getDoc() );
	} ) );

	listeners.push_back( editor->on( Event::OnDocumentClosed, [this]( const Event* event ) {
		{
			Lock l( mMutex );
			const DocEvent* docEvent = static_cast<const DocEvent*>( event );
			TextDocument* doc = docEvent->getDoc();
			onDocumentClosed( doc );
			onUnregisterDocument( doc );
			mDocs.erase( doc );
		}
	} ) );

	listeners.push_back( editor->on( Event::OnDocumentChanged, [this, editor]( const Event* ) {
		TextDocument* oldDoc = mEditorDocs[editor];
		TextDocument* newDoc = editor->getDocumentRef().get();
		Lock l( mMutex );
		mDocs.erase( oldDoc );
		mDocs.insert( newDoc );
		mEditorDocs[editor] = newDoc;
		onDocumentChanged( editor, oldDoc );
	} ) );

	onRegisterListeners( editor, listeners );

	mEditors.insert( { editor, listeners } );
	if ( mDocs.count( editor->getDocumentRef().get() ) == 0 ) {
		mDocs.insert( editor->getDocumentRef().get() );
		onRegisterDocument( editor->getDocumentRef().get() );
	}
	mEditorDocs[editor] = editor->getDocumentRef().get();

	onRegisterEditor( editor );
}

void PluginBase::onUnregister( UICodeEditor* editor ) {
	onBeforeUnregister( editor );
	if ( mShuttingDown && !mUnregistering )
		return;
	Lock l( mMutex );
	TextDocument* doc = mEditorDocs[editor];
	auto cbs = mEditors[editor];
	for ( auto listener : cbs )
		editor->removeEventListener( listener );
	onUnregisterEditor( editor );
	mEditors.erase( editor );
	mEditorDocs.erase( editor );
	for ( auto editorIt : mEditorDocs )
		if ( editorIt.second == doc )
			return;

	onUnregisterDocument( doc );

	mDocs.erase( doc );
}

void PluginBase::onBeforeUnregister( UICodeEditor* editor ) {
	for ( auto& kb : mKeyBindings )
		editor->getKeyBindings().removeCommandKeybind( kb.first );
}

void PluginBase::onRegisterEditor( UICodeEditor* editor ) {
	for ( auto& kb : mKeyBindings ) {
		if ( !kb.second.empty() )
			editor->getKeyBindings().addKeybindString( kb.second, kb.first );
	}
}

void PluginBase::onUnregisterDocument( TextDocument* doc ) {
	for ( auto& kb : mKeyBindings )
		doc->removeCommand( kb.first );
}

void PluginBase::unregisterEditors() {
	while ( !mEditors.empty() )
		mEditors.begin()->first->unregisterPlugin( this );
}

} // namespace ecode
