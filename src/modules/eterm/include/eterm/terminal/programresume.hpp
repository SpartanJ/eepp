#pragma once

#include <eepp/core/small_vector.hpp>
#include <eepp/system/inifile.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/thirdparty/nlohmann/json_fwd.hpp>
#include <eterm/config.hpp>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace eterm::Terminal {

using namespace EE;
using namespace EE::System;

struct ProgramResumeRecord {
	std::vector<std::string> argv;
	std::string cwd;
};

struct EE_ETERM_API ProgramResumePreferences {
	bool trusted{ false };
	bool other{ false };

	bool enabled() const { return trusted || other; }

	void load( const IniFile& ini, std::string_view section );
	void save( IniFile& ini, std::string_view section ) const;
};

/** Per-PTY OSC 7577 v0.5 authentication and record selection. The worker owns this tracker. */
class EE_ETERM_API ProgramResume {
  public:
	static constexpr std::string_view Prefix = "7577;";
	static constexpr size_t MaxBodySize = 8192;
	static constexpr size_t MaxArguments = 64;
	static constexpr size_t MaxSnapshotSize = 64 * 1024 * 1024;

	static std::string createToken();

	static bool validText( std::string_view text );

	static bool validCommand( const std::string& command );

	static nlohmann::json descriptor( const ProgramResumeRecord& record );

	static bool validDescriptor( const nlohmann::json& value );

	static bool canSave( const ProgramResumeRecord& record, ProgramResumePreferences preferences );

	static bool prepareLaunch( std::unordered_map<std::string, std::string>& env,
							   const nlohmann::json& value, ProgramResumePreferences preferences );

	static void clearLaunch( std::unordered_map<std::string, std::string>& env );

	/** Called before constructing the application. The shell invokes this after its startup files.
	 */
	static std::optional<int> dispatch( int argc, char* argv[] );

	explicit ProgramResume( std::string token );

	/** Returns true when the published record changes. */
	bool report( std::string_view body, ProcessID shell );

	const std::shared_ptr<const ProgramResumeRecord>& record() const { return mRecord; }

  private:
	struct ReportTime {
		ProcessID pid;
		Int64 time;
	};

	std::string mToken;
	std::shared_ptr<const ProgramResumeRecord> mRecord;
	SmallVector<ReportTime, 4> mReports;
	ProcessID mOwner{ 0 };
};

} // namespace eterm::Terminal
