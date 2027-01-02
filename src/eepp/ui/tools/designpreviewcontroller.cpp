#include <algorithm>
#include <atomic>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/md5.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <eepp/ui/tools/designpreviewcontroller.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>

using namespace EE::System;
using namespace EE::UI::Doc;
using EE::Network::URI;

namespace EE { namespace UI { namespace Tools {
namespace {

bool affectsPath( const std::string& file, const std::string& path ) {
	if ( file == path )
		return true;
	auto base = path;
	FileSystem::dirAddSlashAtEnd( base );
	return file.compare( 0, base.size(), base ) == 0;
}

/** File events consumed by one refresh. */
struct FileChanges {
	SmallVector<std::string, 4> files;
	bool all{ false };

	template <typename Paths> bool affect( const Paths& paths ) const {
		if ( all )
			return !paths.empty();
		for ( const auto& file : files ) {
			for ( const auto& path : paths ) {
				if ( affectsPath( file, path ) )
					return true;
			}
		}
		return false;
	}

	bool affect( const DesignProject::Resources& resources ) const {
		return affect( resources.fonts ) || affect( resources.images ) ||
			   affect( resources.themes );
	}
};

struct ChangeSignal {
	std::mutex mutex;
	FileChanges pending;
	std::atomic<Uint64> revision{ 0 };
	std::atomic<bool> forceRebuild{ false };

	void fileChanged( const URI& uri ) {
		auto path = uri.getFSPath();
		{
			std::lock_guard<std::mutex> lock( mutex );
			auto& files = pending.files;
			if ( files.size() >= 64 )
				pending.all = true;
			else if ( std::find( files.begin(), files.end(), path ) == files.end() )
				files.emplace_back( std::move( path ) );
		}
		changed();
	}

	void changed() { revision.fetch_add( 1, std::memory_order_relaxed ); }

	FileChanges takeFileChanges() {
		std::lock_guard<std::mutex> lock( mutex );
		return std::exchange( pending, {} );
	}
};

class DocumentBinding : public TextDocument::Client {
  public:
	DocumentBinding( const std::shared_ptr<TextDocument>& doc,
					 const std::shared_ptr<ChangeSignal>& signal, bool pin = false ) :
		document( doc ), pinned( pin ), mSignal( signal ) {
		doc->registerClient( this );
	}

	~DocumentBinding() {
		if ( auto doc = document.lock() )
			doc->unregisterClient( this );
	}

	void onDocumentLoaded( TextDocument* doc ) override { onDocumentMoved( doc ); }

	void onDocumentTextChanged( const DocumentContentChange& ) override { changed(); }

	void onDocumentUndoRedo( const TextDocument::UndoRedo& ) override { changed(); }

	void onDocumentCursorChange( const TextPosition& ) override {}

	void onDocumentSelectionChange( const TextRange& ) override {}

	void onDocumentLineCountChange( const size_t&, const size_t& ) override {}

	void onDocumentLineChanged( const Int64& ) override {}

	void onDocumentSaved( TextDocument* doc ) override {
		// save(path) changes the URI but emits Saved rather than Moved.
		onDocumentMoved( doc );
	}

	void onDocumentClosed( TextDocument* ) override { changed(); }

	void onDocumentDirtyOnFileSystem( TextDocument* ) override { changed(); }

	void onDocumentMoved( TextDocument* ) override {
		uriChanged.store( true, std::memory_order_release );
		changed();
	}

	void onDocumentReset( TextDocument* ) override { changed(); }

	void onDocumentReloaded( TextDocument* ) override { changed(); }

	Client::Type getTextDocumentClientType() override { return Client::Auxiliary; }

	std::weak_ptr<TextDocument> document;
	std::atomic<bool> uriChanged{ false };
	bool pinned{ false };

  private:
	std::shared_ptr<ChangeSignal> mSignal;

	void changed() { mSignal->changed(); }
};

struct Source {
	URI uri;
	std::unique_ptr<DocumentBinding> binding;

