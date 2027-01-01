#ifndef EE_UI_UIWIDGETCREATOR_HPP
#define EE_UI_UIWIDGETCREATOR_HPP

#include <eepp/config.hpp>
#include <eepp/ui/css/stylesheet.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace EE { namespace UI {

class EE_API UIWidgetCreator {
  public:
	typedef std::function<UIWidget*( const std::string& )> CustomWidgetCb;
	typedef std::function<UIWidget*()> RegisterWidgetCb;

	/** Adds a fallback factory only for the given scene and lexical scope. Nested document scenes
	 * do not inherit it. Scoped factories leave permanent registrations and scene ABI unchanged. */
	class EE_API ScopedCustomWidgetCallback {
	  public:
		ScopedCustomWidgetCallback( UISceneNode* scene, CustomWidgetCb callback );

		~ScopedCustomWidgetCallback();

		ScopedCustomWidgetCallback( const ScopedCustomWidgetCallback& ) = delete;

		ScopedCustomWidgetCallback& operator=( const ScopedCustomWidgetCallback& ) = delete;

	  private:
		friend class UIWidgetCreator;
		CustomWidgetCb mCallback;
		UISceneNode* mScene;
		ScopedCustomWidgetCallback* mPrevious;
		static thread_local ScopedCustomWidgetCallback* sCurrent;
	};

	typedef std::unordered_map<std::string, UIWidgetCreator::CustomWidgetCb> WidgetCallbackMap;
	typedef std::unordered_map<std::string, UIWidgetCreator::RegisterWidgetCb>
		RegisteredWidgetCallbackMap;

	static UIWidget* createFromName( const std::string& widgetName );

	static void addCustomWidgetCallback( const std::string& widgetName, const CustomWidgetCb& cb );

	static void removeCustomWidgetCallback( const std::string& widgetName );

	static bool existsCustomWidgetCallback( const std::string& widgetName );

	static void registerWidget( const std::string& widgetName, const RegisterWidgetCb& cb );

	static void unregisterWidget( const std::string& widgetName );

	static bool isWidgetRegistered( const std::string& widgetName );

	static const RegisteredWidgetCallbackMap& getRegisteredWidgets();

	static std::vector<std::string> getWidgetNames();

	static void loadHTMLBasicDefaults( CSS::StyleSheet& styleSheet, Uint32 marker );

	static void loadHTMLBaseDefaults( CSS::StyleSheet& styleSheet, Uint32 marker );

  protected:
	static RegisteredWidgetCallbackMap registeredWidget;

	static WidgetCallbackMap widgetCallback;

	static void createBaseWidgetList();
};

}} // namespace EE::UI

#endif
