#ifndef EE_UISCENENODE_HPP
#define EE_UISCENENODE_HPP

#include <eepp/graphics/resourcescope.hpp>
#include <eepp/graphics/systemfontresolver.hpp>
#include <eepp/network/uri.hpp>
#include <eepp/scene/eventconnection.hpp>
#include <eepp/scene/scenenode.hpp>
#include <eepp/system/translator.hpp>
#include <eepp/ui/accessibility/accessibility.hpp>
#include <eepp/ui/colorschemepreferences.hpp>
#include <eepp/ui/css/stylesheet.hpp>
#include <eepp/ui/drawableresolver.hpp>
#include <eepp/ui/keyboardshortcut.hpp>
#include <eepp/ui/layoutinvalidation.hpp>
#include <eepp/ui/uidirection.hpp>
#include <eepp/window/engine.hpp>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace EE { namespace System {
class ThreadPool;
}} // namespace EE::System

using namespace EE::Network;

namespace EE { namespace Graphics {
class Font;
using FontPtr = ResourcePtr<Font>;
}} // namespace EE::Graphics

namespace EE { namespace Network {
class CookieManager;
}} // namespace EE::Network

namespace EE { namespace Window {
class Engine;
}} // namespace EE::Window

namespace EE { namespace UI {

using namespace EE::Scene;

class UITheme;
class UIThemeManager;
class UIIconThemeManager;
class UIEventDispatcher;
class UIWidget;
class UIImage;
class UINode;
class UIDensityReflow;
class UINodeDrawable;
class UITooltip;
class UIWindow;
class UILayout;
class UIIcon;
class UIRoot;
class AccessibilityManager;
class WebResourceCache;
struct WebResourceRequest;
struct WebResourceResult;

namespace CSS {
class StyleSheetParser;
}

// Also declared in webresourcecache.hpp, which is not included here to keep HTTP out of every UI
// file.
using WebResourceCachePtr = std::shared_ptr<WebResourceCache>;
using DocumentSessionId = Uint64;
using CachePartitionId = Uint64;

struct NavigationRequest {
	enum class Target : Uint8 { Current, NewTab };

	URI uri;
	std::string method{ "GET" };
	std::string body;
	std::map<std::string, std::string> extraHeaders;
	const Node* source{ nullptr };
	Uint32 mouseButtons{ 0 };
	Uint32 modifiers{ 0 };
	Target target{ Target::Current };
};

class EE_API UISceneNode : public SceneNode {
  public:
	/**
	 * @brief Creates a new UISceneNode instance.
	 *
	 * This is the factory method for creating UISceneNode instances.
	 *
	 * @param window Pointer to the window to associate with this UI scene node.
	 *               If NULL, uses the current window from Engine.
	 * @param importDefaultResources Whether the scene scope automatically imports the catalog from
	 *                               Graphics::defaultResourceScope(). Keep this enabled for normal
	 *                               application scenes. Disable it for intentionally isolated
	 * scenes that must only resolve local or explicitly imported resources.
	 * @param threadPool Shared worker pool used for asynchronous scene services.
	 * @return Pointer to the newly created UISceneNode instance.
	 */
	static UISceneNode* New( EE::Window::Window* window = NULL, bool importDefaultResources = true,
							 std::shared_ptr<ThreadPool> threadPool = nullptr );

	/** Effective scene density: explicit override, embedded host, then native window. */
	virtual const Float& getPixelDensity() const;

	/** Whether widget metrics are currently being updated for an effective density change. */
	bool isReflowingPixelDensity() const { return mDensityTransition || mApplyingDensityRebinds; }

	bool hasPixelDensityOverride() const;

	/** Reflows the scene at a positive finite density. Zero clears the override.
	 * @note Call only outside [density changes](../../../docs/articles/ui_runtime_rules.md).
	 */
	UISceneNode* setPixelDensity( Float density );

	UISceneNode* clearPixelDensityOverride();

	/**
	 * @brief Destroys the UISceneNode and cleans up resources.
	 *
	 * Deletes theme managers, icon theme manager, font faces, and event dispatcher.
	 * Also calls childDeleteAll() to ensure proper cleanup order (before thread pool).
	 */
	virtual ~UISceneNode();

	/**
	 * @brief Sets the size in density-independent pixels (dp).
	 *
	 * Override of SceneNode::setSize to also update dp size and trigger media changes.
	 *
	 * @param size The new size in dp.
	 * @return Pointer to this node for method chaining.
	 */
	virtual Node* setSize( const Sizef& size );

	/**
	 * @brief Sets the size in density-independent pixels (dp).
	 *
	 * Override of SceneNode::setSize with individual dimensions.
	 *
	 * @param Width The width in dp.
	 * @param Height The height in dp.
	 * @return Pointer to this node for method chaining.
	 */
	virtual Node* setSize( const Float& Width, const Float& Height );

	/**
	 * @brief Sets the size in actual screen pixels.
	 *
	 * Sets the pixel size directly and updates the dp size accordingly.
	 *
	 * @param size The new size in pixels.
	 * @return Pointer to this node for method chaining.
	 */
	UISceneNode* setPixelsSize( const Sizef& size );

	/**
	 * @brief Sets the size in actual screen pixels.
	 *
	 * Sets the pixel size using individual dimensions.
	 *
	 * @param x The width in pixels.
	 * @param y The height in pixels.
	 * @return Pointer to this node for method chaining.
	 */
	UISceneNode* setPixelsSize( const Float& x, const Float& y );

	/**
	 * @brief Sets the viewport size used by viewport-relative CSS and media queries.
	 *
	 * The viewport size is independent from the scene extent. This is useful for embedded,
	 * scrollable scenes whose actual size represents their document extent.
	 *
	 * @param size The viewport size in pixels.
	 */
	void setViewportPixelsSize( const Sizef& size );

	/** Clears the explicit viewport size so the scene extent is used as the viewport. */
	void clearViewportPixelsSize();

	/** @return The explicit viewport size, or the scene extent when no override is set. */
	const Sizef& getViewportPixelsSize() const;

	/**
	 * @brief Sets the node whose world bounds delimit the visible portion of this scene.
	 *
	 * Embedded scenes can have an extent larger than their host viewport. Binding the visible
	 * bounds to the host's clipping node lets render culling use that viewport while preserving the
	 * full scene extent for layout and scrolling. The node must outlive this scene or clear the
	 * binding before it is destroyed.
	 */
	void setVisibleBoundsNode( Node* node );

	/** @return The visible world bounds used for render culling. */
	const Rectf& getVisibleWorldBounds();

	/**
	 * @brief Sets the layout viewport size used by the scene root as the initial containing block.
	 *
	 * Embedded document scenes can have a scroll extent larger than the CSS/layout viewport. This
	 * keeps root/body normal-flow layout viewport-sized while the scroll target owns overflow.
	 */
	void setLayoutViewportPixelsSize( const Sizef& size );

	/** Clears the explicit layout viewport size so the CSS viewport is used. */
	void clearLayoutViewportPixelsSize();

	/** @return The explicit layout viewport size, or the CSS viewport when no override is set. */
	const Sizef& getLayoutViewportPixelsSize() const;

