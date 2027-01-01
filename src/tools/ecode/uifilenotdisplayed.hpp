#ifndef ECODE_UIFILENOTDISPLAYED_HPP
#define ECODE_UIFILENOTDISPLAYED_HPP

#include <eepp/ui/uirelativelayout.hpp>
#include <eepp/ui/widgetcommandexecuter.hpp>

using namespace EE;
using namespace EE::UI;

namespace ecode {

class App;

/** Content of the tab of a previewed file that can't be displayed: a binary file or a file opened
 * by an external application. Offers the ways of opening it. */
class UIFileNotDisplayed : public UIRelativeLayout, public WidgetCommandExecuter {
  public:
	static UIFileNotDisplayed* New( App* app, const std::string& path );

	UIFileNotDisplayed( App* app, const std::string& path );

	Uint32 onKeyDown( const KeyEvent& event ) override {
		return WidgetCommandExecuter::onKeyDown( event );
	}

	Uint32 getType() const override;

	bool isType( const Uint32& type ) const override;

	const std::string& getFilePath() const { return mPath; }

  protected:
	App* mApp{ nullptr };
	std::string mPath;
};

} // namespace ecode

#endif // ECODE_UIFILENOTDISPLAYED_HPP
