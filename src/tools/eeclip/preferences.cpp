#include "preferences.hpp"
#include "history.hpp"

#include <algorithm>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sys.hpp>

namespace EEClip {

using namespace EE::System;

Preferences::Preferences( bool useConfig ) :
	mDirectory( useConfig ? Sys::getConfigPath( "eeclip" ) : std::string() ) {
	bool newProfile = true;
	if ( !mDirectory.empty() ) {
		FileSystem::dirAddSlashAtEnd( mDirectory );
		const auto file = mDirectory + "eeclip.ini";
		newProfile = !FileSystem::fileExists( file );
		if ( !newProfile )
			mIni.loadFromFile( file );
		mIni.path( file );
	}
	gui.load( mIni, newProfile );
	menuEntries = std::clamp( mIni.getValueI( "history", "menu_entries", 20 ), MinMenuEntries,
							  MaxMenuEntries );
	historySize = std::clamp( mIni.getValueI( "history", "size", 100 ),
							  static_cast<int>( History::MinEntries ),
							  static_cast<int>( History::MaxEntries ) );
	if ( mIni.getValueB( "history", "save", false ) ) {
		saveHistory = mIni.getValueB( "history", "encrypt", false ) ? SaveHistory::Encrypted
																	: SaveHistory::Plain;
	}
	unlockAtStart = mIni.getValueB( "history", "unlock_at_start", unlockAtStart );
	captureSelection = mIni.getValueB( "history", "capture_selection", captureSelection );
	captureImages = mIni.getValueB( "history", "capture_images", captureImages );
	captureFiles = mIni.getValueB( "history", "capture_files", captureFiles );
	keepContents = mIni.getValueB( "desktop", "keep_contents", keepContents );
	tray = mIni.getValueB( "desktop", "tray", tray );
	useShortcut = mIni.getValueB( "desktop", "use_shortcut", useShortcut );
	shortcut = mIni.getValue( "desktop", "shortcut", shortcut );
}

std::string Preferences::themesPath() const {
	return mDirectory.empty() ? std::string() : mDirectory + "themes";
}

void Preferences::save() {
	if ( mDirectory.empty() )
		return;
	gui.save( mIni );
	mIni.setValueI( "history", "size", static_cast<int>( historySize ) );
	mIni.setValueI( "history", "menu_entries", static_cast<int>( menuEntries ) );
	mIni.setValueB( "history", "save", saveHistory != SaveHistory::No );
	mIni.setValueB( "history", "encrypt", saveHistory == SaveHistory::Encrypted );
	mIni.setValueB( "history", "unlock_at_start", unlockAtStart );
	mIni.setValueB( "history", "capture_selection", captureSelection );
	mIni.setValueB( "history", "capture_images", captureImages );
	mIni.setValueB( "history", "capture_files", captureFiles );
	mIni.setValueB( "desktop", "keep_contents", keepContents );
	mIni.setValueB( "desktop", "tray", tray );
	mIni.setValueB( "desktop", "use_shortcut", useShortcut );
	mIni.setValue( "desktop", "shortcut", shortcut );
	FileSystem::makeDir( mDirectory, true );
	if ( !mIni.writeFileAtomic() )
		Log::warning( "eeclip could not save its preferences" );
}

} // namespace EEClip
