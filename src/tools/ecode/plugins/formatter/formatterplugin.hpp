#ifndef ECODE_FORMATTERPLUGIN_HPP
#define ECODE_FORMATTERPLUGIN_HPP

#include "../plugin.hpp"
#include "../pluginmanager.hpp"
#include <eepp/config.hpp>
#include <eepp/system/mutex.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/uicodeeditor.hpp>
using namespace EE;
using namespace EE::System;
using namespace EE::UI;

namespace ecode {

class FormatterPlugin : public Plugin {
  public:
	enum class FormatterType { Inplace, Output, Native };

	struct NativeFormatterResult {
		bool success;
		std::string result;
		std::string err;
	};

	struct Formatter {
		std::vector<std::string> files;
		std::string command;
		FormatterType type{ FormatterType::Output };
		std::vector<std::string> languages{};
		std::string url;
		bool preferLSPFormatter{ false };
	};

	static PluginDefinition Definition() {
		return {
			"autoformatter",	  "Auto Formatter", "Enables the code formatter/prettifier plugin.",
			FormatterPlugin::New, { 0, 3, 0 },		FormatterPlugin::NewSync };
	}

	static Plugin* New( PluginManager* pluginManager );

	static Plugin* NewSync( PluginManager* pluginManager );

	virtual ~FormatterPlugin();

	std::string getId() { return Definition().id; }

	std::string getTitle() { return Definition().name; }

	std::string getDescription() { return Definition().description; }

	bool hasSettingsPage() const { return true; }

	void registerSettings( SettingsPage& page );

	virtual String::HashType getConfigFileHash() { return mConfigHash; }

	void onRegister( UICodeEditor* );

	void onUnregister( UICodeEditor* );

	bool getAutoFormatOnSave() const;

	void setAutoFormatOnSave( bool autoFormatOnSave );

	void registerNativeFormatter(
		const std::string& cmd,
		const std::function<NativeFormatterResult( const std::string& file )>& nativeFormatter );

	void unregisterNativeFormatter( const std::string& cmd );

	virtual bool onCreateContextMenu( UICodeEditor* editor, UIPopUpMenu* menu,
									  const Vector2i& position, const Uint32& flags );

	const std::vector<Formatter>& getFormatters() const;

	Formatter getFormatterForLang( const std::string& lang );

  protected:
	std::vector<Formatter> mFormatters;
	std::unordered_map<UICodeEditor*, std::vector<Uint32>> mEditors;
	std::unordered_map<UICodeEditor*, TextDocument*> mEditorDocs;
	std::mutex mWorkMutex;
	std::condition_variable mWorkerCondition;
	std::unordered_map<std::string, std::function<NativeFormatterResult( const std::string& file )>>
		mNativeFormatters;
	Int32 mWorkersCount{ 0 };
	std::map<std::string, std::string> mKeyBindings; /* cmd, shortcut */
	UnorderedMap<TextDocument*, bool> mIsAutoFormatting;
	UnorderedMap<std::string, LSPServerCapabilities> mCapabilities;
	Mutex mCapabilitiesMutex;
	String::HashType mConfigHash{ 0 };
	PluginManager* mPluginManager{ nullptr };

	bool mAutoFormatOnSave{ false };
	bool mBrokenUserConfigFile{ false };
	std::string mConfigFileError;

	FormatterPlugin( PluginManager* pluginManager, bool sync );

	void load( PluginManager* pluginManager );

	virtual void unregisterEditors();

	void validateConfigValues( const nlohmann::json& config ) const override;

	void loadFormatterConfig( const std::string& path, bool updateConfigFile );

	void formatDoc( UICodeEditor* editor );

	void formatDocAsync( UICodeEditor* editor );

	void runFormatter( UICodeEditor* editor, const Formatter& formatter, const std::string& path );

	size_t formatterFilePatternPosition( const std::vector<std::string>& patterns );

	FormatterPlugin::Formatter supportsFormatter( std::shared_ptr<TextDocument> doc );

	bool supportsLSPFormatter( std::shared_ptr<TextDocument> doc );

	bool formatDocWithLSP( std::shared_ptr<TextDocument> doc );

	void registerNativeFormatters();

	bool tryRequestCapabilities( const std::shared_ptr<TextDocument>& doc );

	PluginRequestHandle processMessage( const PluginMessage& msg );

	void displayBrokenUserConfigFileWarning();
};

} // namespace ecode

#endif // ECODE_FORMATTERPLUGIN_HPP
