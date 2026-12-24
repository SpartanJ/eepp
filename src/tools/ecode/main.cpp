#include "../appprofileoptions.hpp"
#include "ecode.hpp"
#include "featureshealth.hpp"
#include "version.hpp"
#include <args/args.hxx>
#include <cctype>
#include <cstdlib>
#include <eepp/core/memorymanager.hpp>
#include <eepp/core/uri.hpp>
#include <eepp/graphics/systemfontresolver.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/logfilefamily.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/doc/languagessyntaxhighlighting.hpp>
#include <eepp/ui/doc/syntaxdefinition.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/window/engine.hpp>
#include <iostream>

using namespace std::literals;

namespace ecode {

static void exportLanguages( const std::string& path, const std::string& langs,
							 const std::string& langsPath ) {
	Language::LanguagesSyntaxHighlighting::load();
	SyntaxDefinitionManager* sdm = SyntaxDefinitionManager::instance();
	SyntaxDefinitionManager::instance()->loadFromFolder( langsPath );
	std::vector<SyntaxDefinition> defs;

	sdm->forEachPreDefinition( []( auto preDef ) { preDef.load(); } );

	if ( !langs.empty() ) {
		if ( langs == "all" ) {
			sdm->forEachDefinition( [&defs]( auto def ) { defs.push_back( *def.get() ); } );
		} else {
			auto langss = String::split( langs, ',' );
			for ( const auto& l : langss ) {
				const auto& sd = sdm->getByLSPName( l );

				if ( !sd.getPatterns().empty() ) {
					defs.push_back( sd );
					continue;
				}

				const auto& sd2 = sdm->getByLanguageNameInsensitive( l );

				if ( !sd2.getPatterns().empty() )
					defs.push_back( sd2 );
			}
		}
	}

	if ( sdm->save( path, defs ) ) {
		std::cout << "Language definitions exported!\n";
	} else {
		std::cout << "Could not write the file\n";
	}
}

static bool resolveFileArgument( std::string& path ) {
	const std::string_view argument( path );
	if ( !String::istartsWith( argument, "file:/"sv ) )
		return true;

	// URI decoding stops at a malformed escape. Reject it before it can shorten the path.
	for ( auto pos = path.find( '%' ); pos != std::string::npos; pos = path.find( '%', pos + 3 ) ) {
		if ( path.size() - pos < 3 ||
			 !std::isxdigit( static_cast<unsigned char>( path[pos + 1] ) ) ||
			 !std::isxdigit( static_cast<unsigned char>( path[pos + 2] ) ) )
			return false;
	}

	const URI uri( path );
	const auto& uriPath = uri.getPath();
	if ( uriPath.empty() || uriPath.front() != '/' || uriPath.find( '\0' ) != std::string::npos ||
		 !uri.getUserInfo().empty() || uri.getSpecifiedPort() != 0 )
		return false;

#if EE_PLATFORM != EE_PLATFORM_WIN
	if ( argument.substr( 6 ).starts_with( '/' ) ) {
		auto authority = argument.substr( 7 );
		authority = authority.substr( 0, authority.find( '/' ) );
		if ( !authority.empty() && !String::iequals( authority, "localhost"sv ) )
			return false;
	}
#endif
	path = uri.getFSPath();
	return true;
}

} // namespace ecode

using namespace ecode;

