#ifndef EE_GLOBALSHORTCUTS_SHORTCUTKEYMAPX11_HPP
#define EE_GLOBALSHORTCUTS_SHORTCUTKEYMAPX11_HPP

#include "xkbapi.hpp"
#include <array>
#include <compare>
#include <eepp/globalshortcuts/service.hpp>
#include <memory>

namespace EE::System::GlobalShortcuts::Private {

struct X11ShortcutKey {
	xcb_keycode_t code;
	Uint8 modifiers;

	auto operator<=>( const X11ShortcutKey& ) const = default;
};

class X11ShortcutKeymap {
  public:
	Result<void, Error> open( const Xcb::XcbApi& xcb, xcb_connection_t* connection );

	void close();

	/** @return Whether the active mapping changed. */
	Result<bool, Error> update( const xcb_generic_event_t& event );

	Result<std::vector<X11ShortcutKey>, Error> resolve( const Trigger& trigger ) const;

	bool detectableRepeat() const { return mDetectableRepeat; }

  private:
	Result<void, Error> reload();

	std::array<Uint8, 5> modifierMasks( xkb_keymap* map,
										const xcb_get_modifier_mapping_reply_t& modifiers ) const;

	const Xcb::XcbApi* mXcb{ nullptr };
	const XkbApi* mXkb{ nullptr };
	xcb_connection_t* mConnection{ nullptr };
	XkbContext mContext{ nullptr, nullptr };
	XkbKeymap mMap{ nullptr, nullptr };
	XkbState mState{ nullptr, nullptr };
	std::array<Uint8, 5> mModifierMasks{};
	Uint8 mEventBase{ 0 };
	bool mDetectableRepeat{ false };
};

} // namespace EE::System::GlobalShortcuts::Private

#endif