	/**
	 * @brief Controls whether a nested scene automatically follows its direct parent's size.
	 *
	 * Existing nested scenes follow their parent by default.
	 */
	void setFollowParentSize( bool followParentSize );

	/** @return Whether a nested scene automatically follows its direct parent's size. */
	bool followsParentSize() const;

	/**
	 * @brief Binds an embedded scene to host-scene services without copying document state.
	 *
	 * Copies only shared platform/configuration services: dispatcher, DPI/window pointer,
	 * thread pool, color/contrast and font-rendering preferences, and default font/theme pointers.
	 * Stylesheets, URI, referer, cookies, navigation callbacks, actions, roots, resource scope, and
	 * dirty queues remain owned by this scene.
	 */
	void initializeEmbeddedFromHost( UISceneNode* hostScene );

	/** @return Direct embedded UI scenes hosted below this scene's node tree. */
	const std::vector<UISceneNode*>& getChildUISceneNodes() const;

	/** Enables or disables mouse-over highlighting in this scene and embedded UI scenes. */
	void setHighlightOverRecursive( bool highlight );

	/** Enables or disables focus highlighting in this scene and embedded UI scenes. */
	void setHighlightFocusRecursive( bool highlight );

	/** Enables or disables box debug drawing in this scene and embedded UI scenes. */
	void setDrawBoxesRecursive( bool draw );

	/** Enables or disables debug-data drawing in this scene and embedded UI scenes. */
	void setDrawDebugDataRecursive( bool debug );

	/**
	 * @brief Gets the size in density-independent pixels (dp).
	 *
	 * @return The size as a const Sizef reference in dp.
	 */
	const Sizef& getSize() const;

	/**
	 * @brief Updates the UISceneNode.
	 *
	 * Override that adds UI-specific update logic including:
	 * - Updating dirty styles, style states, and layouts
	 * - Handling multiple invalidation passes if needed
	 * - Processing scheduled updates
	 *
	 * @param elapsed The time elapsed since the last update.
	 */
	virtual void update( const Time& elapsed );

	/** Includes pending style, layout and asynchronous resource work.
	 * @see SceneNode::getNextUpdateTime() */
	virtual UpdateSchedule getNextUpdateTime();

	/**
	 * @brief Flushes dirty styles, style states, and layouts without running scene/node updates.
	 *
	 * This is intended for embedded document scenes that need synchronous style/layout settlement
	 * before measuring scroll extent. It must not run actions, timers, scheduled updates, or
	 * arbitrary node update callbacks.
	 */
	void flushDirtyStyleAndLayout();

	/** Whether style and layout queues are clear and no layout pass is active.
	 * This only inspects queue state; it does not perform any work. Check after update()
	 * when an operation needs the geometry settled by the scene's normal layout passes. */
	bool isStyleAndLayoutReady() const;

	/** Runs once at the end of a normal scene update after styles and layouts have settled.
	 * Keep the returned connection alive to wait; destroying it cancels the callback.
	 * Registration never runs the callback immediately. A callback that dirties layout defers
	 * remaining waiters, and callbacks registered during dispatch wait for a later update.
	 * The subscription disconnects before invoking the callback, including if it throws.
	 * No layout pass or timer is forced. Use only on the scene's owning thread. */
	EventConnection onLayoutReady( std::function<void()> callback );

	/**
	 * @brief Sets the translator for internationalization.
	 *
	 * The translator is used to translate strings throughout the UI.
	 *
	 * @param translator The Translator object to set.
	 */
	void setTranslator( Translator translator );

	/**
	 * @brief Sets the translator for internationalization.
	 *
	 * The translator is used to translate strings throughout the UI.
	 *
	 * @param translator The Translator object to set.
	 */
	void setTranslator( Translator&& translator );

	/**
	 * @brief Gets the translator as a const reference.
	 *
	 * @return The const Translator reference.
	 */
	const Translator& getTranslator() const;

	/**
	 * @brief Gets the translator as a non-const reference.
	 *
	 * @return The Translator reference for modification.
	 */
	Translator& getTranslator();

	/**
	 * @brief Gets a translated string.
	 *
	 * Translates the given string using the translator. Supports special
	 * @string syntax for lookups and function-style expressions.
	 *
	 * @param str The string to translate.
	 * @return The translated string, or the original if no translation found.
	 */
	String getTranslatorString( const std::string& str );

	/**
	 * @brief Gets a translated string with default value.
	 *
	 * Similar to getTranslatorString() but returns defaultValue if translation
	 * is not found.
	 *
	 * @param str The string to translate.
	 * @param defaultValue The default value to use if translation fails.
	 * @return The translated string or default value.
	 */
	String getTranslatorString( const std::string& str, const String& defaultValue );

	/**
	 * @brief Gets a translated string from a translation key.
	 *
	 * Looks up the translation using the specified key.
	 *
	 * @param key The translation key to look up.
	 * @param defaultValue The default value if key not found.
	 * @return The translated string or default value.
	 */
	String getTranslatorStringFromKey( const std::string& key, const String& defaultValue );

	/**
	 * @brief Translates a string (internationalization shorthand).
	 *
	 * Convenience method equivalent to getTranslatorStringFromKey().
	 *
	 * @param key The translation key.
	 * @param defaultValue The default value if translation not found.
	 * @return The translated string or default value.
	 */
	String i18n( const std::string& key, const String& defaultValue );

	/**
	 * @brief Loads UI layout from an XML node.
	 *
	 * Parses the XML node and creates UIWidgets accordingly.
	 *
	 * @param node The XML node to load from.
	 * @param parent The parent node to attach widgets to (default: this).
	 * @param marker A marker value to associate with loaded styles.
	 * @return The root UIWidget created, or NULL if none.
	 */
	UIWidget* loadLayoutNodes( pugi::xml_node node, Node* parent, const Uint32& marker );

	/**
	 * @brief Loads a UI layout from a file.
	 *
	 * Parses an XML layout file and creates the UI hierarchy.
	 *
	 * @param layoutPath Path to the layout file.
	 * @param parent Parent node for the layout (default: this).
	 * @param marker Marker for style association.
	 * @return The root widget, or NULL if loading failed.
	 */
	UIWidget* loadLayoutFromFile( const std::string& layoutPath, Node* parent = NULL,
								  const Uint32& marker = 0 );

	/**
	 * @brief Loads a UI layout from a string.
	 *
	 * Parses an XML string and creates the UI hierarchy.
	 *
	 * @param layoutString The XML layout string.
	 * @param parent Parent node for the layout (default: this).
	 * @param marker Marker for style association.
	 * @return The root widget, or NULL if parsing failed.
	 */
	UIWidget* loadLayoutFromString( const std::string& layoutString, Node* parent = NULL,
									const Uint32& marker = 0 );

	/**
	 * @brief Loads a UI layout from a C string.
	 *
	 * Parses an XML C-string and creates the UI hierarchy.
	 *
	 * @param layoutString The XML layout C-string.
	 * @param parent Parent node for the layout (default: this).
	 * @param marker Marker for style association.
	 * @return The root widget, or NULL if parsing failed.
	 */
	UIWidget* loadLayoutFromString( const char* layoutString, Node* parent = NULL,
									const Uint32& marker = 0 );