EE_MAIN_FUNC int main( int argc, char* argv[] ) {
	if ( const auto result = eterm::Terminal::ProgramResume::dispatch( argc, argv ) )
		return *result;
	constexpr const char* ConfigEnvironment = "ECODE_CONFIG_PATH";
	args::ArgumentParser parser( "ecode", AppProfileOptions::help( ConfigEnvironment ) );
	args::HelpFlag help( parser, "help", "Display this help menu", { 'h', '?', "help" } );
	args::PositionalList<std::string> fileOrFolderPos(
		parser, "file_or_folder", "File or folder paths or file:// URIs to open" );
	args::ValueFlag<std::string> file( parser, "file",
									   "The file path or file:// URI to open. Append :LINE or "
									   ":LINE:COLUMN to position the cursor.",
									   { 'f', "file" } );
	args::ValueFlag<std::string> folder( parser, "folder", "The folder path or file:// URI to open",
										 { "folder" } );
	args::ValueFlag<Float> pixelDensityConf( parser, "pixel-density",
											 "Set default application pixel density",
											 { 'd', "pixel-density" } );
	args::ValueFlag<std::string> prefersColorScheme(
		parser, "prefers-color-scheme",
		"Set the preferred color scheme (\"light\", \"dark\" or \"system\")",
		{ 'c', "prefers-color-scheme" } );
	args::ValueFlag<std::string> css(
		parser, "css",
		"Sets the path for a custom stylesheet to load at the start of the application",
		{ "css" } );
	args::Flag terminal( parser, "terminal", "Open a new terminal / Open ecode in terminal mode",
						 { 't', "terminal" } );
	args::Flag readOnly( parser, "read-only", "Open input files in read-only mode",
						 { 'r', "read-only" } );
	args::MapFlag<std::string, LogLevel> logLevel(
		parser, "log-level", "The level of details that the application will emit logs.",
		{ 'l', "log-level" }, Log::getMapFlag(), Log::getDefaultLogLevel() );
	args::Flag fb( parser, "framebuffer", "Use frame buffer (more memory usage, less CPU usage)",
				   { "fb", "framebuffer" } );
	args::Flag benchmarkMode( parser, "benchmark-mode",
							  "Render as much as possible to measure the rendering performance.",
							  { "benchmark-mode" } );
	args::Flag verbose( parser, "verbose", "Redirects all logs to stdout.", { 'v', "verbose" } );
	args::Flag version( parser, "version", "Prints version information", { 'V', "version" } );
	AppProfileOptions appProfile( parser, ConfigEnvironment, "config" );
	args::Flag incognito(
		parser, "incognito",
		"It will stop keeping track of the opened files or folders during the session",
		{ 'i', "incognito" } );
	args::ValueFlag<size_t> jobs(
		parser, "jobs",
		"Sets the number of background jobs that the application will spawn "
		"at the start of the application",
		{ 'j', "jobs" }, 0 );
	args::Flag health( parser, "health", "Checks for potential errors in editor setup.",
					   { "health" }, "" );
	args::ValueFlag<std::string> healthLang(
		parser, "health-lang",
		"Checks for potential errors in editor setup for a specific language.", { "health-lang" },
		"" );
	args::MapFlag<std::string, FeaturesHealth::OutputFormat> healthFormat(
		parser, "health-format",
		"Sets the health format report (accepted values: terminal, markdown, ascii, asciidoc)",
		{ "health-format" }, FeaturesHealth::getMapFlag(),
		FeaturesHealth::getDefaultOutputFormat() );
	args::ValueFlag<std::string> exportLangPath(
		parser, "export-lang-path",
		"Export language definitions to the file path. If no \"export-lang\" is defined it will "
		"export all languages available.",
		{ "export-lang-path" }, "" );
	args::ValueFlag<std::string> exportLang(
		parser, "export-lang",
		"Comma separated language names to export its language definitions. \"export-lang-path\" "
		"must be defined. Retrieved with \"--health\" command.",
		{ "export-lang" }, "" );
	args::ValueFlag<std::string> convertLangPath(
		parser, "convert-lang-path",
		"Convert any JSON language definition to CPP syntax definition (development helper)",
		{ "convert-lang-path" }, "" );
	args::ValueFlag<std::string> convertLangOutput(
		parser, "convert-lang-output",
		"Sets the directory output path. If not set it will be printed to stdout",
		{ "convert-lang-output" }, "" );
	args::Flag disableFileLogs( parser, "disable-file-logs", "Disables writing logs to a log file",
								{ "disable-file-logs" } );
	args::Flag openClean( parser, "open-clean",
						  "Open a new instance of ecode without recovering the last session",
						  { "open-clean", 'x' } );
	args::Flag zenMode( parser, "zen-mode", "Start with Zen Mode enabled", { 'z', "zen-mode" } );
	args::ValueFlag<std::string> language(
		parser, "language",
		"Try to set the default language the editor will be loaded. The language must be supported "
		"in order to this option do something.",
		{ "language" }, "" );
	args::Flag disablePlugins( parser, "disable-plugins",
							   "Disable all plugins. This option is not persisted and is effective "
							   "only when the command opens a new window.",
							   { "disable-plugins" } );
	args::Flag redirectToFirstInstance(
		parser, "first-instance",
		"When multiple ecode instances are running, the `--first-instance` flag opens a file in "
		"the earliest launched instance instead of the most recently launched one.",
		{ "first-instance" } );

	args::Flag diff( parser, "diff <OLD_PATH> <NEW_PATH>", "Pairs of file paths to diff.",
					 { "diff" } );

#ifdef EE_TEXT_SHAPER_ENABLED
	args::Flag textShaper( parser, "text-shaper",
						   "WARNING: Do not use this option. It will be completely "
						   "removed soon. It does nothing since text-shaper is enabled by default.",
						   { "text-shaper" } );
	args::Flag noTextShaper( parser, "no-text-shaper", "Disables text-shaping capabilities",
							 { "no-text-shaper" } );
#endif

	std::vector<std::string> args;
	try {
		args = Sys::parseArguments( argc, argv );
		parser.ParseCLI( args );
	} catch ( const args::Help& ) {
		Sys::windowAttachConsole();
		std::cout << parser;
		return EXIT_SUCCESS;
	} catch ( const args::ParseError& e ) {
		Sys::windowAttachConsole();
		std::cerr << e.what() << std::endl;
		std::cerr << parser;
		return EXIT_FAILURE;
	} catch ( args::ValidationError& e ) {
		Sys::windowAttachConsole();
		std::cerr << e.what() << std::endl;
		std::cerr << parser;
		return EXIT_FAILURE;
	}

	SystemFontResolver::setEnabled( true );

	if ( convertLangPath && !convertLangPath.Get().empty() ) {
		Sys::windowAttachConsole();
		IOStreamFile sfile( convertLangPath.Get() );
		if ( !sfile.isOpen() )
			return EXIT_FAILURE;
		std::vector<std::string> addedLangs;
		if ( SyntaxDefinitionManager::instance()->loadFromStream( sfile, &addedLangs ) ) {
			for ( const auto& lang : addedLangs ) {
				const auto& def = SyntaxDefinitionManager::instance()->getByLanguageName( lang );
				auto code = SyntaxDefinitionManager::toCPP( def );
				if ( convertLangOutput && !convertLangOutput.Get().empty() &&
					 FileSystem::isDirectory( convertLangOutput.Get() ) ) {
					std::string output( convertLangOutput.Get() );
					FileSystem::dirAddSlashAtEnd( output );
					std::string fileName( def.getLanguageNameForFileSystem() );
					FileSystem::fileWrite( output + fileName + ".hpp", code.first );
					FileSystem::fileWrite( output + fileName + ".cpp", code.second );
				} else {
					std::cout << code.first << code.second << "\n";
				}
			}
		}
		return EXIT_SUCCESS;
	}

	if ( version.Get() ) {
		Sys::windowAttachConsole();
		std::cout << ecode::Version::getVersionFullName() << '\n';
		return EXIT_SUCCESS;
	}

#ifdef EE_TEXT_SHAPER_ENABLED
	if ( noTextShaper.Get() )
		Text::TextShaperEnabled = false;
#endif

	if ( verbose.Get() )
		Sys::windowAttachConsole();

	App::InitParameters params;
	params.logLevel = logLevel.Get();
	params.files = folder ? std::vector<std::string>{ folder.Get() } : fileOrFolderPos.Get();
	params.pidelDensity = pixelDensityConf ? pixelDensityConf.Get() : 0.f;
	params.colorScheme = prefersColorScheme ? prefersColorScheme.Get() : "";
	params.terminal = terminal.Get();
	params.frameBuffer = fb.Get();
	params.benchmarkMode = benchmarkMode.Get();
	params.css = css.Get();
	params.fileToOpen = file.Get();
	params.stdOutLogs = verbose.Get();
	params.disableFileLogs = disableFileLogs.Get();
	params.zenMode = zenMode.Get();
	params.openClean = openClean.Get() || params.zenMode;
	params.language = language.Get();
	params.incognito = incognito.Get();
	params.prematureExit = health || ( healthLang && !healthLang.Get().empty() ) ||
						   ( exportLangPath && !exportLangPath.Get().empty() );
	params.profile = appProfile.customPath();
	params.disablePlugins = disablePlugins.Get();
	params.redirectToFirstInstance = redirectToFirstInstance.Get() || params.zenMode;
	params.diff = diff.Get();
	params.readOnly = readOnly.Get();

	const auto resolveArgument = []( std::string& path ) {
		if ( resolveFileArgument( path ) )
			return true;
		Sys::windowAttachConsole();
		std::cerr << "error: invalid or unsupported file URI: " << path << '\n';
		return false;
	};
	for ( auto& path : params.files ) {
		if ( !resolveArgument( path ) )
			return EXIT_FAILURE;
	}
	if ( !resolveArgument( params.fileToOpen ) )
		return EXIT_FAILURE;

	if ( params.diff ) {
		if ( params.files.size() != 2 ) {
			Sys::windowAttachConsole();
			std::cout << "error: 2 values required for '--diff <OLD_PATH> <NEW_PATH>' but "
					  << params.files.size() << " was provided" << std::endl;
			return EXIT_FAILURE;
		}

		for ( size_t i = 0; i < params.files.size(); i++ ) {
			if ( !FileSystem::fileExists( params.files[i] ) ||
				 FileSystem::isDirectory( params.files[i] ) ) {
				Sys::windowAttachConsole();
				std::cout << "error: invalid parameter " << ( i + 1 )
						  << " for '--diff <OLD_PATH> <NEW_PATH>' " << std::endl;
				return EXIT_FAILURE;
			}
		}
	}

	LogFileFamily logFileFamily;
	App* app = App::create( jobs, args );
	app->init( params, logFileFamily );

	if ( exportLangPath && !exportLangPath.Get().empty() ) {
		Sys::windowAttachConsole();
		exportLanguages( exportLangPath.Get(), exportLang.Get(), app->getLanguagesPath() );
	} else if ( health || ( healthLang && !healthLang.Get().empty() ) ) {
		Sys::windowAttachConsole();
		Language::LanguagesSyntaxHighlighting::load();
		SyntaxDefinitionManager::instance()->loadFromFolder( app->getLanguagesPath() );
		FeaturesHealth::doHealth( app->getPluginManager(), healthLang.Get(), healthFormat.Get() );
	}

	// Join app workers, including font warm-up, before engine and static teardown.
	App::destroy();
	Engine::destroySingleton();
	MemoryManager::showResults();

	return EXIT_SUCCESS;
}
