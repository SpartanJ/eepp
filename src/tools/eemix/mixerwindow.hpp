#ifndef EEMIX_MIXERWINDOW_HPP
#define EEMIX_MIXERWINDOW_HPP

#include "mixercontroller.hpp"
#include <eepp/scene/eventconnection.hpp>
#include <eepp/system/translator.hpp>
#include <map>

namespace EE::UI {
class UISceneNode;
class UIScrollView;
class UIWidget;
class UITextView;
class UILinearLayout;
class UIPopUpMenu;
class UIPushButton;
class UISystemIconTheme;
} // namespace EE::UI

namespace EEMix {

class MixerView {
  public:
	enum class Page : Uint8 { Playback, Recording, Outputs, Inputs, Cards, Compact };

	MixerView( UI::UISceneNode&, MixerController&, const System::Translator&,
			   UI::UISystemIconTheme*, Page );
	~MixerView();
	UI::UIScrollView* widget() const { return mScroll; }
	void update( bool active, bool meters, bool monitors );
	void meter( const Audio::AudioMeterSample& );

  private:
	class Row;
	UI::UISceneNode& mScene;
	MixerController& mController;
	const System::Translator& mStrings;
	UI::UISystemIconTheme* mIcons;
	UI::UIScrollView* mScroll{};
	UI::UILinearLayout* mContent{};
	UI::UITextView* mEmpty{};
	std::map<Audio::AudioObjectId, Row*> mRows;
	Page mPage;
	bool mActive{};
	bool mMeters{};
	bool mMonitors{};
	UI::UIPopUpMenu* mMenu{};
	Scene::EventConnection mMenuClosed;
	void showMenu( UI::UIPopUpMenu*, UI::UIPushButton* );
	void dismissMenu();
	void updateMeters();
};

} // namespace EEMix

#endif