	bool synchronizeURI() {
		if ( !binding || !binding->uriChanged.exchange( false, std::memory_order_acquire ) )
			return false;
		if ( auto doc = binding->document.lock() ) {
			TextDocument::ScopedReadLock lock( *doc );
			const URI updated = doc->hasFilepath() ? URI::fromFSPath( doc->getFilePath() ) : uri;
			if ( uri == updated )
				return false;
			uri = updated;
			return true;
		}
		return false;
	}
};

template <typename A, typename B> bool sameList( const A& a, const B& b ) {
	return a.size() == b.size() && std::equal( a.begin(), a.end(), b.begin() );
}

URI documentURI( const TextDocument& doc ) {
	TextDocument::ScopedReadLock lock( doc );
	if ( doc.hasFilepath() )
		return URI::fromFSPath( doc.getFilePath() );
	if ( !doc.getLoadingFilePath().empty() )
		return URI::fromFSPath( doc.getLoadingFilePath() );
	return doc.getURI();
}

} // namespace

struct DesignPreviewController::Impl {
	enum class ReadResult { Ok, Loading, Failed };

	/** Everything the view needs for a rebuild, read before touching it. */
	struct Inputs {
		URI base;
		std::string layout;
		SmallVector<UIDesignPreview::StyleSource, 4> styles;

		std::size_t fingerprint() const {
			std::size_t seed = 0;
			auto add = [&seed]( std::string_view value ) {
				seed = hashCombine( seed, std::hash<std::string_view>{}( value ) );
			};
			add( base.toString() );
			add( layout );
			for ( const auto& style : styles ) {
				add( style.uri.toString() );
				add( style.contents );
			}
			return seed;
		}
	};

	UIDesignPreview& view;
	Source layout;
	Source projectSource;
	SmallVector<Source, 2> themes;
	/** Active author styles, derived from the project and the host's attached styles. */
	SmallVector<Source, 2> styles;
	SmallVector<URI, 2> attachedStyles;
	DesignProject project;
	DesignProject::Resources additionalResources;
	HostServices services;
	Disconnect documentSubscription;
	Disconnect fileSubscription;
	SmallVector<std::string, 4> watchedPaths;
	Changed stateChanged;
	UIThemePtr baseTheme;
	std::shared_ptr<ChangeSignal> signal{ std::make_shared<ChangeSignal>() };
	URI resourceBase;
	std::string error;
	std::string projectXML;
	Clock clock;
	Time delay{ Milliseconds( 350 ) };
	Uint64 observedRevision{ 0 };
	Uint64 refreshCount{ 0 };
	std::size_t renderedFingerprint{ 0 };
	std::optional<Sizef> viewportOverride;
	bool useBaseTheme{ true };
	bool useViewport{ true };
	bool replaceProjectStyles{ false };
	bool dirty{ false };
	// Work that stays pending until the step that handles it succeeds.
	bool resourcesDirty{ true };
	bool projectDirty{ false };
	bool rebuild{ true };

	explicit Impl( UIDesignPreview& view ) : view( view ) {}

	void notify() {
		if ( stateChanged )
			stateChanged();
	}

	void report( const std::string& message ) {
		if ( !error.empty() )
			error += '\n';
		error += message;
	}

	void disconnect() {
		if ( documentSubscription )
			std::exchange( documentSubscription, {} )();
		if ( fileSubscription )
			std::exchange( fileSubscription, {} )();
		watchedPaths.clear();
	}

	Sizef viewportSize() const { return viewportOverride.value_or( project.viewport ); }

	bool usesViewport() const {
		const Sizef size = viewportSize();
		return useViewport && size.x > 0 && size.y > 0;
	}

	void applyViewport() { view.setViewportSize( usesViewport() ? viewportSize() : Sizef{} ); }

	void resolve( Source& source ) {
		if ( !services.findDocument || source.uri.empty() )
			return;
		auto doc = services.findDocument( source.uri );
		// An explicit untitled binding may not belong to the host registry yet.
		if ( !doc && source.binding && source.binding->pinned &&
			 !source.binding->document.expired() )
			return;
		if ( source.binding && source.binding->document.lock() == doc )
			return;
		source.binding.reset();
		if ( doc )
			source.binding = std::make_unique<DocumentBinding>( doc, signal );
	}

	/** Reports the error unless the source was read. */
	ReadResult read( Source& source, std::string& contents ) {
		resolve( source );
		if ( source.binding ) {
			if ( auto doc = source.binding->document.lock() ) {
				if ( doc->isLoading() ) {
					report( "Preview source is still loading: " + source.uri.toString() );
					return ReadResult::Loading;
				}
				doc->toUtf8String( contents );
				return ReadResult::Ok;
			}
		}
		if ( source.uri.getScheme() == "file" &&
			 FileSystem::fileGet( source.uri.getFSPath(), contents ) )
			return ReadResult::Ok;
		report( "Couldn't read preview source: " + source.uri.toString() );
		return ReadResult::Failed;
	}

