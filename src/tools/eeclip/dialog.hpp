#ifndef EECLIP_DIALOG_HPP
#define EECLIP_DIALOG_HPP

#include <eepp/core/string.hpp>
#include <eepp/math/size.hpp>
#include <functional>
#include <optional>

namespace EE::UI {
class UIApplication;
class UISceneNode;
class UIWidget;
class UIWindow;
} // namespace EE::UI

namespace EEClip {

using namespace EE;

/** A native window that is created hidden, and then only shown and hidden. It opens in the center
 * of the screen the first time, and later where the user left it. */
class Dialog {
  public:
	/** Without a size, the window takes the size of its content. With one, the user can resize it.
	 * The size is in dp. */
	Dialog( UI::UIApplication& app, const String& title, std::optional<Math::Sizei> size = {} );

	~Dialog();

	explicit operator bool() const { return mWindow != nullptr; }

	UI::UIWindow& window() const { return *mWindow; }

	UI::UISceneNode& scene() const;

	/** Loads the content of a window without a size. */
	UI::UIWidget* load( const std::string& layout );

	/** Shows the window, or brings it to the front. */
	void show( std::string_view activationToken = {} );

	void hide();

	bool visible() const { return mVisible; }

	void onHide( std::function<void()> callback ) { mOnHide = std::move( callback ); }

  private:
	UI::UIApplication& mApp;
	UI::UIWindow* mWindow{};
	UI::UIWidget* mContent{};
	std::function<void()> mOnHide;
	/** Where the user left the window. */
	std::optional<Math::Vector2i> mPosition;
	bool mVisible{};

	/** Returns whether the size of the window changed. */
	bool fit();
};

} // namespace EEClip

#endif
