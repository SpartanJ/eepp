#ifndef EE_TOOLS_APPPROFILEOPTIONS_HPP
#define EE_TOOLS_APPPROFILEOPTIONS_HPP

#include <args/args.hxx>
#include <eepp/system/appprofile.hpp>
#include <eepp/system/sys.hpp>
#include <iostream>

class AppProfileOptions {
  public:
	AppProfileOptions( args::ArgumentParser& parser, const char* environment,
					   const char* portableDirectory ) :
		mEnvironment( environment ),
		mPortableDirectory( portableDirectory ),
		mPortable( parser, "portable", "Store configuration beside the executable",
				   { 'p', "portable" } ),
		mProfile( parser, "path", "Use the configuration directory at <path>", { "profile" } ) {}

	static std::string help( const char* environment ) {
		return "--profile takes priority, followed by " + std::string( environment ) +
			   ", then portable mode (-p, --portable, or portable_mode.txt beside the executable).";
	}

	static void parse( args::ArgumentParser& parser, int argc, char* argv[] ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
		parser.ParseCLI( EE::System::Sys::parseArguments( argc, argv ) );
#else
		parser.ParseCLI( argc, argv );
#endif
	}

	std::string customPath() const {
		return EE::System::AppProfile::customPath( mPortableDirectory, mEnvironment, *mProfile,
												   mPortable.Get() );
	}

	std::string configPath( const char* appName ) const {
		std::string path = customPath();
		if ( path.empty() )
			path = EE::System::Sys::getConfigPath( appName );
		if ( EE::System::AppProfile::ensureDirectory( path ) )
			return path;
		std::cerr << appName << ": Could not create configuration directory: " << path << '\n';
		return {};
	}

  private:
	const char* mEnvironment;
	const char* mPortableDirectory;
	args::Flag mPortable;
	args::ValueFlag<std::string> mProfile;
};

#endif
