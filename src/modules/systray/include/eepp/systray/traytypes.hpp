#ifndef EE_SYSTRAY_TRAYTYPES_HPP
#define EE_SYSTRAY_TRAYTYPES_HPP

#include <eepp/config.hpp>
#include <eepp/math/vector2.hpp>
#include <string>

// The module and core are separate libraries and can use different link modes.
#if defined( EE_SYSTRAY_STATIC )
#define EE_SYSTRAY_API
#elif defined( EE_SYSTRAY_EXPORTS )
#define EE_SYSTRAY_API EE_API_EXPORT
#else
#define EE_SYSTRAY_API EE_API_IMPORT
#endif

namespace EE::System::SystemTray {

/** Identifies a TrayMenu item. IDs are positive, unique within the process and never reused, so
 * an action for a removed or replaced item can never reach a different item. 0 is the root. */
using TrayMenuItemId = Uint32;

/** Registration state of a TrayIcon. Registration is not a promise of physical visibility: the
 * desktop can place an icon in an overflow area or hide it. */
enum class TrayState : Uint8 {
	/** Visibility was not requested, or was withdrawn by hide(). */
	Hidden,
	/** Visibility was requested and registration is in progress. */
	Registering,
	/** The desktop accepted the icon. */
	Registered,
	/** Visibility was requested, but no usable tray host, runtime or backend exists. The icon
	 * registers automatically when a host appears, where the backend can observe it. */
	Unavailable,
	/** Registration failed. getDiagnostic() describes it; show() retries. */
	Error
};

/** Native presentation used by a TrayIcon. */
enum class TrayBackend : Uint8 { None, StatusNotifierItem, XEmbed, Win32, Cocoa, Haiku };

/** Unix protocol choice. Auto prefers StatusNotifierItem and falls back to XEmbed when no
 * StatusNotifierItem host exists. An explicit protocol never falls back. Ignored elsewhere. */
enum class TrayBackendPreference : Uint8 { Auto, StatusNotifierItem, XEmbed };

/** Hint for primary activation. Menu asks hosts that support it to open the menu on a primary
 * click. Some hosts are menu-oriented and never report primary activation, so an application
 * that can hide to the tray must always offer a menu action that restores it. */
enum class TrayInteraction : Uint8 { Activate, Menu };

enum class TrayEventType : Uint8 {
	/** Primary activation, usually a left click or keyboard selection. */
	Activate,
	/** Reported only by backends that natively distinguish double clicks; it can follow the
	 * Activate of the same click sequence. */
	DoubleClick,
	/** Usually a middle click. */
	SecondaryActivate,
	/** The host asks the application to present a menu. Sent only when the icon has no
	 * TrayMenu; hosts and native backends present an attached TrayMenu themselves. */
	ContextMenu,
	Scroll
};

/** Capability bits of the selected backend. They describe supported operations, not shell
 * behavior: a host may still ignore a hint. */
namespace TrayCapability {

enum : Uint32 {
	Activation = 1u << 0,
	DoubleClick = 1u << 1,
	SecondaryActivation = 1u << 2,
	Scroll = 1u << 3,
	ToolTip = 1u << 4,
	ContextMenu = 1u << 5,
	IconThemeName = 1u << 6,
	TemplateImage = 1u << 7
};

} // namespace TrayCapability

using TrayCapabilities = Uint32;

enum class TrayErrorCode : Uint8 {
	None,
	/** No tray backend exists for this platform or build. */
	Unsupported,
	/** A required runtime library or session service could not be loaded or reached. */
	RuntimeUnavailable,
	/** The backend works but no tray host is running. */
	NoHost,
	/** No usable icon image for this backend. */
	InvalidIcon,
	/** The host or watcher rejected the registration. */
	RegistrationFailed,
	/** The connection to the desktop service was lost. */
	ConnectionFailed,
	PermissionDenied
};

struct TrayDiagnostic {
	TrayErrorCode code{ TrayErrorCode::None };
	std::string message;
};

struct TrayEvent {
	/** Native or host-reported screen coordinates. Hosts may report zero or coordinates in
	 * another output's space, notably on Wayland: do not use them to place windows. */
	Math::Vector2i position;
	/** Scroll steps. Positive is down or right; the host decides the unit. */
	Int32 scrollDelta{ 0 };
	/** An XDG activation token the host provided for this interaction: pass it to
	 * Window::activate() so a window can take the focus under Wayland. Empty when
	 * unavailable. */
	std::string activationToken;
	TrayEventType type{ TrayEventType::Activate };
	bool hasPosition{ false };
	bool horizontalScroll{ false };
};

} // namespace EE::System::SystemTray

#endif
