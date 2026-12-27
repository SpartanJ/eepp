#ifndef EE_EVENTDISPATCHER_HPP
#define EE_EVENTDISPATCHER_HPP

#include <eepp/config.hpp>
#include <eepp/core/string.hpp>
#include <eepp/math/vector2.hpp>
#include <eepp/scene/nodefocusreason.hpp>
#include <eepp/system/time.hpp>
#include <eepp/window/keycodes.hpp>
#include <functional>
#include <map>
#include <optional>
#include <vector>

using namespace EE::System;
using namespace EE::Math;

namespace EE { namespace Window {
class Input;
class InputEvent;
class Window;
}} // namespace EE::Window
using namespace EE::Window;

namespace EE { namespace Scene {

class Node;
class SceneNode;

class EE_API EventDispatcher {
  public:
	typedef std::function<void( const Uint32& cbId, Node* focus, Node* focusLoss )> FocusCallback;

	static EventDispatcher* New( SceneNode* sceneNode );

	EventDispatcher( SceneNode* sceneNode );

	virtual ~EventDispatcher();

	virtual void update( const Time& elapsed );

	Input* getInput() const;

	Node* getFocusNode() const;

	void setFocusNode( Node* node, NodeFocusReason reason = NodeFocusReason::Unknown );

	Node* getMouseOverNode() const;

	void setMouseOverNode( Node* node );

	Node* getMouseDownNode() const;

	void resetMouseDownNode();

	Node* getLossFocusNode() const;

	void sendMsg( Node* node, const Uint32& Msg, const Uint32& Flags = 0 );

	void sendTextInput( const Uint32& textChar, const Uint32& timestamp );

	void sendTextEditing( const String& text, const Int32& start, const Int32& length );

	void sendKeyUp( const Keycode& keyCode, const Scancode& scancode, const Uint32& chr,
					const Uint32& mod );

	void sendKeyDown( const Keycode& keyCode, const Scancode& scancode, const Uint32& chr,
					  const Uint32& mod, bool repeat = false );

	void sendMouseClick( Node* toNode, const Vector2i& pos, const Uint32 flags );

	void sendMouseUp( Node* toNode, const Vector2i& pos, const Uint32 flags );

	void sendMouseDown( Node* toNode, const Vector2i& pos, const Uint32 flags );

	void sendMouseWheel( const Vector2f& offset, bool flipped );

	const Uint32& getPressTrigger() const;

	const Uint32& getLastPressTrigger() const;

	const Uint32& getClickTrigger() const;

	const Uint32& getDoubleClickTrigger() const;

	const Uint32& getReleaseTrigger() const;

	bool justPressTriggered( Uint32 flag );

	void setNodeDragging( Node* dragging );

	bool isNodeDragging() const;

	bool wasNodeDragging() const;

	bool isOrWasNodeDragging() const;

	Vector2i getMousePos();

	Vector2f getMousePosf();

	Vector2i getMouseDownPos();

	Vector2f getLastMousePos();

	SceneNode* getSceneNode() const;

	const Time& getLastFrameTime() const;

	Node* getNodeDragging() const;

	Node* getNodeWasDragging() const;

	bool getDisableMousePress() const;

	void setDisableMousePress( bool disableMousePress );

	Uint32 addFocusEventCallback( const FocusCallback& cb );

	bool removeFocusEventCallback( const Uint32& cbId );

	Node* getLastFocusNode() const;

	void setLastFocusNode( Node* lastFocusNode );

	bool isFirstPress() const;

	/** @return True if the last key or mouse button pressed was a key. */
	bool wasKeyboardUsedLast() const { return mKeyboardUsedLast; }

	bool justFinishDragging() const { return mJustFinishDragging; }

  protected:
	virtual void onMouseOverNodeChange( Node* node );

	EE::Window::Window* mWindow;
	Input* mInput;
	SceneNode* mSceneNode;
	Node* mFocusNode;
	Node* mLastFocusNode;
	Node* mOverNode;
	Node* mDownNode;
	Node* mLossFocusNode;
	Vector2f mMousePos;
	Vector2i mMousePosi;
	Vector2f mLastMousePos;
	Vector2i mMouseDownPos;
	Vector2i mClickPos;
	Int32 mCbId;
	Uint32 mIMECbId;
	bool mFirstPress{ false };
	bool mJustPressed{ false };
	bool mDisableMousePress{ false };
	/** Where the pointer was when it left the window. Empty while it is inside. */
	std::optional<Vector2i> mMouseLeavePos;
	bool mJustDisabledMousePress{ false };
	bool mJustFinishDragging{ false };
	bool mKeyboardUsedLast{ false };
	Node* mNodeWasDragging;
	Node* mNodeDragging;
	Time mElapsed;
	Uint32 mCurFocusId{ 0 };
	std::map<Uint32, FocusCallback> mFocusCbs;
	struct PendingMouseWheelEvent {
		Vector2f offset;
		bool flipped;
	};
	std::vector<PendingMouseWheelEvent> mPendingMouseWheelEvents;

	virtual void inputCallback( InputEvent* event );
};

}} // namespace EE::Scene

#endif