	/**
	 * @brief Loads a UI layout from a memory buffer.
	 *
	 * Parses XML from a memory buffer and creates the UI hierarchy.
	 *
	 * @param buffer Pointer to the XML data in memory.
	 * @param bufferSize Size of the buffer in bytes.
	 * @param parent Parent node for the layout (default: this).
	 * @param marker Marker for style association.
	 * @return The root widget, or NULL if parsing failed.
	 */
	UIWidget* loadLayoutFromMemory( const void* buffer, Int32 bufferSize, Node* parent = NULL,
									const Uint32& marker = 0 );

	/**
	 * @brief Loads a UI layout from an I/O stream.
	 *
	 * Reads XML from an IOStream and creates the UI hierarchy.
	 *
	 * @param stream The input stream to read from.
	 * @param parent Parent node for the layout (default: this).
	 * @param marker Marker for style association.
	 * @return The root widget, or NULL if reading or parsing failed.
	 */
	UIWidget* loadLayoutFromStream( IOStream& stream, Node* parent = NULL,
									const Uint32& marker = 0 );

	/**
	 * @brief Loads a UI layout from a pack file.
	 *
	 * Extracts XML from a pack (archive) and creates the UI hierarchy.
	 *
	 * @param pack Pointer to the Pack to read from.
	 * @param FilePackPath Path within the pack to the layout file.
	 * @param parent Parent node for the layout (default: this).
	 * @return The root widget, or NULL if extraction or parsing failed.
	 */
	UIWidget* loadLayoutFromPack( Pack* pack, const std::string& FilePackPath,
								  Node* parent = NULL );

	/**
	 * @brief Sets the stylesheet for this UISceneNode.
	 *
	 * Replaces the current stylesheet with a new one and optionally loads
	 * the styles immediately.
	 *
	 * @param styleSheet The CSS StyleSheet to set.
	 * @param loadStyle If true, applies the styles immediately (default: true).
	 */
	void setStyleSheet( const CSS::StyleSheet& styleSheet, bool loadStyle = true );

	/**
	 * @brief Sets the stylesheet from an inline CSS string.
	 *
	 * Parses the CSS string and sets it as the stylesheet.
	 *
	 * @param inlineStyleSheet The CSS stylesheet as a string.
	 */
	void setStyleSheet( const std::string& inlineStyleSheet );

	/**
	 * @brief Combines a stylesheet with the existing one.
	 *
	 * Merges the given stylesheet into the current stylesheet.
	 *
	 * @param styleSheet The CSS StyleSheet to combine.
	 * @param forceReloadStyle If true, forces immediate style reload (default: true).
	 * @param baseURI If the resource was loaded from an URI, pass the URI in order to solve
	 * relative paths in CSS
	 * @param sourceOrder Reserved document order for a stylesheet loaded asynchronously.
	 */
	void combineStyleSheet( const CSS::StyleSheet& styleSheet, bool forceReloadStyle = true,
							URI baseURI = {},
							std::optional<CSS::StyleSheet::SourceOrder> sourceOrder = {},
							const URI& document = {} );

	/**
	 * @brief Combines an inline stylesheet with the existing one.
	 *
	 * Parses the CSS string and merges it with the current stylesheet.
	 *
	 * @param inlineStyleSheet The CSS stylesheet as a string.
	 * @param forceReloadStyle If true, forces immediate style reload (default: true).
	 * @param marker Marker to associate with the new styles.
	 * @param baseURI If the resource was loaded from an URI, pass the URI in order to solve
	 * relative paths in CSS
	 * @param sourceOrder Reserved document order for a stylesheet loaded asynchronously.
	 */
	void combineStyleSheet( const std::string& inlineStyleSheet, bool forceReloadStyle = true,
							const Uint32& marker = 0, URI baseURI = {},
							std::optional<CSS::StyleSheet::SourceOrder> sourceOrder = {},
							const URI& document = {} );

	/**
	 * @brief Gets the reference to the current stylesheet.
	 *
	 * @return Reference to the CSS StyleSheet.
	 */
	CSS::StyleSheet& getStyleSheet();

	/**
	 * @brief Checks if a stylesheet is set.
	 *
	 * @return True if a non-empty stylesheet exists, false otherwise.
	 */
	bool hasStyleSheet();

	/**
	 * @brief Checks if the UISceneNode is currently loading.
	 *
	 * This flag is set during layout loading operations.
	 *
	 * @return Const reference to the loading state boolean.
	 */
	bool isLoading() const;

	/**
	 * @brief Gets the UIThemeManager.
	 *
	 * The theme manager is responsible for loading and providing UI themes.
	 *
	 * @return Pointer to the UIThemeManager.
	 */
	UIThemeManager* getUIThemeManager() const;

	/**
	 * @brief Changes the default UI font size (and font) at runtime.
	 *
	 * Sets them as the theme manager's and default theme's defaults, which new text uses, and
	 * updates existing widgets whose stylesheet does not set them, through
	 * UINode::onDefaultFontChange().
	 *
	 * @param font The new default font, or null to keep the current one.
	 * @param size The new default font size, in pixels.
	 */
	void applyDefaultFont( Graphics::Font* font, Float size );

	/**
	 * @brief Changes font hinting and antialiasing at runtime.
	 *
	 * Applies them to this scene's fonts and to the default resource scope, where the
	 * application's base UI fonts live (as UIApplication does at startup), then redraws.
	 */
	void setFontRendering( Graphics::FontHinting hinting, Graphics::FontAntialiasing antialiasing );

	/**
	 * @brief Gets the root widget of this UISceneNode.
	 *
	 * The root is a UIRoot widget that contains all other UI widgets.
	 *
	 * @return Pointer to the root UIWidget.
	 */
	UIWidget* getRoot() const;

	/** Lazily creates and returns the live accessibility query resolver. */
	AccessibilityManager* getAccessibilityManager();

	const AccessibilityManager* getAccessibilityManager() const {
		return getExistingAccessibilityManager();
	}

	/** Selects native accessibility for this root scene. Nested scenes delegate to their host.
	 * Changes requested inside an accessibility callback take effect on the next scene update,
	 * after the current native request has finished. */
	UISceneNode* setAccessibilityPolicy( AccessibilityPolicy policy );

	AccessibilityPolicy getAccessibilityPolicy() const;

	/** Asks assistive clients to speak a message (for example "Build finished") without moving
	 * focus. Costs nothing while no client is active. */
	void announceForAccessibility( const String& message,
								   AccessibilityLive priority = AccessibilityLive::Polite );

	bool hasActiveAccessibilityClients() const {
		return !( mNodeFlags & NODE_FLAG_CLOSE ) &&
			   ( mHostUISceneNode ? mHostUISceneNode->hasActiveAccessibilityClients()
								  : ( mAccessibilityState & AccessibilityClientActive ) != 0 );
	}

	/**
	 * @brief Sets the UI direction of the scene root. Every widget that does not override its
	 * direction inherits it. Equivalent to getRoot()->setDirection( direction ).
	 */
	void setDirection( UIDirection direction );

	/** @return The effective UI direction of the scene root. */
	UIDirection getDirection() const;

