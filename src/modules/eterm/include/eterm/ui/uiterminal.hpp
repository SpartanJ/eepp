#ifndef ETERM_UI_UITERMINAL_HPP
#define ETERM_UI_UITERMINAL_HPP

#include <eterm/config.hpp>

#include <eepp/scene/mainthreadlifetime.hpp>
#include <eepp/ui/keyboardshortcut.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uitouchdraggablewidget.hpp>
#include <eterm/terminal/terminaldisplay.hpp>
#include <vector>

using namespace EE::Scene;
using namespace EE::UI;
using namespace eterm::Terminal;

namespace eterm { namespace UI {

class UITerminalFind;

class EE_ETERM_API UITerminal : public UITouchDraggableWidget {
  public:
	static UITerminal* New( Font* font, const Float& fontSize, const Sizef& pixelsSize,
							const std::string& program = "",
							const std::vector<std::string>& args = {},
							const std::unordered_map<std::string, std::string>& env = {},
							const std::string& workingDir = "", const size_t& historySize = 10000,
							IProcessFactory* processFactory = nullptr, bool useFrameBuffer = false,
							bool keepAlive = true );

	typedef std::function<void()> TerminalCommand;

	/** Opens a link in the host application. Returns false to leave it to the default one. */
	typedef std::function<bool( const TerminalDisplay::Link& )> LinkOpener;

	static UITerminal* New( const std::shared_ptr<TerminalDisplay>& terminalDisplay );

	virtual ~UITerminal();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual void draw();

	const std::shared_ptr<TerminalDisplay>& getTerm() const;

	virtual void scheduledUpdate( const Time& time );

	const std::string& getTitle() const;

	void setTitle( const std::string& title );

	KeyBindings& getKeyBindings();

	virtual KeyBindings* getOwnKeyBindings();

	Float getFontSize() const;

	void setFontSize( Float fontSize );

	Font* getFont() const;

	void setFont( Font* font );

	/** Synchronizes terminal rendering policy from the service that owns its font. */
	void syncFontRenderingConfig();

	void setKeyBindings( const KeyBindings& keyBindings );

	void addKeyBindingString( const std::string& shortcut, const std::string& command );

	void addKeyBinding( const KeyBindings::Shortcut& shortcut, const std::string& command );

	void replaceKeyBindingString( const std::string& shortcut, const std::string& command );

	void replaceKeyBinding( const KeyBindings::Shortcut& shortcut, const std::string& command );

	void addKeyBindsString( const std::map<std::string, std::string>& binds );

	void addKeyBinds( const KeyBindings::ShortcutMap& binds );

	bool execute( const std::string& command );

	void setCommands( const std::map<std::string, TerminalCommand>& cmds );

	void setCommand( const std::string& command, const TerminalCommand& func );

	bool hasCommand( const std::string& command );

	/** Offers every link the user opens to @p opener first. */
	void setLinkOpener( LinkOpener opener );

	std::vector<std::string> getCommandList() const;

	static KeyBindings::ShortcutMap getDefaultKeybindings();

	static std::string getExclusiveModeToggleCommandName() {
		return "terminal-toggle-exclusive-mode";
	}

	bool getExclusiveMode() const;

	/** Exclusive mode disables the global keybindings except for the enable/disable exclusive mode.
	 *  This allows the user to use all the keybindings in the terminal. */
	void setExclusiveMode( bool exclusiveMode );

	bool isUsingCustomTitle() const;

	void setVerticalScrollMode( const ScrollBarMode& Mode );

	const ScrollBarMode& getVerticalScrollMode() const;

	UIScrollBar* getVerticalScrollBar() const;

	const ScrollViewType& getScrollViewType() const;

	void setScrollViewType( const ScrollViewType& viewType );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	void executeFile( const std::string& cmd );

	void executeBinary( const std::string& binaryPath, const std::string& args = "" );

	const TerminalColorScheme& getColorScheme() const;

	void setColorScheme( const TerminalColorScheme& colorScheme );

	void restart();

  protected:
	std::string mTitle;
	TerminalDisplay::Link mContextLink; // What the context menu opens; no URI without a link.
	LinkOpener mLinkOpener;
	MainThreadLifetime<UITerminal> mLifetime;
	std::string mPressedHyperlink;
	bool mIsCustomTitle{ false };
	bool mForwardedLeftButton{ false };
	bool mHyperlinkHandCursor{ false };
	bool mExclusiveMode{ false };
	bool mCreateDefaultContextMenuOptions{ true };
	KeyBindings mKeyBindings;
	std::map<std::string, TerminalCommand> mCommands;
	UIPopUpMenu* mCurrentMenu{ nullptr };
	EventConnection mMenuCloseConnection;
	size_t mMenuIconSize{ 12 }; // dp, matching the application-added context-menu icons.
	ScrollViewType mViewType{ ScrollViewType::Overlay };
	ScrollBarMode mVScrollMode{ ScrollBarMode::Auto };
	UIScrollBar* mVScroll{ nullptr };
	int mScrollOffset{ 0 };
	bool mScrollByBar{ false };
	bool mPendingContentSizeChange{ false };
	Uint64 mPendingScrollCommand{ 0 };
	Clock mMouseClock;
	std::shared_ptr<TerminalDisplay> mTerm;
	Float mTerminalDensity;
	Uint32 mTerminalEventCallbackId{ 0 };
	UITerminalFind* mFindBar{ nullptr };

	UITerminal( const std::shared_ptr<TerminalDisplay>& terminalDisplay );

	virtual Uint32 onTextInput( const TextInputEvent& event );

	virtual Uint32 onTextEditing( const TextEditingEvent& event );

	virtual Uint32 onKeyDown( const KeyEvent& event );

	virtual Uint32 onKeyUp( const KeyEvent& event );

	virtual Uint32 onMouseMove( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseLeave( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseDown( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseDoubleClick( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseUp( const Vector2i& position, const Uint32& flags );

	bool isHyperlinkModifierPressed() const;

	void updateHyperlinkHover( const Vector2i& position );

	void openLink( const TerminalDisplay::Link& link );

	virtual Uint32 onMouseWheel( const Vector2f& offset, bool flipped );

	virtual void onPositionChange();

	virtual void onSizeChange();

	virtual void onBeforePixelDensityReflow( UIDensityReflow& reflow );

	virtual void onAlphaChange();

	virtual void onPaddingChange();

	void updateTerminalLayout();

	virtual bool isFocusAlwaysVisible() const;

	virtual Uint32 onFocus( NodeFocusReason reason );

	virtual Uint32 onFocusLoss();
	virtual Uint32 onMessage( const NodeMessage* msg );

	virtual void updateScroll();
	void syncScrollOffset();

	virtual void onContentSizeChange();

	virtual int getContentSize() const;

	UIMenuItem* menuAdd( UIPopUpMenu* menu, const String& translateString, const std::string& icon,
						 const std::string& cmd );

	virtual bool onCreateContextMenu( const Vector2i& position, const Uint32& flags );

	DrawablePtr findIcon( const std::string& name );

	void createDefaultContextMenuOptions( UIPopUpMenu* menu );

	int getScrollableArea() const;

	int getVisibleArea() const;

	virtual void updateScrollPosition();

	virtual void onScrollChange();

	virtual bool supportsScrollController() const;

	virtual Vector2f getScrollControllerPosition() const;

	virtual Vector2f getScrollControllerMaxPosition() const;

	virtual void setScrollControllerPosition( const Vector2f& position );

	void registerNewTerminal();
};

}} // namespace eterm::UI

#endif
