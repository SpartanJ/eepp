#ifndef EE_UICUIWINDOW_HPP
#define EE_UICUIWINDOW_HPP

#include <eepp/thirdparty/nlohmann/json_fwd.hpp>
#include <eepp/ui/keyboardshortcut.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/window.hpp>

namespace EE { namespace Graphics {
class FrameBuffer;
}} // namespace EE::Graphics

namespace EE { namespace UI {

class UIApplication;
class UITextView;
class UISceneNode;

enum UIWindowFlags {
	UI_WIN_NO_DECORATION = ( 1 << 0 ),
	UI_WIN_CLOSE_BUTTON = ( 1 << 1 ),
	UI_WIN_MINIMIZE_BUTTON = ( 1 << 2 ),
	UI_WIN_MAXIMIZE_BUTTON = ( 1 << 3 ),
	UI_WIN_USE_DEFAULT_BUTTONS_ACTIONS = ( 1 << 4 ),
	UI_WIN_RESIZEABLE = ( 1 << 5 ),
	UI_WIN_DRAGGABLE_CONTAINER = ( 1 << 6 ),
	UI_WIN_SHARE_ALPHA_WITH_CHILDREN = ( 1 << 7 ),
	UI_WIN_MODAL = ( 1 << 8 ),
	UI_WIN_SHADOW = ( 1 << 9 ),
	UI_WIN_FRAME_BUFFER = ( 1 << 10 ),
	UI_WIN_COLOR_BUFFER = ( 1 << 11 ),
	UI_WIN_EPHEMERAL = ( 1 << 12 ), // Windows is closed when focus is lost
};

static const Uint32 UI_WIN_DEFAULT_FLAGS = UI_WIN_CLOSE_BUTTON |
										   UI_WIN_USE_DEFAULT_BUTTONS_ACTIONS | UI_WIN_RESIZEABLE |
										   UI_WIN_SHARE_ALPHA_WITH_CHILDREN;

class EE_API UIWindow : public UIWidget {
  public:
	/** The side of the title bar that holds the buttons, in the direction of the interface. The
	 * close button is always the outermost: Start orders them close, minimize, maximize, and End
	 * minimize, maximize, close. */
	enum class ButtonsPosition { Start, End };

	class StyleConfig {
	  public:
		StyleConfig() {}

		StyleConfig( Uint32 winFlags ) : WinFlags( winFlags ) {}

		Uint32 WinFlags = UI_WIN_DEFAULT_FLAGS;
		Sizei TitlebarSize;
		Sizei BorderSize;
		Sizef MinWindowSize;
		Vector2i ButtonsOffset;
		Uint32 ButtonsSeparation = 4;
		Int32 MinCornerDistance = 24;
		Uint8 BaseAlpha = 255;
		bool TitlebarAutoSize = true;
		bool BorderAutoSize = true;
		UIWindow::ButtonsPosition ButtonsPosition = UIWindow::ButtonsPosition::End;
	};

	enum WindowBaseContainerType {
		SIMPLE_LAYOUT,
		VERTICAL_LINEAR_LAYOUT,
		HORIZONTAL_LINEAR_LAYOUT,
		RELATIVE_LAYOUT
	};

	/** Selects how a native host created by NewInApplicationWindow() is initially positioned. */
	enum class ApplicationWindowPosition {
		/** Leaves placement entirely to the desktop window manager. */
		WindowManager,
		/** Centers the host over the primary application window and clamps it to usable bounds. */
		CenteredOnPrimary
	};

	static UIWindow* NewOpt( WindowBaseContainerType type,
							 const StyleConfig& windowStyleConfig = StyleConfig() );

	static UIWindow* New();

	static UIWindow* NewVBox();

	static UIWindow* NewHBox();

	static UIWindow* NewRelLay();

	/** Creates a UIWindow in a native application window. On Emscripten and in terminal runtime
	 * this transparently falls back to a regular in-application UIWindow. Native placement is left
	 * to the window manager unless CenteredOnPrimary is explicitly requested. */
	static UIWindow* NewInApplicationWindow(
		UIApplication& application, const EE::Window::WindowSettings& windowSettings,
		WindowBaseContainerType type = SIMPLE_LAYOUT,
		const StyleConfig& windowStyleConfig = StyleConfig(),
		const EE::Window::ContextSettings& contextSettings =
			EE::Window::ContextSettings::desktop2D( false ),
		bool modal = false,
		ApplicationWindowPosition position = ApplicationWindowPosition::WindowManager );