	void reloadClean( Source& source, const FileChanges& changes ) {
		if ( !services.reloadUnmodifiedDocuments || !source.binding )
			return;
		if ( !changes.all && std::find( changes.files.begin(), changes.files.end(),
										source.uri.getFSPath() ) == changes.files.end() )
			return;
		auto doc = source.binding->document.lock();
		if ( doc && !doc->isLoading() && !doc->isDirty() && doc->hasFilepath() &&
			 FileSystem::fileExists( doc->getFilePath() ) &&
			 MD5::fromFile( doc->getFilePath() ).digest != doc->getHash() )
			doc->reload();
	}

	void setSources( SmallVector<Source, 2>& target, const SmallVector<URI, 2>& uris ) {
		SmallVector<Source, 2> previous = std::move( target );
		target.clear();
		for ( const auto& uri : uris ) {
			if ( uri.empty() )
				continue;
			if ( std::find_if( target.begin(), target.end(), [&]( const Source& source ) {
					 return source.uri == uri;
				 } ) != target.end() )
				continue;
			target.emplace_back();
			target.back().uri = uri;
			auto it = std::find_if( previous.begin(), previous.end(),
									[&]( const Source& source ) { return source.uri == uri; } );
			if ( it != previous.end() )
				target.back().binding = std::move( it->binding );
			resolve( target.back() );
		}
	}

	void updateStyles() {
		SmallVector<URI, 2> uris;
		if ( !replaceProjectStyles )
			uris = project.styles;
		uris.insert( uris.end(), attachedStyles.begin(), attachedStyles.end() );
		setSources( styles, uris );
	}

	bool hasLayout( const URI& uri ) const {
		return std::find( project.layouts.begin(), project.layouts.end(), uri ) !=
			   project.layouts.end();
	}

	void updateSubscriptions();

	/** Follows renamed documents and availability, and applies the clean reload policy. */
	void synchronizeSources( const FileChanges& changes );

	/** Reparses a changed manifest. A broken one is reported and keeps the last valid project. */
	void refreshProject();

	void commitProject( DesignProject&& parsed, std::string&& xml );

	/** Reads the layout and styles. Fails only when the last rendered view must be kept. */
	bool gather( Inputs& inputs );

	bool commit( const Inputs& inputs );

