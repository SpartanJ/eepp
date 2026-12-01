#ifndef EE_UI_UILAYOUTCOMMANDEXECUTER_HPP
#define EE_UI_UILAYOUTCOMMANDEXECUTER_HPP

#include <eepp/ui/uiflowlayout.hpp>
#include <eepp/ui/uigridlayout.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uirelativelayout.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/ui/uisplitter.hpp>
#include <eepp/ui/widgetcommandexecuter.hpp>
#include <utility>

namespace EE { namespace UI {

namespace Private {

template <typename Layout>
class LayoutCommandExecuter : public Layout, public WidgetCommandExecuter {
  protected:
	// MSVC can instantiate a derived move constructor during DLL export. Keep it
	// from selecting the forwarding constructor for this non-movable base.
	LayoutCommandExecuter( const LayoutCommandExecuter& ) = delete;

	LayoutCommandExecuter( LayoutCommandExecuter&& ) = delete;

	template <typename... Args>
	explicit LayoutCommandExecuter( Args&&... args ) :
		Layout( std::forward<Args>( args )... ), WidgetCommandExecuter( this->getInput() ) {}

	Uint32 onKeyDown( const KeyEvent& event ) override {
		if ( const Uint32 handled = WidgetCommandExecuter::onKeyDown( event ) )
			return handled;
		return Layout::onKeyDown( event );
	}
};

} // namespace Private

/** A relative layout with shortcuts scoped to the layout and its descendants. XML tag: rellayce. */
class EE_API UIRelativeLayoutCommandExecuter
	: public Private::LayoutCommandExecuter<UIRelativeLayout> {
  public:
	static UIRelativeLayoutCommandExecuter* New();

	UIRelativeLayoutCommandExecuter();
};

/** A horizontal linear layout with scoped shortcuts. XML tag: hboxce. */
class EE_API UIHLinearLayoutCommandExecuter
	: public Private::LayoutCommandExecuter<UILinearLayout> {
  public:
	static UIHLinearLayoutCommandExecuter* New();

	UIHLinearLayoutCommandExecuter();
};

/** A vertical linear layout with scoped shortcuts. XML tag: vboxce. */
class EE_API UIVLinearLayoutCommandExecuter
	: public Private::LayoutCommandExecuter<UILinearLayout> {
  public:
	static UIVLinearLayoutCommandExecuter* New();

	UIVLinearLayoutCommandExecuter();
};

/** A scroll view with scoped shortcuts. XML tag: scrollviewce. */
class EE_API UIScrollViewCommandExecuter : public Private::LayoutCommandExecuter<UIScrollView> {
  public:
	static UIScrollViewCommandExecuter* New();
};

/** A flow layout with scoped shortcuts. XML tag: flowlayoutce. */
class EE_API UIFlowLayoutCommandExecuter : public Private::LayoutCommandExecuter<UIFlowLayout> {
  public:
	static UIFlowLayoutCommandExecuter* New();
};

/** A grid layout with scoped shortcuts. XML tag: gridlayoutce. */
class EE_API UIGridLayoutCommandExecuter : public Private::LayoutCommandExecuter<UIGridLayout> {
  public:
	static UIGridLayoutCommandExecuter* New();
};

/** A splitter with scoped shortcuts. XML tag: splitterce. */
class EE_API UISplitterCommandExecuter : public Private::LayoutCommandExecuter<UISplitter> {
  public:
	static UISplitterCommandExecuter* New();
};

}} // namespace EE::UI

#endif // EE_UI_UILAYOUTCOMMANDEXECUTER_HPP