	virtual ~UIWindow();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	/** Sets the size of the content, inside the decoration, in dp, as setWidth() and setHeight()
	 * take theirs. setPixelsSize(), setPixelsWidth() and setPixelsHeight() take the window's
	 * whole size, decoration included, as setSizeWithDecoration() does in dp. */
	virtual UINode* setSize( const Sizef& size );

	UINode* setSize( const Float& Width, const Float& Height );

	UIWindow* setSizeWithDecoration( const Float& Width, const Float& Height );

	UIWindow* setSizeWithDecoration( const Sizef& size );

	const Sizef& getSize() const;

	virtual void setTheme( UITheme* Theme );

	virtual Uint32 onMessage( const NodeMessage* Msg );

	UIWidget* getContainer() const;

	UINode* getButtonClose() const;

	UINode* getButtonMaximize() const;

	UINode* getButtonMinimize() const;

	virtual bool show();

	virtual bool hide( bool immediate = false /* ignores animations */ );

	UIWindow* showWhenReady();

	virtual void scheduledUpdate( const Time& time );

	virtual void closeWindow();

	virtual void close();

	void setWindowOpacity( const Uint8& alpha );

	const Uint8& getBaseAlpha() const;

	UIWindow* setTitle( const String& Text );

	String getTitle() const;

	UITextView* getTitleTextBox() const;

	bool isModal();

	UIWidget* getModalWidget() const;

	void maximize();

	bool isMaximizable();

	bool isResizeable();

	Uint32 getWinFlags() const;

	UIWindow* setWindowFlags( const Uint32& winFlags );

	const StyleConfig& getStyleConfig() const;

	UIWindow* setStyleConfig( const StyleConfig& styleConfig );

	UIWindow* setMinWindowSize( Sizef size );

	UIWindow* setMinWindowSize( const Float& width, const Float& height );

	const Sizef& getMinWindowSize();

	bool ownsFrameBuffer();

	virtual void loadFromXmlNode( const pugi::xml_node& node );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual void nodeDraw();

	void invalidate( Node* invalidator );

	bool invalidated();

	FrameBuffer* getFrameBuffer() const;

	virtual bool isDrawInvalidator() const;

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	std::string getWindowFlagsString() const;

	Sizef getMinWindowSizeWithDecoration();

	Sizef getSizeWithoutDecoration();

	Sizef getMinWindowTitleSizeRequired();

	typedef std::function<void()> KeyBindingCommand;

	KeyBindings& getKeyBindings();

	virtual KeyBindings* getOwnKeyBindings();

	void setKeyBindings( const KeyBindings& keyBindings );

	void addKeyBindingString( const std::string& shortcut, const std::string& command );

	void addKeyBinding( const KeyBindings::Shortcut& shortcut, const std::string& command );

	void replaceKeyBindingString( const std::string& shortcut, const std::string& command );

	void replaceKeyBinding( const KeyBindings::Shortcut& shortcut, const std::string& command );

	void addKeyBindsString( const std::map<std::string, std::string>& binds );

	void addKeyBinds( const KeyBindings::ShortcutMap& binds );

	void setKeyBindingCommand( const std::string& command, KeyBindingCommand func );

	void removeKeyBindingCommand( const std::string& command );

	void executeKeyBindingCommand( const std::string& command );

	void setStealFocusOnShow( bool steal );

	bool stealsFocusOnShow() const;

	void setCheckEphemeralCloseFn( std::function<bool( Node* focusNode )> fn );

	virtual nlohmann::json serialize() const;

	virtual void unserialize( const nlohmann::json& json );

  protected:
	virtual void onPixelDensityChange( Float oldDensity, Float newDensity );