	/**
	 * @brief Invalidates the style of a widget.
	 *
	 * Marks the widget's style as needing to be reloaded. The widget will
	 * have its CSS re-applied during the next update cycle.
	 *
	 * @param widget Pointer to the UIWidget to invalidate.
	 * @param tryReinsert If true, re-evaluates the dirty-ancestor relationship for an already
	 * queued widget after reparenting. Descendant entries are coalesced during processing.
	 */
	void invalidateStyle( UIWidget* widget, bool tryReinsert = false );

	/**
	 * @brief Invalidates the style state of a widget.
	 *
	 * Marks the widget's style state (pseudo-classes) as needing to be
	 * re-evaluated and re-applied.
	 *
	 * @param widget Pointer to the UIWidget to invalidate.
	 * @param disableCSSAnimations If true, disables CSS animations during the update.
	 * @param tryReinsert If true, re-evaluates the dirty-ancestor relationship and animation policy
	 * for an already queued widget after reparenting. Descendant entries are coalesced during
	 * processing.
	 */
	void invalidateStyleState( UIWidget* widget, bool disableCSSAnimations = false,
							   bool tryReinsert = false );

	/**
	 * @brief Invalidates the layout of a UILayout widget.
	 *
	 * Marks the layout as needing to be recalculated. The layout will be
	 * updated during the next update cycle.
	 *
	 * @param widget Pointer to the UILayout to invalidate.
	 */
	void invalidateLayout( UILayout* widget, LayoutInvalidationFlags reasons = 0 );

	/**
	 * @brief Sets the loading state flag.
	 *
	 * This is typically managed internally but can be set manually if needed.
	 *
	 * @param isLoading The loading state to set.
	 */
	void setIsLoading( bool isLoading );

	/**
	 * @brief Updates all dirty layouts.
	 *
	 * Processes the mDirtyLayouts set and calls updateLayoutTree() on each
	 * layout that needs recalculation.
	 */
	void updateDirtyLayouts();

	/**
	 * @brief Updates all dirty styles.
	 *
	 * Processes the mDirtyStyle set and calls reloadStyle() on each widget
	 * that needs its CSS style re-applied.
	 */
	void updateDirtyStyles();

	/**
	 * @brief Updates all dirty style states.
	 *
	 * Processes the mDirtyStyleState set and calls
	 * reportStyleStateChangeRecursive() on each widget that needs its
	 * pseudo-class state re-evaluated.
	 */
	void updateDirtyStyleStates();

	/**
	 * @brief Checks if dirty layouts are currently being updated.
	 *
	 * Useful to avoid re-entrancy or to check if layout updates are in progress.
	 *
	 * @return Const reference to the boolean indicating layout update status.
	 */
	bool isUpdatingLayouts() const;

	/**
	 * @brief Gets the UIIconThemeManager.
	 *
	 * The icon theme manager handles lookups of icon drawables by name.
	 *
	 * @return Pointer to the UIIconThemeManager.
	 */
	UIIconThemeManager* getUIIconThemeManager() const;

	/**
	 * @brief Finds an icon by name.
	 *
	 * Searches the icon theme manager for an icon with the specified name.
	 *
	 * @param iconName The name of the icon to find.
	 * @return Pointer to the UIIcon, or nullptr if not found.
	 */
	UIIcon* findIcon( const std::string& iconName );

	/**
	 * @brief Finds an icon drawable by name and size.
	 *
	 * Convenience method that gets an icon and then retrieves a drawable
	 * of the specified size.
	 *
	 * @param iconName The name of the icon to find.
	 * @param drawableSize The desired size of the drawable in pixels.
	 * @return Pointer to the Drawable, or nullptr if not found.
	 */
	DrawablePtr findIconDrawable( const std::string& iconName, const size_t& drawableSize );

	/** @return This scene's drawable resolver. */
	DrawableResolver& getDrawableResolver();

	/** @return This scene's drawable resolver. */
	const DrawableResolver& getDrawableResolver() const;

	/**
	 * @brief Gets the keybindings manager.
	 *
	 * The keybindings system maps keyboard shortcuts to commands.
	 *
	 * @return Reference to the KeyBindings object.
	 */
	KeyBindings& getKeyBindings();

	/**
	 * @brief Sets the keybindings.
	 *
	 * Replaces the current keybindings with a new set.
	 *
	 * @param keyBindings The KeyBindings object to set.
	 */
	void setKeyBindings( const KeyBindings& keyBindings );

	/**
	 * @brief Adds a keybinding from string shortcut to command.
	 *
	 * Shortcut format is typically like "Ctrl+S" or "Alt+Enter".
	 *
	 * @param shortcut The string representation of the shortcut.
	 * @param command The command to execute when shortcut is pressed.
	 */
	void addKeyBindingString( const std::string& shortcut, const std::string& command );

	/**
	 * @brief Adds a keybinding from Shortcut to command.
	 *
	 * @param shortcut The KeyBindings::Shortcut structure.
	 * @param command The command to execute when shortcut is pressed.
	 */
	void addKeyBinding( const KeyBindings::Shortcut& shortcut, const std::string& command );

	/**
	 * @brief Replaces a keybinding using string shortcut.
	 *
	 * If the shortcut already exists, it is replaced; otherwise it is added.
	 *
	 * @param shortcut The string representation of the shortcut.
	 * @param command The command to execute.
	 */
	void replaceKeyBindingString( const std::string& shortcut, const std::string& command );

	/**
	 * @brief Replaces a keybinding using Shortcut.
	 *
	 * If the shortcut already exists, it is replaced; otherwise it is added.
	 *
	 * @param shortcut The KeyBindings::Shortcut structure.
	 * @param command The command to execute.
	 */
	void replaceKeyBinding( const KeyBindings::Shortcut& shortcut, const std::string& command );

	/**
	 * @brief Adds multiple keybindings from string map.
	 *
	 * @param binds Map of shortcut strings to command strings.
	 */
	void addKeyBindsString( const std::map<std::string, std::string>& binds );

	/**
	 * @brief Adds multiple keybindings from Shortcut map.
	 *
	 * @param binds Map of KeyBindings::Shortcut to command strings.
	 */
	void addKeyBinds( const KeyBindings::ShortcutMap& binds );

	typedef std::function<void()> KeyBindingCommand;

	/**
	 * @brief Sets a function to execute for a command.
	 *
	 * Associates a command string with a callable function. This allows
	 * keybindings to trigger custom code.
	 *
	 * @param command The command string.
	 * @param func The function to call when the command is executed.
	 */
	void setKeyBindingCommand( const std::string& command, KeyBindingCommand func );
	void removeKeyBindingCommand( const std::string& command );

	/**
	 * @brief Executes a keybinding command.
	 *
	 * Triggers the function associated with the given command string.
	 *
	 * @param command The command string to execute.
	 */
	void executeKeyBindingCommand( const std::string& command );

	/**
	 * @brief Gets the UI-specific event dispatcher.
	 *
	 * Casts the generic event dispatcher to a UIEventDispatcher.
	 *
	 * @return Pointer to the UIEventDispatcher, or nullptr if not set.
	 */
	UIEventDispatcher* getUIEventDispatcher() const;

	/**
	 * @brief Gets the current color scheme preference.
	 *
	 * @return The ColorSchemePreference (Light or Dark).
	 */
	ColorSchemePreference getColorSchemePreference() const;

