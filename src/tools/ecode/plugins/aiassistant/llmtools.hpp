#pragma once

#include "llmshellpolicy.hpp"
#include "llmtoolprotocol.hpp"

#include <eepp/core/cancellationtoken.hpp>
#include <eepp/core/task.hpp>

#include <memory>
#include <optional>
#include <string>

namespace EE { namespace System {
class ThreadPool;
}} // namespace EE::System

namespace EE { namespace UI { namespace Doc {
class TextDocument;
}}} // namespace EE::UI::Doc

namespace ecode {

class PluginContextProvider;

// Runs the tools that a model requests on the current project. Every method is called from the UI
// thread. Tasks may resolve on any thread, and always resolve: a cancelled tool answers an error.
class LLMTools {
  public:
	using ResultTask = EE::Task<LLMToolResult>;

	enum class Permission : EE::Uint8 { None, Edit, Shell };

	LLMTools( PluginContextProvider* context, std::shared_ptr<EE::System::ThreadPool> pool );

	~LLMTools();

	static Permission permissionFor( const LLMToolCall& call );

	// Reports the calls that cannot succeed, so that the user is not asked to approve them.
	ResultTask check( const LLMToolCall& call );

	ResultTask execute( const LLMToolCall& call, EE::CancellationToken token );

	// Whether a shell call can run without asking the user.
	LLMShellPolicy::Review reviewCommand( const LLMToolCall& call,
										  const EE::UnorderedSet<std::string>& prefixes ) const;

	// Edits inside of .git can make later git commands run anything.
	bool editsRepositoryData( const LLMToolCall& call ) const;

	static std::string commandOf( const LLMToolCall& call );

	// Whether an edit would also save changes that the user did not save yet.
	bool savesUserChanges( const LLMToolCall& call ) const;

	// Instructions for the model, with the ones of the project (AGENTS.md) when it has them.
	std::string systemPrompt() const;

  protected:
	struct File {
		std::string path;
		std::shared_ptr<EE::UI::Doc::TextDocument> openDocument;
	};

	class Revisions;

	PluginContextProvider* mContext;
	std::shared_ptr<EE::System::ThreadPool> mPool;
	std::shared_ptr<Revisions> mRevisions;

	EE::Result<File, std::string> resolveFile( const std::string& path ) const;

	ResultTask readFile( const nlohmann::json& args );

	ResultTask search( const nlohmann::json& args, EE::CancellationToken token );

	ResultTask listFiles( const nlohmann::json& args );

	ResultTask editFile( const nlohmann::json& args, bool onlyCheck );

	ResultTask shell( const nlohmann::json& args, EE::CancellationToken token );
};

} // namespace ecode