	/** Shared native-host factory used by UIWindow subclasses. On Emscripten and in terminal
	 * runtime it creates a regular in-scene window instead. */
	static UIWindow* createInApplicationWindow( UIApplication& application,
												const EE::Window::WindowSettings& windowSettings,
												const std::function<UIWindow*()>& windowFactory,
												const EE::Window::ContextSettings& contextSettings,
												bool modal, ApplicationWindowPosition position );
	enum UI_RESIZE_TYPE {
		RESIZE_NONE,
		RESIZE_LEFT,
		RESIZE_RIGHT,
		RESIZE_TOP,
		RESIZE_BOTTOM,
		RESIZE_LEFTBOTTOM,
		RESIZE_RIGHTBOTTOM,
		RESIZE_TOPLEFT,
		RESIZE_TOPRIGHT
	};

	Graphics::FrameBufferUniquePtr mFrameBuffer;
	StyleConfig mStyleConfig;
	UIWidget* mWindowDecoration;
	UIWidget* mBorderLeft;
	UIWidget* mBorderRight;
	UIWidget* mBorderBottom;
	UIWidget* mContainer;

	UIWidget* mButtonClose;
	UIWidget* mButtonMinimize;
	UIWidget* mButtonMaximize;
	UITextView* mTitle;

	UIWidget* mModalNode;

	Vector2f mNonMaxPos;
	Sizef mNonMaxSize;
	UI_RESIZE_TYPE mResizeType;
	Vector2f mResizePos;

	Color mShadowColor{ 0, 0, 0, 25 };
	CSS::StyleSheetLength mShadowSize{ "16dp" };
	Vector2f mShadowOffset{ 0, PixelDensity::dpToPx( 16.f ) };

	UIWidget* mBorderTop{ nullptr };
	bool mCompactTitlebar{ false };
	bool mFrameBufferBound{ false };
	bool mWindowReady{ false };
	bool mShowWhenReady{ false };
	bool mStealFocusOnShow{ true };
	bool mClosing{ false };
	bool mLoadedFromXML{ false };

	KeyBindings mKeyBindings;
	std::map<std::string, KeyBindingCommand> mKeyBindingCommands;
	std::function<bool( Node* focusNode )> mCheckEphemeralCloseFn;
	std::function<void()> mApplicationWindowCloseCallback;

	explicit UIWindow( WindowBaseContainerType type, const StyleConfig& windowStyleConfig );

	explicit UIWindow( WindowBaseContainerType type = SIMPLE_LAYOUT );

	virtual void onSizeChange();

	virtual void onAlphaChange();

	virtual void onChildCountChange( Node* child, const bool& removed );

	virtual void onPositionChange();

	virtual Uint32 onKeyDown( const KeyEvent& Event );

	virtual void matrixSet();

	virtual void matrixUnset();

	virtual Uint32 onFocusLoss();

	void fixChildrenSize();

	virtual void onDirectionChanged();

	void doResize( const NodeMessage* Msg );

	void decideResizeType( Node* node );

	void tryResize( const UI_RESIZE_TYPE& getType );

	void endResize();

	void updateResize();

	/** Resizes the window in pixels, to no less than its minimum. A resize by the user, as a drag,
	 * keeps in pixels the axes it changes; a correction, with keepUnits, keeps each axis's unit. */
	void internalSize( Sizef size, bool keepUnits = false );

	void internalSize( const Float& w, const Float& h );

	void calcMinWinSize();

	/** Places the buttons of a title bar that is not compact at the side that the style chooses. */
	void layoutButtons( const Vector2f& buttonsOffset );

	/** Gives the title the space that the buttons leave. */
	void fixTitleSize();

	Uint32 onMouseDoubleClick( const Vector2i& position, const Uint32& flags );

	void createModalNode();

	void resizeCursor();

	void applyMinWinSize();

	void updateWinFlags();

	void createFrameBuffer();

	void drawFrameBuffer();

	void drawHighlightInvalidation();

	void drawBackground();

	Node* overFind( const Vector2f& point );

	virtual void drawShadow();

	Float getTitlebarLayoutHeight() const;
	void updateTopBorder();
	void layoutCompactTitlebar( Float height, const Vector2f& buttonsOffset );

	virtual void onPaddingChange();

	virtual void preDraw();

	virtual void postDraw();

	Sizei getFrameBufferSize();

	virtual void onWindowReady();

	void onContainerPositionChange( const Event* Event );

	void setupModal();

	void forcedApplyStyle();

	void sendWindowToFront();

	void checkEphemeralClose();
};

}} // namespace EE::UI

#endif