	//! Updates the macOS titlebar from the active theme after changing the color scheme or style.
	void updateWindowTitleBarColor();

	/**
	 * @brief Sets the color scheme preference from extended preference.
	 *
	 * Converts extended preference (Light/Dark/System) to standard preference.
	 * For System, detects OS preference automatically.
	 *
	 * @param colorSchemePreference The extended ColorSchemeExtPreference.
	 */
	void setColorSchemePreference( const ColorSchemeExtPreference& colorSchemePreference );

	/**
	 * @brief Sets the color scheme preference directly.
	 *
	 * Controls whether the UI uses light or dark color scheme by default.
	 *
	 * @param colorSchemePreference The ColorSchemePreference.
	 */
	void setColorSchemePreference( const ColorSchemePreference& colorSchemePreference );

	/**
	 * @brief Gets the current contrast preference.
	 * @return The ContrastPreference.
	 */
	ContrastPreference getContrastPreference() const;

	/**
	 * @brief Sets the contrast preference from extended preference.
	 * @param contrastPreference The extended ContrastExtPreference.
	 */
	void setContrastPreference( const ContrastExtPreference& contrastPreference );

	/**
	 * @brief Sets the contrast preference directly.
	 * @param contrastPreference The ContrastPreference.
	 */
	void setContrastPreference( const ContrastPreference& contrastPreference );

	/** Sets the OpenType feature hints inherited by text-producing widgets in this scene. */
	void setDefaultTextHints( Uint32 textHints );

	Uint32 getDefaultTextHints() const;

	/**
	 * @brief Sets the default smooth-scrolling policy for this UI scene hierarchy.
	 *
	 * Embedded UI scenes inherit the value from their root host scene. New scrollable widgets
	 * snapshot this value when they are created and can override it individually. When applyNow is
	 * true, all existing scrollable widgets in the hierarchy are updated too.
	 */
	UISceneNode* setSmoothScrollEnabled( bool enabled, bool applyNow = false );

	/** @return The smooth-scrolling default inherited from the root host UI scene. */
	bool isSmoothScrollEnabled() const;

	static Uint32 resolveTextHints( Uint32 defaultHints, Uint32 overrideValue,
									Uint32 overrideMask );

	/**
	 * @brief Gets the maximum invalidation depth.
	 *
	 * This controls how many times the update cycle will re-process dirty
	 * states to ensure all cascading style/layout changes are applied.
	 *
	 * @return Const reference to max invalidation depth.
	 */
	const Uint32& getMaxInvalidationDepth() const;

	/**
	 * @brief Sets the maximum invalidation depth.
	 *
	 * @param maxInvalidationDepth The maximum number of invalidation passes.
	 */
	void setMaxInvalidationDepth( const Uint32& maxInvalidationDepth );

	/**
	 * @brief Transforms node-local coordinates to world coordinates.
	 *
	 * Override that uses dp (density-independent pixels) positions.
	 *
	 * @param Pos Reference to the position to transform (modified in place).
	 */
	void nodeToWorldTranslation( Vector2f& Pos ) const;

	/**
	 * @brief Reloads the UI styles.
	 *
	 * Forces all widgets to re-apply their CSS styles, optionally disabling
	 * animations, forcing re-application, or resetting property caches.
	 *
	 * @param disableAnimations If true, CSS animations are disabled during reload.
	 * @param forceReApplyProperties If true, all properties are re-applied even if unchanged.
	 * @param resetPropertiesCache If true, property cache is cleared.
	 */
	void reloadStyle( bool disableAnimations = false, bool forceReApplyProperties = false,
					  bool resetPropertiesCache = false );

	/**
	 * @brief Checks if a thread pool is available.
	 *
	 * @return True if a thread pool has been set, false otherwise.
	 */
	bool hasThreadPool() const;

	/**
	 * @brief Gets the thread pool.
	 *
	 * @return Shared pointer to the ThreadPool, or nullptr if none set.
	 */
	std::shared_ptr<ThreadPool> getThreadPool();

	/**
	 * @brief Sets the thread pool for background tasks.
	 *
	 * @param threadPool Shared pointer to the ThreadPool to use.
	 */
	void setThreadPool( const std::shared_ptr<ThreadPool>& threadPool );

	/** @return The Graphics resource lookup and ownership boundary of this scene. */
	const Graphics::ResourceScopePtr& getResourceScope() const;

	/**
	 * @brief Replaces this scene's resource boundary, allowing intentional sharing between scenes.
	 *
	 * Scenes created with default-resource importing enabled also import the default catalog into
	 * the replacement scope. Scenes created with it disabled leave the replacement scope unchanged.
	 */
	UISceneNode* setResourceScope( Graphics::ResourceScopePtr resourceScope );

	/**
	 * @brief Applies a borrowed theme to the widgets in this UI scene.
	 *
	 * Each affected widget stores a non-owning `UITheme*`; this function does not retain @p theme.
	 * The theme must therefore outlive every widget using it. Normally callers establish that
	 * lifetime first by adding the corresponding `UIThemePtr` to this scene's UIThemeManager or by
	 * setting it as the manager's default theme.
	 *
	 * @param theme Borrowed theme to apply recursively. May be null to clear explicit widget
	 * themes.
	 */
	void setTheme( UITheme* theme );

	/**
	 * @brief Gets the current media features.
	 *
	 * Returns information about the current media environment (screen size,
	 * resolution, color scheme, etc.) for CSS media queries.
	 *
	 * @return CSS::MediaFeatures structure with current media values.
	 */
	CSS::MediaFeatures getMediaFeatures() const;

	/**
	 * @brief Loads UI nodes from XML.
	 *
	 * Core method that parses XML and creates widget hierarchy.
	 *
	 * @param node The XML node to parse.
	 * @param parent The parent to attach widgets to.
	 * @param marker Marker for style association.
	 * @return Vector of root widgets created.
	 */
	SmallVector<UIWidget*, 8> loadNode( pugi::xml_node node, Node* parent,
										const Uint32& marker = 0 );

	/** Sets the document / scene URI used to resolve paths of inner elements */
	void setURI( const URI& uri );

	/** Sets the document / scene URI used to resolve paths from a complete URI (with
	 * path+query+fragment+etc) */
	void setURIFromURL( const URI& url );

	/** @return the document / scene URI used to resolve paths of inner elements */
	const URI& getURI() const { return mURI; }

	/** Handles opening an specific URI */
	void openURL( URI uri );

	/** Handles navigation (GET/POST) with request body and custom headers. */
	void navigate( const NavigationRequest& request );

	/** Sets a callback to intercept navigate() calls. Return true to handle the request,
	 * false to fall through to the URL interceptor and default handling. */
	void setNavigationInterceptorCb( std::function<bool( const NavigationRequest& request )> cb ) {
		mNavigationInterceptorCb = std::move( cb );
	};

	/** Registers an interceptor for requests originating in root's subtree. Interceptors run from
	 * the source's nearest scope outward, before the scene-wide callback. Pass an empty callback
	 * to unregister; the owner must unregister before root is destroyed or when it moves scenes.
	 * Registration requires root to be this scene or a descendant. Unregistration also accepts
	 * roots that have already left the scene's tree.
	 * Each scope supports one callback. Requests without a source use the scene-wide callback.
	 * Returns true on registration/replacement or removal, and false for an invalid root or
	 * when attempting to remove a scope that is not registered. */
	bool setNavigationInterceptorCb( const Node* root,
									 std::function<bool( const NavigationRequest& request )> cb );