	bool refresh();
};

void DesignPreviewController::Impl::updateSubscriptions() {
	WatchList paths;
	SmallVector<std::string, 4> keys;
	auto add = [&]( const URI& uri ) {
		if ( uri.getScheme() != "file" )
			return;
		auto key = uri.getFSPath();
		if ( std::find( keys.begin(), keys.end(), key ) == keys.end() ) {
			keys.emplace_back( std::move( key ) );
			paths.push_back( uri );
		}
	};
	add( layout.uri );
	add( projectSource.uri );
	if ( useBaseTheme ) {
		for ( const auto& source : themes )
			add( source.uri );
	}
	for ( const auto& source : styles )
		add( source.uri );
	auto addResources = [&]( const DesignProject::Resources& resources ) {
		for ( const auto& path : resources.fonts )
			add( URI::fromFSPath( path ) );
		for ( const auto& path : resources.images )
			add( URI::fromFSPath( path ) );
		for ( const auto& path : resources.themes )
			add( URI::fromFSPath( path ) );
	};
	addResources( project.resources );
	addResources( additionalResources );
	for ( const auto& folder : project.layoutFolders )
		add( URI::fromFSPath( folder ) );
	if ( sameList( keys, watchedPaths ) )
		return;
	Disconnect subscription;
	if ( services.subscribeFiles && !paths.empty() ) {
		// Subscribe before cancelling the old set, so shared directories never lose their watch.
		subscription = services.subscribeFiles(
			paths, [weak = std::weak_ptr<ChangeSignal>( signal )]( const URI& uri ) {
				if ( auto mailbox = weak.lock() )
					mailbox->fileChanged( uri );
			} );
	}
	if ( fileSubscription )
		fileSubscription();
	fileSubscription = std::move( subscription );
	watchedPaths = std::move( keys );
}

void DesignPreviewController::Impl::synchronizeSources( const FileChanges& changes ) {
	auto synchronize = [&]( Source& source ) {
		const URI previous = source.uri;
		if ( source.synchronizeURI() ) {
			if ( &source == &projectSource )
				projectXML.clear();
			auto rename = [&]( auto& uris ) {
				std::replace( uris.begin(), uris.end(), previous, source.uri );
			};
			rename( project.layouts );
			rename( project.styles );
			rename( attachedStyles );
		}
		resolve( source );
		reloadClean( source, changes );
	};
	synchronize( layout );
	synchronize( projectSource );
	for ( auto& source : themes )
		synchronize( source );
	for ( auto& source : styles )
		synchronize( source );
}

void DesignPreviewController::Impl::refreshProject() {
	if ( projectSource.uri.empty() )
		return;
	std::string xml;
	if ( read( projectSource, xml ) != ReadResult::Ok )
		return;
	// Keep the exact last valid manifest: ordinary XML/CSS edits do not reparse project metadata,
	// and Save As can update session source identities without rewriting the manifest on disk.
	if ( xml == projectXML && !projectDirty )
		return;
	DesignProject parsed;
	std::string parseError;
	if ( DesignProject::parse( projectSource.uri, xml, parsed, parseError ) )
		commitProject( std::move( parsed ), std::move( xml ) );
	else
		report( parseError );
}

void DesignPreviewController::Impl::commitProject( DesignProject&& parsed, std::string&& xml ) {
	// Only a layout that the project listed follows its removal. Layouts opened from outside of the
	// project stay selected.
	const bool listed = hasLayout( layout.uri );
	resourcesDirty |= parsed.resources != project.resources;
	project = std::move( parsed );
	projectXML = std::move( xml );
	projectDirty = false;
	if ( layout.uri.empty() || ( listed && !hasLayout( layout.uri ) ) ) {
		layout = Source{};
		if ( !project.layouts.empty() )
			layout.uri = project.layouts.front();
	}
	updateStyles();
	applyViewport();
}

bool DesignPreviewController::Impl::gather( Inputs& inputs ) {
	if ( !layout.uri.empty() && read( layout, inputs.layout ) != ReadResult::Ok )
		return false;
	auto readStyles = [&]( auto& sources ) {
		for ( auto& source : sources ) {
			UIDesignPreview::StyleSource style;
			const auto result = read( source, style.contents );
			// A document that is loading notifies when it finishes. A missing one is only reported.
			if ( result == ReadResult::Loading )
				return false;
			if ( result == ReadResult::Failed )
				continue;
			style.uri = source.uri;
			inputs.styles.emplace_back( std::move( style ) );
		}
		return true;
	};
	if ( ( useBaseTheme && !readStyles( themes ) ) || !readStyles( styles ) )
		return false;
	inputs.base = layout.uri;
	if ( !resourceBase.empty() && layout.binding ) {
		if ( auto doc = layout.binding->document.lock(); doc && !doc->hasFilepath() )
			inputs.base = resourceBase;
	}
	return true;
}

bool DesignPreviewController::Impl::commit( const Inputs& inputs ) {
	const auto fingerprint = inputs.fingerprint();
	if ( !rebuild && !resourcesDirty && fingerprint == renderedFingerprint )
		return true;
	DesignProject::Resources resources;
	if ( resourcesDirty ) {
		resources = project.resources;
		resources.append( additionalResources );
	}
	std::string loadError;
	if ( !view.loadDocument( inputs.base, inputs.layout, inputs.styles, loadError, themes.empty(),
							 resourcesDirty ? &resources : nullptr ) ) {
		report( loadError );
		return false;
	}
	renderedFingerprint = fingerprint;
	resourcesDirty = false;
	rebuild = false;
	return true;
}

bool DesignPreviewController::Impl::refresh() {
	observedRevision = signal->revision.load( std::memory_order_relaxed );
	rebuild |= signal->forceRebuild.exchange( false, std::memory_order_acquire );
	dirty = false;
	const std::string previousError = std::exchange( error, {} );

	// Record what the events invalidate before any step can fail: they are delivered only once.
	const FileChanges changes = signal->takeFileChanges();
	resourcesDirty |= changes.affect( project.resources ) || changes.affect( additionalResources );
	projectDirty |= changes.affect( project.layoutFolders );

	synchronizeSources( changes );
	refreshProject();
	updateSubscriptions();

	Inputs inputs;
	const bool success = gather( inputs ) && commit( inputs );
	if ( !error.empty() && error != previousError )
		Log::warning( "%s", error.c_str() );
	++refreshCount;
	notify();
	return success;
}

DesignPreviewController::DesignPreviewController( UIDesignPreview& view ) :
	mImpl( std::make_unique<Impl>( view ) ) {}

DesignPreviewController::~DesignPreviewController() {
	mImpl->disconnect();
}

void DesignPreviewController::setHostServices( HostServices services ) {
	mImpl->disconnect();
	mImpl->services = std::move( services );
	if ( mImpl->services.subscribeDocuments ) {
		mImpl->documentSubscription = mImpl->services.subscribeDocuments(
			[signal = std::weak_ptr<ChangeSignal>( mImpl->signal )] {
				if ( auto mailbox = signal.lock() )
					mailbox->changed();
			} );
	}
	mImpl->updateSubscriptions();
	invalidate();
}

bool DesignPreviewController::openDocument( const std::shared_ptr<TextDocument>& document,
											const URI& resourceBase ) {
	if ( !document )
		return false;
	mImpl->layout = Source{};
	mImpl->layout.uri = documentURI( *document );
	mImpl->layout.binding = std::make_unique<DocumentBinding>( document, mImpl->signal, true );
	mImpl->resourceBase = resourceBase;
	return refresh();
}

bool DesignPreviewController::openLayout( const URI& source ) {
	if ( mImpl->layout.uri != source ) {
		mImpl->layout = Source{};
		mImpl->layout.uri = source;
	}
	mImpl->resourceBase = URI{};
	if ( mImpl->layout.binding )
		mImpl->layout.binding->pinned = false;
	return refresh();
}

bool DesignPreviewController::openProject( const URI& source ) {
	Source candidate;
	candidate.uri = source;
	std::string xml;
	DesignProject parsed;
	mImpl->error.clear();
	if ( mImpl->read( candidate, xml ) != Impl::ReadResult::Ok ||
		 !DesignProject::parse( source, xml, parsed, mImpl->error ) ) {
		mImpl->notify();
		return false;
	}
	// Configuration is committed only after parsing. Leave rendered widgets/resources alive until
	// loadDocument validates the new layout, so a missing or incomplete source preserves the view.
	mImpl->layout = Source{};
	mImpl->projectSource = std::move( candidate );
	mImpl->additionalResources = DesignProject::Resources{};
	mImpl->resourceBase = URI{};
	mImpl->attachedStyles.clear();
	mImpl->replaceProjectStyles = false;
	mImpl->viewportOverride.reset();
	mImpl->useViewport = true;
	mImpl->resourcesDirty = true;
	mImpl->commitProject( std::move( parsed ), std::move( xml ) );
	return refresh();
}

bool DesignPreviewController::selectLayout( const URI& source ) {
	return mImpl->hasLayout( source ) && openLayout( source );
}

const DesignPreviewController::URI& DesignPreviewController::getLayoutSource() const {
	return mImpl->layout.uri;
}

const DesignPreviewController::URI& DesignPreviewController::getProjectSource() const {
	return mImpl->projectSource.uri;
}

const SmallVector<URI, 4>& DesignPreviewController::getLayouts() const {
	return mImpl->project.layouts;
}

void DesignPreviewController::setBaseTheme( UIThemePtr theme ) {
	mImpl->baseTheme = std::move( theme );
	mImpl->view.setBaseTheme( mImpl->useBaseTheme ? mImpl->baseTheme : UIThemePtr{} );
	invalidate();
}

void DesignPreviewController::setThemeSources( const SmallVector<URI, 2>& sources ) {
	mImpl->setSources( mImpl->themes, sources );
	mImpl->updateSubscriptions();
	invalidate();
}

SmallVector<DesignPreviewController::URI, 2> DesignPreviewController::getThemeSources() const {
	SmallVector<URI, 2> uris;
	for ( const auto& source : mImpl->themes )
		uris.push_back( source.uri );
	return uris;
}

void DesignPreviewController::setUseBaseTheme( bool enabled ) {
	if ( mImpl->useBaseTheme == enabled )
		return;
	mImpl->useBaseTheme = enabled;
	mImpl->view.setBaseTheme( enabled ? mImpl->baseTheme : UIThemePtr{} );
	mImpl->updateSubscriptions();
	invalidate();
	mImpl->notify();
}

bool DesignPreviewController::getUseBaseTheme() const {
	return mImpl->useBaseTheme;
}

void DesignPreviewController::setStyleSheetSources( const SmallVector<URI, 2>& sources ) {
	mImpl->attachedStyles = sources;
	mImpl->replaceProjectStyles = true;
	mImpl->updateStyles();
	mImpl->updateSubscriptions();
	invalidate();
}

void DesignPreviewController::addStyleSheet( const URI& source ) {
	auto& attached = mImpl->attachedStyles;
	if ( std::find( attached.begin(), attached.end(), source ) != attached.end() )
		return;
	attached.push_back( source );
	mImpl->updateStyles();
	mImpl->updateSubscriptions();
	invalidate();
}

SmallVector<DesignPreviewController::URI, 2> DesignPreviewController::getStyleSheetSources() const {
	SmallVector<URI, 2> uris;
	for ( const auto& source : mImpl->styles )
		uris.push_back( source.uri );
	return uris;
}

void DesignPreviewController::setViewportSize( Sizef size ) {
	mImpl->viewportOverride = size;
	mImpl->useViewport = true;
	mImpl->applyViewport();
	mImpl->notify();
}

Sizef DesignPreviewController::getViewportSize() const {
	return mImpl->viewportSize();
}

void DesignPreviewController::setUseProjectViewport( bool enabled ) {
	mImpl->useViewport = enabled;
	mImpl->applyViewport();
	mImpl->notify();
}

bool DesignPreviewController::getUseProjectViewport() const {
	return mImpl->usesViewport();
}

void DesignPreviewController::addFonts( std::string path ) {
	mImpl->additionalResources.fonts.emplace_back( std::move( path ) );
	mImpl->resourcesDirty = true;
	mImpl->updateSubscriptions();
	invalidate();
}

void DesignPreviewController::addImages( std::string path ) {
	mImpl->additionalResources.images.emplace_back( std::move( path ) );
	mImpl->resourcesDirty = true;
	mImpl->updateSubscriptions();
	invalidate();
}

void DesignPreviewController::setWidgetReplacement( std::string name, std::string replacement ) {
	mImpl->additionalResources.replacements[String::toLower( name )] =
		String::toLower( replacement );
	mImpl->resourcesDirty = true;
	invalidate();
}

void DesignPreviewController::setRefreshDelay( Time delay ) {
	mImpl->delay = eemax( Time::Zero, delay );
}

void DesignPreviewController::invalidate() {
	mImpl->signal->forceRebuild.store( true, std::memory_order_release );
	mImpl->signal->changed();
}

void DesignPreviewController::update() {
	auto revision = mImpl->signal->revision.load( std::memory_order_relaxed );
	if ( revision != mImpl->observedRevision ) {
		mImpl->observedRevision = revision;
		mImpl->dirty = true;
		mImpl->clock.restart();
	}
	if ( mImpl->dirty && mImpl->clock.getElapsedTime() >= mImpl->delay )
		mImpl->refresh();
}

bool DesignPreviewController::refresh() {
	mImpl->rebuild = true;
	return mImpl->refresh();
}

const std::string& DesignPreviewController::getLastError() const {
	return mImpl->error;
}

Uint64 DesignPreviewController::getRefreshCount() const {
	return mImpl->refreshCount;
}

void DesignPreviewController::setOnStateChanged( Changed callback ) {
	mImpl->stateChanged = std::move( callback );
}

void DesignPreviewController::close() {
	mImpl->layout = Source{};
	mImpl->projectSource = Source{};
	mImpl->project = DesignProject{};
	mImpl->projectXML.clear();
	mImpl->projectDirty = false;
	mImpl->additionalResources = DesignProject::Resources{};
	mImpl->styles.clear();
	mImpl->attachedStyles.clear();
	mImpl->replaceProjectStyles = false;
	mImpl->viewportOverride.reset();
	mImpl->useViewport = true;
	mImpl->resourceBase = URI{};
	mImpl->resourcesDirty = true;
	mImpl->error.clear();
	mImpl->view.clear();
	mImpl->updateSubscriptions();
	invalidate();
	mImpl->notify();
}

}}} // namespace EE::UI::Tools