	/**
	 * Solves a relative path with no scheme or authority into a complete URI.
	 * @param baseURI If must solve from a specific baseURI it must be passed here.
	 */
	URI solveRelativePath( URI uri, URI baseURI = {} );

	/** @return The document referer */
	URI getReferer() const { return mReferer; };

	const CookieManager& getCookieManager() const { return *mCookieManager; }

	CookieManager& getCookieManager() { return *mCookieManager; }

	/** Share one cookie jar across document scenes. Passing nullptr creates a fresh private jar. */
	void setCookieManager( std::shared_ptr<CookieManager> manager );

	const WebResourceCachePtr& getWebResourceCache() const { return mWebResourceCache; }

	UISceneNode* setWebResourceCache( WebResourceCachePtr cache, CachePartitionId partition = 0 );

	DocumentSessionId getDocumentSessionId() const { return mDocumentSessionId; }

	Uint64 beginDocumentNavigation( const URI& uri );

	Uint64 getDocumentGeneration() const;

	/** Combines the content of a "style" element of a document (see UIWidget::getDocumentURI()). */
	void combineDocumentStyleSheet( const std::string& css, Uint32 marker, const URI& document );

	/** @return The URI of the document the scene shows. It is empty if it doesn't show one. */
	const URI& getDocumentURI() const { return mReferer.empty() ? mURI : mReferer; }

	/** @return True if a document can load the local files. Only the local documents can, and what
	 * isn't in a document. */
	static bool canLoadFiles( const URI& document );

	/** @return True if the document of the scene can load the resource through
	 * requestWebResource() and requestWebTexture(). There must be a loader for its scheme (see
	 * WebResourceCache::setDefaultSchemeFetcher()), and the document must be allowed to use it:
	 * - Every document can load http(s) resources.
	 * - A document from http(s) can't load anything else: a page must not reach the servers and
	 *   devices of the user.
	 * - A document of another scheme can also load what shares its scheme and authority.
	 * - A local document, or a scene that doesn't show a document, can load everything.
	 * It is false for the resources that don't go through the web cache: files (see
	 * canLoadFiles()), data URIs and the ones without a scheme. */
	bool canRequestResource( const URI& uri ) const;

	/** The same for a document that isn't the one of the scene, as the one of a markdown view. */
	bool canRequestResource( const URI& uri, const URI& document ) const;

	/** Requests a resource for the document of the scene. Anything but a document that
	 * canRequestResource() rejects is ignored, without calling the callback. */
	void requestWebResource( WebResourceRequest request,
							 std::function<void( const WebResourceResult& )> callback );

	/** Requests an image. It returns nothing if canRequestResource() rejects it. */
	Graphics::TexturePtr
	requestWebTexture( WebResourceRequest request,
					   std::function<void( const WebResourceResult& )> callback = {} );

	void invalidateAsyncResourceLoads();

	virtual void invalidate( Node* invalidator );

	Font* getFontFromNamesList( std::string_view names, Uint32 fontStyle = 0,
								FontWeight weight = FontWeight::Normal ) const;

	std::string getFontFamilyName( Font* font ) const;

	void clearFontFaces();

	Font* reevaluateFontStyle( Font* currentFont, Uint32 fontStyle,
							   FontWeight weight = FontWeight::Normal ) const;

	void loadFontStyleVariants( Font* font, const std::string& family ) const;

	Uint32 getCurrentMarker() const { return mCurrentMarker; }

	void loadHTMLBasicCSS();

	void loadHTMLBaseCSS();

	struct AsyncResourceLoadState {
		std::atomic<UISceneNode*> owner{ nullptr };
		std::atomic<bool> alive{ true };
		std::atomic<Uint64> generation{ 0 };
	};

	using AsyncResourceMainThreadFunc = std::function<void( UISceneNode* )>;

	std::shared_ptr<AsyncResourceLoadState> getAsyncResourceLoadState() const;

	static bool
	isAsyncResourceLoadCurrent( const std::shared_ptr<AsyncResourceLoadState>& resourceState,
								Uint64 generation );

	static void
	runAsyncResourceOnMainThread( const std::shared_ptr<AsyncResourceLoadState>& resourceState,
								  Uint64 generation, AsyncResourceMainThreadFunc func,
								  const Time& delay = Seconds( 0 ) );

	/** The tooltips that are visible, from the first to the last opened. */
	const std::vector<UITooltip*>& getOpenTooltips() const;

	/** Hides every open tooltip. It also happens when the window loses the keyboard focus. */
	void hideTooltips();

  protected:
	friend class EE::UI::UIWindow;
	friend class EE::UI::UIWidget;
	friend class EE::UI::UIImage;
	friend class EE::UI::UIStyle;
	friend class EE::UI::UINode;
	friend class EE::UI::UIDensityReflow;
	friend class EE::UI::UINodeDrawable;
	friend class EE::UI::UITooltip;
	friend class EE::UI::AccessibilityManager;
	friend class DrawableResolver;
	friend class EE::Window::Engine;

	static void
	postAsyncResourceOnMainThread( const std::shared_ptr<AsyncResourceLoadState>& resourceState,
								   Uint64 generation, AsyncResourceMainThreadFunc func,
								   const Time& delay = Seconds( 0 ) );

	// Engine lifecycle boundary for process-static main-thread resource deliveries. Shutdown first
	// rejects execution while retaining captures, then purges them after scene-owned producers have
	// joined. A recreated Engine explicitly reopens the queue.
	static void openAsyncResourceMainThreadQueue();
	static void beginAsyncResourceMainThreadQueueShutdown();
	static void finishAsyncResourceMainThreadQueueShutdown();

	UIRoot* mRoot{ nullptr };
	std::unique_ptr<AccessibilityManager> mAccessibilityManager;
	Sizef mDpSize;
	struct DensityTransitionState;
	DensityTransitionState* mDensityTransition{ nullptr };
	SmallVector<UISceneNode*, 4>* mRefreshingChildScenes{ nullptr };
	struct DensityRebind {
		UINode* node;
		Float previousDensity;
		Uint32 depth{ 0 };
	};
	SmallVector<DensityRebind, 0> mPendingDensityRebinds;
	Float mPixelDensity{ 1.f };
	Float mPixelDensityOverride{ 0.f };
	Uint32 mWindowDisplayMetricsVersion{ 0 };
	Uint32 mFlags;
	Translator mTranslator;
	std::vector<UIWindow*> mWindowsList;
	CSS::StyleSheet mStyleSheet;
	static constexpr Uint8 AccessibilityPolicyMask = 0x03;
	static constexpr Uint8 AccessibilityClientActive = 0x04;
	bool mIsLoading{ false };
	bool mUpdatingLayouts{ false };
	bool mApplyingDensityRebinds{ false };
	// From the start of a density change until its restore callbacks: anchors resolve from the
	// logical distances kept, in the repair after the layout pass, not as geometry changes.
	bool mSettlingDensityGeometry{ false };
	bool mStyleDuringLoad{ false };
	Uint8 mAccessibilityState{ static_cast<Uint8>( AccessibilityPolicy::Auto ) };
	Uint32 mPendingRemoteStyleSheetLoads{ 0 };
	bool mRemoteStyleSheetChanged{ false };
	UIThemeManager* mUIThemeManager{ nullptr };
	UIIconThemeManager* mUIIconThemeManager{ nullptr };
	std::vector<Graphics::FontPtr> mFontFaces;
	UnorderedMap<std::string, Font*> mFontFaceAliases;
	UnorderedMap<Font*, std::string> mFontFaceFamilies;
	std::shared_ptr<AsyncResourceLoadState> mAsyncResourceLoadState;
	bool mImportDefaultResources{ true };
	Graphics::ResourceScopePtr mResourceScope;
	DrawableResolver mDrawableResolver;
	WebResourceCachePtr mWebResourceCache;
	DocumentSessionId mDocumentSessionId{ 0 };
	KeyBindings mKeyBindings;
	std::map<std::string, KeyBindingCommand> mKeyBindingCommands;
	UnorderedSet<UIWidget*> mDirtyStyle;
	UnorderedSet<UIWidget*> mDirtyStyleState;
	UnorderedMap<UIWidget*, bool> mDirtyStyleStateCSSAnimations;
	// Shared snapshot storage for style and style-state processing. The bool is ignored by the
	// style pass and stores the disable-animations flag for the style-state pass.
	SmallVector<std::pair<UIWidget*, bool>, 64> mDirtyStylesSnapshot;
	UnorderedSet<UILayout*> mDirtyLayouts;
	SmallVector<UILayout*, 64> mDirtyLayoutsSnapshot;
	std::vector<std::pair<Float, std::string>> mTimes;
	std::vector<UISceneNode*> mChildUISceneNodes;
	ColorSchemePreference mColorSchemePreference{ ColorSchemePreference::Dark };
	ContrastPreference mContrastPreference{ ContrastPreference::NoPreference };
	Uint32 mDefaultTextHints{ 0 };
	std::vector<UITooltip*> mOpenTooltips;
	Uint32 mMaxInvalidationDepth{ 3 };
	Node* mCurParent{ nullptr };
	UISceneNode* mHostUISceneNode{ nullptr };
	//! Offscreen target UINodeDrawable clips rounded background layers with; created on first
	//! use and shared by every node of the scene, it only grows.
	FrameBufferUniquePtr mLayerFrameBuffer;
	bool mLayerFrameBufferFailed{ false };
	/** An onLayoutReady() waiter was added since the last dispatch: the next update serves it,
	 * even when the scene is already settled. */
	bool mLayoutReadyWaiterAdded{ false };
	Uint32 mCurOnSizeChangeListener{ 0 };
	Uint32 mCurrentMarker{ 0 };
	Sizef mViewportPixelsSize;
	bool mHasViewportPixelsSize{ false };
	Node* mVisibleBoundsNode{ nullptr };
	Sizef mLayoutViewportPixelsSize;
	bool mHasLayoutViewportPixelsSize{ false };
	bool mFollowParentSize{ true };
	bool mSmoothScrollEnabled{ false };
	bool mOwnsEventDispatcher{ true };
	std::shared_ptr<ThreadPool> mThreadPool;
	URI mURI;
	URI mReferer;
	std::function<bool( const NavigationRequest& request )> mNavigationInterceptorCb;
	UnorderedMap<const Node*, std::function<bool( const NavigationRequest& )>>
		mScopedNavigationInterceptors;
	std::shared_ptr<CookieManager> mCookieManager;

	/**
	 * @brief Protected constructor.
	 *
	 * Creates a UISceneNode with optional window association.
	 *
	 * @param window Pointer to the window, or NULL for default.
	 * @param importDefaultResources Whether the scene scope imports the default resource catalog.
	 * @param threadPool Shared worker pool used for asynchronous scene services.
	 */
	explicit UISceneNode( EE::Window::Window* window = NULL, bool importDefaultResources = true,
						  std::shared_ptr<ThreadPool> threadPool = nullptr );

	/**
	 * @brief Handles node resize.
	 *
	 * Called when the window resizes. Updates the node size accordingly.
	 *
	 * @param win Pointer to the window that was resized.
	 */
	virtual void resizeNode( EE::Window::Window* win );

	/**
	 * @brief Called when debug data drawing setting changes.
	 *
	 * Override to respond to changes in drawDebugData flag.
	 */
	virtual void onDrawDebugDataChange();

	/**
	 * @brief Requests focus for this scene node.
	 *
	 * Delegates to the event dispatcher to set focus on the root widget.
	 *
	 * @param reason The reason for the focus request.
	 * @return Pointer to this node, or nullptr if focus failed.
	 */
	virtual Node* setFocus( NodeFocusReason reason = NodeFocusReason::Unknown );

	/**
	 * @brief Called when this node's parent changes.
	 *
	 * Handles event dispatcher updates and size propagation.
	 */
	virtual void onParentChange();

	virtual void onSceneChange();

	void updateParentSizeListener();
	void resizeToParent();
	void onViewportPixelsSizeChange();
	const Sizef& getRootPixelsSize() const;

	void refreshPixelDensity();
	void refreshDisplayDPI();
	void refreshChildSceneMetrics();

	void onPixelDensityChange( Float oldDensity, Float newDensity );

	Float removeDensityTransitionNode( UINode* node );

	Float cancelDensityRebind( UINode* node );

	void applyPendingDensityRebinds();
	bool isDensityTransitionNode( const UINode* node ) const;

	UISceneNode* getHostUISceneNode() const;
	void updateHostUISceneNode();
	void registerChildUISceneNode( UISceneNode* sceneNode );
	void unregisterChildUISceneNode( UISceneNode* sceneNode );

	/**
	 * @brief Sets the internal pixel size without triggering update cycles.
	 *
	 * Used internally for size adjustments that shouldn't generate events.
	 *
	 * @param size The new size in pixels.
	 */
	void setInternalPixelsSize( const Sizef& size );

	/**
	 * @brief Sets the active window for this scene.
	 *
	 * @param window Pointer to the UIWindow to set as active.
	 */
	void setActiveWindow( UIWindow* window );

	/**
	 * @brief Manages focus when a window loses focus.
	 *
	 * Restores focus to the most recent visible, enabled window, or to this scene if none remain.
	 *
	 * @param window The window that was focused.
	 */
	void setFocusLastWindow( UIWindow* window );

	/**
	 * @brief Adds a window to the scene's window list.
	 *
	 * @param win Pointer to the UIWindow to add.
	 */
	void windowAdd( UIWindow* win );

	/**
	 * @brief Removes a window from the scene's window list.
	 *
	 * @param win Pointer to the UIWindow to remove.
	 */
	void windowRemove( UIWindow* win );

	/**
	 * @brief Checks if a window exists in the scene's window list.
	 *
	 * @param win Pointer to the UIWindow to check.
	 * @return True if the window is in the list, false otherwise.
	 */
	bool windowExists( UIWindow* win );

	/**
	 * @brief Sets the internal size in dp.
	 *
	 * Called internally when the size needs to be set in dp units.
	 * Updates the dp size and triggers size change notifications.
	 *
	 * @param size The new size in dp.
	 */
	virtual void setInternalSize( const Sizef& size );

	/**
	 * @brief Handles media query changes.
	 *
	 * Called when media features might have changed (like DPI or size).
	 * Updates stylesheet media queries and triggers style re-evaluation if needed.
	 *
	 * @param forceReApplyStyles If true, forces all styles to be re-applied.
	 * @return True if media queries changed and styles were invalidated.
	 */
	bool onMediaChanged( bool forceReApplyStyles = false );

	/**
	 * @brief Called when a child is added or removed.
	 *
	 * Override to handle child count changes. Automatically re-parents
	 * non-root children to the root widget.
	 *
	 * @param child The child node that changed.
	 * @param removed True if removed, false if added.
	 */
	virtual void onChildCountChange( Node* child, const bool& removed );

	/**
	 * @brief Called when the node's size changes.
	 *
	 * Updates the root widget's pixel size and triggers size change events.
	 */
	virtual void onSizeChange();

	/**
	 * @brief Processes @font-face and @glyph-icon rules in a stylesheet.
	 *
	 * Extracts font face definitions and glyph icon definitions from
	 * the stylesheet's at-rules and loads them.
	 *
	 * @param styleSheet The stylesheet to process.
	 * @param baseURI If the resource was loaded from an URI, pass the URI in order to solve
	 * relative paths in CSS
	 * @param document The document that has the stylesheet, or an empty one for the application.
	 */
	void processStyleSheetAtRules( const CSS::StyleSheet& styleSheet, URI baseURI = {},
								   const URI& document = {} );

	/**
	 * @brief Loads font faces from @font-face rules.
	 *
	 * Parses font face styles and loads the fonts from various sources
	 * (files, URLs, VFS).
	 *
	 * @param styles Vector of stylesheet styles from @font-face rules.
	 * @param baseURI If the resource was loaded from an URI, pass the URI in order to solve
	 * relative paths in CSS
	 */
	void loadFontFaces( const CSS::StyleSheetStyleVector& styles, URI baseURI = {},
						const URI& document = {} );

	void registerFontFaceAlias( std::string_view family, Uint32 fontStyle, FontWeight weight,
								Font* font );

	Font* getFontFaceAlias( std::string_view family, Uint32 fontStyle,
							FontWeight weight = FontWeight::Normal ) const;

	/**
	 * @brief Loads CSS files from URI
	 *
	 * Parses CSS and loads the CSS from various sources
	 * (files, URLs, VFS).
	 *
	 * @param uri URI to load
	 * @param defer Defer some specific time the CSS load (0 to just load it asynchronously)
	 * @param sourceOrder Document order reserved when the stylesheet link was encountered.
	 * @param document The document that has the link.
	 */
	void loadCSS( URI uri, std::optional<Time> defer, CSS::StyleSheet::SourceOrder sourceOrder,
				  const URI& document );

	/** Whether the scene can request a resource for a document in it. */
	bool canRequestFor( const URI& uri, const URI& document ) const {
		return canRequestResource( uri ) && canRequestResource( uri, document );
	}

	void combineRemoteStyleSheet( const std::string& css, Uint32 marker, URI baseURI,
								  CSS::StyleSheet::SourceOrder sourceOrder, const URI& document,
								  UnorderedMap<std::string, std::string> imports = {} );

	/** Requests the imported style sheets that the parser of css couldn't load by itself, and
	 * combines css when it has them all. Returns false when it isn't missing any. */
	bool deferStyleSheetImports( const CSS::StyleSheetParser& parser, const std::string& css,
								 Uint32 marker, URI baseURI,
								 std::optional<CSS::StyleSheet::SourceOrder> sourceOrder,
								 const URI& document );

	void addDocumentHeaders( WebResourceRequest& request ) const;

	void finishRemoteStyleSheetLoad();

	/**
	 * @brief Loads glyph icons from @glyph-icon rules.
	 *
	 * Parses glyph icon definitions and registers them with the icon theme manager.
	 *
	 * @param styles Vector of stylesheet styles from @glyph-icon rules.
	 */
	void loadGlyphIcon( const CSS::StyleSheetStyleVector& styles );

	/**
	 * @brief Handles key down events.
	 *
	 * Checks key bindings and executes associated commands. Override for
	 * custom keyboard handling.
	 *
	 * @param event The key event.
	 * @return 0 if the event was handled by a binding, otherwise base class return.
	 */
	virtual Uint32 onKeyDown( const KeyEvent& event );

	/**
	 * @brief Called when a node is deleted.
	 *
	 * Cleans up dirty state tracking for the deleted node if it's a widget.
	 *
	 * @param node The node that was deleted.
	 */
	void onWidgetDelete( Node* node );

	/** Removes this scene's queued widget work without invalidating accessibility identities.
	 * Used on deletion and before a widget changes its owning UI scene. */
	void removeWidgetFromDirtyQueues( UIWidget* widget );

	static bool hasDirtyWidgetAncestor( const UIWidget* widget,
										const UnorderedSet<UIWidget*>& dirty );

	void onWidgetAccessibilitySourceDelete( UIWidget* widget );

	/** The manager this scene's widgets report to, or nullptr when none exists yet. Never creates
	 * one: lifecycle bookkeeping (destruction, scene and host changes) must not initialize
	 * accessibility. */
	AccessibilityManager* getExistingAccessibilityManager() const {
		// Match the mutable accessor: a closing scene's widgets must not reach any manager.
		if ( mNodeFlags & NODE_FLAG_CLOSE )
			return nullptr;
		return mHostUISceneNode ? mHostUISceneNode->getExistingAccessibilityManager()
								: mAccessibilityManager.get();
	}

	/** Sets this root scene's client-active state and keeps the process-wide count that widget
	 * notifications test inline in sync with it. */
	void setAccessibilityClientActive( bool active );

	/**
	 * @brief Recursively resets tooltips for a node and its children.
	 *
	 * Used when debug mode is turned off to hide all tooltips.
	 *
	 * @param node The node to reset tooltips for.
	 */
	void resetTooltips( Node* node );

	void onTooltipOpened( UITooltip* tooltip );

	void onTooltipClosed( UITooltip* tooltip );

	/** Hides the tooltips of widgets that are no longer in view: hidden, in a hidden parent such as
	 * the content of another tab, or removed from the scene. */
	void hideOrphanTooltips();

	/**
	 * @brief Applies a borrowed theme to the widgets below a node.
	 *
	 * Each affected widget stores a non-owning pointer. This function does not retain @p theme; an
	 * owner such as this scene's UIThemeManager must keep it alive for the complete period in which
	 * the subtree uses it.
	 *
	 * @param theme Borrowed theme to apply. May be null to clear explicit widget themes.
	 * @param to The root node of the subtree to theme.
	 */
	void setTheme( UITheme* theme, Node* to );

	/** @return The document / scene URI used to resolve paths from a complete URI (with
	 * path+query+fragment+etc) */
	URI getURIFromURL( const URI& url ) const;

	void updateStyleSheet( bool forceReloadStyle = true );

	void updateRootHitTestTraversalBounds();
};

}} // namespace EE::UI

#endif
