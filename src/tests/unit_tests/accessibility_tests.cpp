#include "utest.h"

#include "../../eepp/ui/accessibility/accessibilitybackend.hpp"

#include <eepp/core/small_vector.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/system/time.hpp>
#include <eepp/ui/accessibility/accessibilitymanager.hpp>
#include <eepp/ui/accessibility/accessibilitywidgetresolver.hpp>
#include <eepp/ui/models/itemlistmodel.hpp>
#include <eepp/ui/models/persistentmodelindex.hpp>
#include <eepp/ui/models/stringmapmodel.hpp>
#include <eepp/ui/models/widgettreemodel.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uicombobox.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uilistview.hpp>
#include <eepp/ui/uimenu.hpp>
#include <eepp/ui/uimenuitem.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiprogressbar.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/ui/uiselectbutton.hpp>
#include <eepp/ui/uislider.hpp>
#include <eepp/ui/uispinbox.hpp>
#include <eepp/ui/uitab.hpp>
#include <eepp/ui/uitableview.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uitextedit.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uitreeview.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <thread>

using namespace EE;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

UIApplication::Settings accessibilityTestSettings() {
	UIApplication::Settings settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
	settings.accessibilityPolicy = AccessibilityPolicy::Disabled;
	return settings;
}

WindowSettings accessibilityTestWindow() {
	return WindowSettings( 320, 240, "Accessibility Regression Test", WindowStyle::Default,
						   WindowBackend::Default, 32, {}, 1, false, true );
}

// A protected-member pointer accesses the real Window without casting it to a test subclass.
// Keep clipboard substitution private to these tests; no system clipboard data is read or changed.
class WindowClipboardAccess : public EE::Window::Window {
  public:
	static Clipboard*& slot( EE::Window::Window* window ) {
		return window->*&WindowClipboardAccess::mClipboard;
	}
};

class InspectorTestClipboard : public Clipboard {
  public:
	explicit InspectorTestClipboard( EE::Window::Window* window ) :
		Clipboard( window ), mPrevious( WindowClipboardAccess::slot( window ) ) {
		WindowClipboardAccess::slot( window ) = this;
	}

	~InspectorTestClipboard() override { WindowClipboardAccess::slot( mWindow ) = mPrevious; }

	InspectorTestClipboard( const InspectorTestClipboard& ) = delete;

	InspectorTestClipboard& operator=( const InspectorTestClipboard& ) = delete;

	std::string getText() override { return text; }

	String getWideText() override { return String::fromUtf8( text ); }

	void setText( const std::string& value ) override {
		text = value;
		++writes;
	}

	std::string text;
	size_t writes{};

  protected:
	void init() override {}

  private:
	Clipboard* mPrevious;
};

Models::ModelIndex inspectorPropertyIndex( UITableView* table, const char* name ) {
	auto* model = table->getModel();
	for ( size_t row = 0; row < model->rowCount(); ++row ) {
		if ( model->data( model->index( row, 0 ), ModelRole::Display ).asStdStringView() == name )
			return model->index( row, 1 );
	}
	return {};
}

std::string inspectorProperty( UITableView* table, const char* name ) {
	const auto index = inspectorPropertyIndex( table, name );
	return index.isValid() ? table->getModel()->data( index, ModelRole::Display ).toString()
						   : std::string();
}

class AccessibilityRowsModel : public Model {
  public:
	explicit AccessibilityRowsModel( size_t rows = 4 ) {
		for ( size_t index = 0; index < rows; ++index )
			mRows.emplace_back( static_cast<int>( index + 1 ) * 10 );
	}

	size_t rowCount( const ModelIndex& = {} ) const override { return mRows.size(); }

	size_t columnCount( const ModelIndex& = {} ) const override { return 1; }

	Variant data( const ModelIndex& index, ModelRole = ModelRole::Display ) const override {
		++mDataCalls;
		return mRows[index.row()];
	}

	size_t dataCalls() const { return mDataCalls; }

	void resetDataCalls() const { mDataCalls = 0; }

	size_t persistentCount() const { return mPersistentHandles.size(); }

	void insertAt( int row, int value ) {
		beginInsertRows( {}, row, row );
		mRows.insert( mRows.begin() + row, value );
		endInsertRows();
		invalidate( Model::DontInvalidateIndexes );
	}

	void removeAt( int row ) {
		if ( beginDeleteRows( {}, row, row ) ) {
			mRows.erase( mRows.begin() + row );
			endDeleteRows();
			invalidate( Model::DontInvalidateIndexes );
		}
	}

  private:
	std::vector<int> mRows;
	mutable size_t mDataCalls{};
};

class AccessibilityTreeModel : public AccessibilityRowsModel {
  public:
	AccessibilityTreeModel() : AccessibilityRowsModel( 32 ) {}

	size_t rowCount( const ModelIndex& parent = {} ) const override {
		if ( !parent.isValid() )
			return AccessibilityRowsModel::rowCount();
		return parent.internalData() == nullptr && parent.row() == 0 ? 1 : 0;
	}

	ModelIndex index( int row, int column = 0, const ModelIndex& parent = {} ) const override {
		return createIndex( row, column, parent.isValid() ? this : nullptr );
	}

	ModelIndex parentIndex( const ModelIndex& index ) const override {
		return index.internalData() != nullptr ? this->index( 0 ) : ModelIndex{};
	}
};

} // namespace

UTEST( Accessibility, CompositeFocusProjectsToAnExposedElement ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	group->setParent( scene->getRoot() );
	auto* spin = UISpinBox::New();
	spin->setParent( group );
	spin->getTextInput()->setFocus();
	auto ref = manager->getNodeRef( spin );
	EXPECT_TRUE( manager->getKeyboardFocusedNode() == ref );
	EXPECT_TRUE( static_cast<Uint64>( manager->getNodeInfo( ref ).states ) &
				 static_cast<Uint64>( AccessibilityState::Focused ) );
	auto* button = UIPushButton::New();
	button->setParent( group );
	button->setFocus();
	EXPECT_TRUE( manager->getKeyboardFocusedNode() == manager->getNodeRef( button ) );
}

UTEST( Accessibility, OnlyTheFocusOwnerReportsFocusedState ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	group->setParent( scene->getRoot() );
	auto* spin = UISpinBox::New();
	spin->setParent( group );
	spin->getTextInput()->setFocus();
	auto isFocused = [manager]( AccessibilityNodeRef ref ) {
		return ( static_cast<Uint64>( manager->getNodeInfo( ref ).states ) &
				 static_cast<Uint64>( AccessibilityState::Focused ) ) != 0;
	};
	// Containing the focus is not having it: ancestors must not claim the focused state.
	EXPECT_TRUE( isFocused( manager->getNodeRef( spin ) ) );
	EXPECT_FALSE( isFocused( manager->getNodeRef( group ) ) );
	EXPECT_FALSE( isFocused( manager->getRoot() ) );
}

UTEST( Accessibility, DeletingUnqueriedWidgetEmitsNoEvents ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto root = manager->getRoot();
	auto* seen = UIPushButton::New();
	seen->setParent( app.getUI()->getRoot() );
	// Created before any client was listening, so no Created event announced it.
	auto* unseen = UIPushButton::New();
	unseen->setParent( app.getUI()->getRoot() );
	manager->onNativeClientObserved();
	ASSERT_TRUE( manager->isValid( manager->getNodeRef( seen ) ) );
	manager->clearPendingEvents();
	eeDelete( unseen );
	// No client knows this widget, so its deletion must neither allocate an identity for it nor
	// report a tree change.
	EXPECT_TRUE( manager->getPendingEvents().empty() );
	EXPECT_EQ( manager->getChildCount( root ), 1u );
	// A known sibling is still reported, exactly once.
	eeDelete( seen );
	size_t destroyed = 0;
	for ( const auto& event : manager->getPendingEvents() )
		destroyed += event.type == AccessibilityEvent::Destroyed && event.related.isValid();
	EXPECT_EQ( destroyed, 1u );
}

UTEST( Accessibility, ClosingNestedSceneNotifiesItsHostOnce ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	manager->onNativeClientObserved();
	auto root = manager->getRoot();
	auto* nested = UISceneNode::New( app.getWindow() );
	nested->setParent( scene->getRoot() );
	auto* first = UIPushButton::New();
	first->setParent( nested->getRoot() );
	auto* second = UIPushButton::New();
	second->setParent( nested->getRoot() );
	auto firstRef = manager->getNodeRef( first );
	auto secondRef = manager->getNodeRef( second );
	bool closingSceneHidesManager = false;
	first->addEventListener( Event::OnClose, [&]( const Event* ) {
		const auto* closing = static_cast<const UISceneNode*>( nested );
		closingSceneHidesManager = closing->getAccessibilityManager() == nullptr &&
								   nested->getAccessibilityManager() == nullptr;
	} );
	manager->clearPendingEvents();
	eeDelete( nested );
	EXPECT_TRUE( closingSceneHidesManager );
	// The host learns about the removal once; descendant destructors of the closing scene must
	// not reach its manager again.
	size_t childrenChanged = 0;
	bool firstDestroyed = false;
	bool secondDestroyed = false;
	for ( const auto& event : manager->getPendingEvents() ) {
		if ( event.type == AccessibilityEvent::ChildrenChanged ) {
			EXPECT_TRUE( event.ref == root );
			++childrenChanged;
		} else if ( event.type == AccessibilityEvent::Destroyed ) {
			EXPECT_FALSE( event.related.isValid() );
			firstDestroyed |= event.ref == firstRef;
			secondDestroyed |= event.ref == secondRef;
		}
	}
	EXPECT_EQ( childrenChanged, 1u );
	EXPECT_TRUE( firstDestroyed );
	EXPECT_TRUE( secondDestroyed );
	EXPECT_EQ( manager->getChildCount( root ), 0u );
}

UTEST( Accessibility, CellEditorIsExposedBelowItsVirtualRow ) {
	class EditableRowsModel final : public AccessibilityRowsModel {
	  public:
		bool isEditable( const ModelIndex& ) const override { return true; }
	};
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	manager->onNativeClientObserved();
	auto model = std::make_shared<EditableRowsModel>();
	auto* list = UIListView::New();
	list->setParent( app.getUI()->getRoot() );
	list->setModel( model );
	list->setEditable( true );
	list->onCreateEditingDelegate = []( const ModelIndex& ) -> ModelEditingDelegate* {
		return StringModelEditingDelegate::New();
	};
	auto* cell = UIWidget::New();
	cell->setParent( list );
	auto host = manager->getNodeRef( list );
	auto row = manager->getChild( host, 1 );
	ASSERT_TRUE( manager->isValid( row ) );
	EXPECT_EQ( manager->getChildCount( row ), 0u );

	list->beginEditing( model->index( 1 ), cell );
	ASSERT_NE( list->getEditWidget(), nullptr );
	auto editor = manager->getNodeRef( list->getEditWidget() );
	ASSERT_EQ( manager->getChildCount( row ), 1u );
	EXPECT_TRUE( manager->getChild( row, 0 ) == editor );
	EXPECT_TRUE( manager->getParent( editor ) == row );
	EXPECT_EQ( manager->getIndexInParent( editor ), 0 );
	EXPECT_TRUE( manager->getKeyboardFocusedNode() == editor );
	EXPECT_EQ( manager->getNodeInfo( editor ).role, AccessibilityRole::TextBox );

	manager->clearPendingEvents();
	list->stopEditing();
	EXPECT_FALSE( manager->isValid( editor ) );
	EXPECT_EQ( manager->getChildCount( row ), 0u );
	bool rowChanged = false;
	for ( const auto& event : manager->getPendingEvents() )
		rowChanged |= event.type == AccessibilityEvent::ChildrenChanged && event.ref == row;
	EXPECT_TRUE( rowChanged );
}

UTEST( Accessibility, SceneResizeAnnouncesOneLayoutChange ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* button = UIPushButton::New();
	button->setParent( scene->getRoot() );
	manager->onNativeClientObserved();
	manager->clearPendingEvents();
	scene->setPixelsSize( scene->getPixelsSize() + Sizef( 16, 16 ) );
	// Widgets moved by the relayout stay silent; the window root reports the change once.
	size_t bounds = 0;
	for ( const auto& event : manager->getPendingEvents() ) {
		if ( event.type == AccessibilityEvent::BoundsChanged ) {
			EXPECT_TRUE( event.ref == manager->getRoot() );
			++bounds;
		}
	}
	EXPECT_EQ( bounds, 1u );
}

UTEST( Accessibility, UnchangedAccessibilityPropertiesStaySilent ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* button = UIPushButton::New();
	button->setParent( scene->getRoot() );
	manager->onNativeClientObserved();
	button->setAccessibilityLabel( "Save" );
	button->setAccessibilityDescription( "Saves the item" );
	button->setAccessibilityHidden( true );
	button->setAccessibilityRole( AccessibilityRole::Group );
	manager->clearPendingEvents();
	// Restyling re-applies the same values; none of them may reach the client again.
	button->applyProperty( CSS::StyleSheetProperty( "aria-label", "Save" ) );
	button->applyProperty( CSS::StyleSheetProperty( "aria-description", "Saves the item" ) );
	button->applyProperty( CSS::StyleSheetProperty( "aria-hidden", "true" ) );
	button->setAccessibilityRole( AccessibilityRole::Group );
	EXPECT_EQ( manager->getPendingEvents().size(), 0u );
}

UTEST( Accessibility, RepeatedStateAndStructuralEventsKeepTheirOrder ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	manager->update();
	// Events are recorded only for a client that can receive them.
	manager->onNativeClientObserved();
	auto root = manager->getRoot();
	auto* checkbox = UICheckBox::New();
	checkbox->setParent( app.getUI()->getRoot() );
	auto ref = manager->getNodeRef( checkbox );
	manager->clearPendingEvents();
	manager->notify( root, AccessibilityEvent::Created, ref, 0 );
	manager->notify( root, AccessibilityEvent::Destroyed, ref, 0 );
	manager->notify( root, AccessibilityEvent::Created, ref, 0 );
	manager->notify( ref, AccessibilityEvent::StateChanged );
	manager->notify( ref, AccessibilityEvent::StateChanged );
	const auto& events = manager->getPendingEvents();
	ASSERT_EQ( events.size(), 5u );
	EXPECT_EQ( events[0].type, AccessibilityEvent::Created );
	EXPECT_EQ( events[1].type, AccessibilityEvent::Destroyed );
	EXPECT_EQ( events[2].type, AccessibilityEvent::Created );
	EXPECT_EQ( events[3].type, AccessibilityEvent::StateChanged );
	EXPECT_EQ( events[4].type, AccessibilityEvent::StateChanged );
	manager->notify( ref, AccessibilityEvent::ModelChanged );
	manager->notify( ref, AccessibilityEvent::ModelChanged );
	EXPECT_EQ( events.size(), 6u );
	EXPECT_EQ( events.back().type, AccessibilityEvent::ModelChanged );
}

UTEST( Accessibility, DeletingUnqueriedContainerInvalidatesItsQueriedDescendants ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto root = manager->getRoot();
	auto* container = UIWidget::New();
	container->setParent( app.getUI()->getRoot() );
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	group->setParent( container );
	auto* button = UIPushButton::New();
	button->setParent( group );
	auto groupRef = manager->getNodeRef( group );
	auto buttonRef = manager->getNodeRef( button );
	manager->clearPendingEvents();
	eeDelete( container );
	EXPECT_FALSE( manager->isValid( groupRef ) );
	EXPECT_FALSE( manager->isValid( buttonRef ) );
	EXPECT_EQ( manager->getChildCount( root ), 0u );
	for ( const auto& event : manager->getPendingEvents() ) {
		if ( event.related.isValid() )
			EXPECT_TRUE( manager->isValid( event.ref ) );
	}
}

UTEST( Accessibility, ModelQueriesAreLazyAndIdentitiesFollowInsertedRows ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto model = std::make_shared<AccessibilityRowsModel>( 100000 );
	auto* table = UITableView::New();
	table->setParent( app.getUI()->getRoot() );
	table->setModel( model );
	auto host = manager->getNodeRef( table );
	EXPECT_EQ( manager->getChildCount( host ), 100000u );
	EXPECT_EQ( model->persistentCount(), 0u );
	// Exercise the view's real notification path while keeping this test independent of an OS
	// screen reader. Native observation enables the scene's notification gate only.
	manager->onNativeClientObserved();
	table->getSelection().set( model->index( 99999, 0 ) );
	auto selected = manager->getSelectedChildren( host );
	ASSERT_EQ( selected.size(), 1u );
	EXPECT_EQ( model->persistentCount(), 1u );
	auto last = manager->getChild( host, 99999 );
	EXPECT_TRUE( selected.front() == last );
	EXPECT_EQ( model->persistentCount(), 1u );
	EXPECT_EQ( manager->getIndexInParent( last ), 99999 );
	EXPECT_TRUE( manager->getNodeInfo( last ).name == String( "1000000" ) );

	auto third = manager->getChild( host, 2 );
	model->insertAt( 1, 15 );
	EXPECT_TRUE( manager->getChild( host, 3 ) == third );
	EXPECT_TRUE( manager->getChild( host, 2 ) != third );
	EXPECT_EQ( manager->getIndexInParent( third ), 3 );
	EXPECT_TRUE( manager->getNodeInfo( third ).name == String( "30" ) );
	model->removeAt( 0 );
	EXPECT_TRUE( manager->getChild( host, 2 ) == third );
	EXPECT_EQ( manager->getIndexInParent( third ), 2 );
	model->removeAt( 2 );
	EXPECT_FALSE( manager->isValid( third ) );
}

UTEST( Accessibility, CollapsedRowsDoNotMaterializeTheirFormerSiblings ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	manager->onNativeClientObserved();
	auto model = std::make_shared<AccessibilityTreeModel>();
	auto* tree = UITreeView::New();
	tree->setParent( app.getUI()->getRoot() );
	tree->setModel( model );
	auto host = manager->getNodeRef( tree );
	tree->setExpanded( model->index( 0 ), true );
	EXPECT_EQ( manager->getChildCount( host ), 33u );
	EXPECT_EQ( model->persistentCount(), 0u );
	auto leaf = manager->getChild( host, 1 );
	EXPECT_EQ( manager->getIndexInParent( leaf ), 1 );
	EXPECT_EQ( model->persistentCount(), 1u );
	tree->setExpanded( model->index( 0 ), false );
	EXPECT_EQ( manager->getIndexInParent( leaf ), -1 );
	EXPECT_EQ( model->persistentCount(), 1u );
}

UTEST( Accessibility, CloseCallbacksCannotRetainDeletedDescendantIdentities ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto* container = UIWidget::New();
	container->setParent( app.getUI()->getRoot() );
	auto* button = UIPushButton::New();
	button->setParent( container );
	auto ref = manager->getNodeRef( button );
	bool invalidatedBeforeCallback = false;
	bool cannotRecreateIdentities = false;
	bool destroyingDuringCallback = false;
	EXPECT_FALSE( container->isDestroying() );
	container->addEventListener( Event::OnClose, [&]( const Event* ) {
		destroyingDuringCallback = container->isDestroying();
		invalidatedBeforeCallback = !manager->isValid( ref );
		cannotRecreateIdentities = !manager->getNodeRef( button ).isValid() &&
								   manager->getChildren( manager->getRoot() ).empty();
		eeDelete( button );
	} );
	eeDelete( container );
	EXPECT_TRUE( destroyingDuringCallback );
	EXPECT_TRUE( invalidatedBeforeCallback );
	EXPECT_TRUE( cannotRecreateIdentities );
	EXPECT_FALSE( manager->isValid( ref ) );
}

UTEST( Accessibility, DeletingNodeCanRegisterPreviouslyUnqueriedParent ) {
	UIApplication::Settings settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
	settings.accessibilityPolicy = AccessibilityPolicy::Disabled;
	UIApplication app( WindowSettings( 320, 240, "Accessibility Lazy Parent Test",
									   WindowStyle::Default, WindowBackend::Default, 32, {}, 1,
									   false, true ),
					   settings );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto* button = UIPushButton::New();
	button->setParent( app.getUI()->getRoot() );
	auto ref = manager->getNodeRef( button );
	ASSERT_TRUE( manager->isValid( ref ) );

	// Only the button was queried. Deletion must tolerate getParent() registering the root
	// and reallocating the dense identity map before it erases the button.
	eeDelete( button );
	EXPECT_FALSE( manager->isValid( ref ) );
	EXPECT_TRUE( manager->isValid( manager->getRoot() ) );
}

UTEST( Accessibility, NestedSceneProjectionAndDeletionUseHostManager ) {
	UIApplication::Settings settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
	settings.accessibilityPolicy = AccessibilityPolicy::Disabled;
	UIApplication app( WindowSettings( 320, 240, "Accessibility Nested Scene Test",
									   WindowStyle::Default, WindowBackend::Default, 32, {}, 1,
									   false, true ),
					   settings );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto root = manager->getRoot();
	auto* nested = UISceneNode::New( app.getWindow() );
	nested->setParent( scene->getRoot() );
	auto* button = UIPushButton::New();
	button->setText( "Nested button" );
	button->setParent( nested->getRoot() );
	auto buttonRef = manager->getNodeRef( button );
	ASSERT_TRUE( manager->isValid( buttonRef ) );
	EXPECT_TRUE( nested->getAccessibilityManager() == manager );
	EXPECT_EQ( nested->getRoot()->getAccessibilityRole(), AccessibilityRole::None );
	EXPECT_EQ( manager->getChildCount( root ), 1u );
	EXPECT_TRUE( manager->getChild( root, 0 ) == buttonRef );
	EXPECT_TRUE( manager->getParent( buttonRef ) == root );
	EXPECT_TRUE( manager->getNodeInfo( buttonRef ).name == String( "Nested button" ) );
	button->setFocus();
	EXPECT_TRUE( manager->getKeyboardFocusedNode() == buttonRef );

	auto* table = UITableView::New();
	table->setParent( nested->getRoot() );
	table->setModel(
		ItemPairListOwnerModel<std::string, std::string>::create( { { "Name", "Value" } } ) );
	auto tableRef = manager->getNodeRef( table );
	auto rowRef = manager->getChild( tableRef, 0 );
	ASSERT_TRUE( manager->isValid( rowRef ) );

	eeDelete( nested );
	EXPECT_FALSE( manager->isValid( buttonRef ) );
	EXPECT_FALSE( manager->isValid( tableRef ) );
	EXPECT_FALSE( manager->isValid( rowRef ) );
	EXPECT_EQ( manager->getChildCount( root ), 0u );
}

UTEST( Accessibility, SceneRebindingInvalidatesWidgetAndModelSubtree ) {
	class RebindingWidget : public UIWidget {
	  public:
		RebindingWidget() : UIWidget( "group" ) {}

		AccessibilityManager* previousManager{};
		UIWidget* child{};
		AccessibilityNodeRef ref;
		AccessibilityNodeRef childRef;
		UISceneNode* previousSceneSeen{};
		UISceneNode* nextSceneSeen{};
		UISceneNode* childSceneSeen{};
		bool childInvalidatedFirst{};
		bool ownIdentityValidBeforeCleanup{};
		bool ownIdentityInvalidAfterCleanup{};

	  protected:
		void onUISceneNodeChange( UISceneNode* scene ) override {
			previousSceneSeen = getUISceneNode();
			nextSceneSeen = scene;
			if ( previousManager ) {
				childSceneSeen = child->getUISceneNode();
				childInvalidatedFirst = !previousManager->isValid( childRef );
				ownIdentityValidBeforeCleanup = previousManager->isValid( ref );
			}
			UIWidget::onUISceneNodeChange( scene );
			if ( previousManager )
				ownIdentityInvalidAfterCleanup = !previousManager->isValid( ref );
		}
	};
	UIApplication::Settings settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
	settings.accessibilityPolicy = AccessibilityPolicy::Disabled;
	UIApplication app( WindowSettings( 320, 240, "Accessibility Scene Rebinding Test",
									   WindowStyle::Default, WindowBackend::Default, 32, {}, 1,
									   false, true ),
					   settings );
	ASSERT_NE( app.getUI(), nullptr );
	auto* sceneA = app.getUI();
	auto* sceneB = UISceneNode::New( app.getWindow() );
	Scene::SceneManager::instance()->add( sceneB );
	sceneB->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
	auto* managerA = sceneA->getAccessibilityManager();
	auto* managerB = sceneB->getAccessibilityManager();
	auto rootA = managerA->getRoot();
	auto rootB = managerB->getRoot();
	auto* container = eeNew( RebindingWidget, () );
	container->setAccessibilityRole( AccessibilityRole::Group );
	container->setParent( sceneA->getRoot() );
	auto* button = UIPushButton::New();
	button->setParent( container );
	auto* table = UITableView::New();
	table->setParent( container );
	table->setModel(
		ItemPairListOwnerModel<std::string, std::string>::create( { { "Name", "Value" } } ) );
	auto buttonRefA = managerA->getNodeRef( button );
	auto containerRefA = managerA->getNodeRef( container );
	auto tableRefA = managerA->getNodeRef( table );
	auto rowRefA = managerA->getChild( tableRefA, 0 );
	ASSERT_TRUE( managerA->isValid( rowRefA ) );
	container->previousManager = managerA;
	container->child = button;
	container->ref = containerRefA;
	container->childRef = buttonRefA;

	container->setParent( sceneB->getRoot() );
	EXPECT_EQ( container->previousSceneSeen, sceneA );
	EXPECT_EQ( container->nextSceneSeen, sceneB );
	EXPECT_EQ( container->childSceneSeen, sceneB );
	EXPECT_TRUE( container->childInvalidatedFirst );
	EXPECT_TRUE( container->ownIdentityValidBeforeCleanup );
	EXPECT_TRUE( container->ownIdentityInvalidAfterCleanup );
	EXPECT_FALSE( managerA->isValid( buttonRefA ) );
	EXPECT_FALSE( managerA->isValid( containerRefA ) );
	EXPECT_FALSE( managerA->isValid( tableRefA ) );
	EXPECT_FALSE( managerA->isValid( rowRefA ) );
	EXPECT_FALSE( managerA->getNodeRef( button ).isValid() );
	EXPECT_EQ( managerA->getChildCount( rootA ), 0u );
	auto buttonRefB = managerB->getNodeRef( button );
	auto containerRefB = managerB->getNodeRef( container );
	auto tableRefB = managerB->getNodeRef( table );
	auto rowRefB = managerB->getChild( tableRefB, 0 );
	EXPECT_TRUE( managerB->isValid( buttonRefB ) );
	EXPECT_TRUE( managerB->isValid( rowRefB ) );
	EXPECT_EQ( managerB->getChildCount( rootB ), 1u );
	EXPECT_TRUE( managerB->getChild( rootB, 0 ) == containerRefB );
	EXPECT_EQ( managerB->getChildCount( containerRefB ), 2u );

	eeDelete( container );
	EXPECT_FALSE( managerA->isValid( buttonRefA ) );
	EXPECT_FALSE( managerA->isValid( rowRefA ) );
	EXPECT_FALSE( managerB->isValid( buttonRefB ) );
	EXPECT_FALSE( managerB->isValid( containerRefB ) );
	EXPECT_FALSE( managerB->isValid( rowRefB ) );
}

UTEST( Accessibility, NestedSceneRebindingInvalidatesPreviousHost ) {
	UIApplication::Settings settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
	settings.accessibilityPolicy = AccessibilityPolicy::Disabled;
	UIApplication app( WindowSettings( 320, 240, "Accessibility Nested Rebinding Test",
									   WindowStyle::Default, WindowBackend::Default, 32, {}, 1,
									   false, true ),
					   settings );
	ASSERT_NE( app.getUI(), nullptr );
	auto* sceneA = app.getUI();
	auto* sceneB = UISceneNode::New( app.getWindow() );
	Scene::SceneManager::instance()->add( sceneB );
	sceneB->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
	auto* managerA = sceneA->getAccessibilityManager();
	auto* managerB = sceneB->getAccessibilityManager();
	auto* nested = UISceneNode::New( app.getWindow() );
	nested->setParent( sceneA->getRoot() );
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	group->setParent( nested->getRoot() );
	auto* button = UIPushButton::New();
	button->setParent( group );
	auto refA = managerA->getNodeRef( button );
	auto groupRefA = managerA->getNodeRef( group );
	ASSERT_TRUE( managerA->isValid( refA ) );

	// The local UISceneNode remains the same; only its host accessibility owner changes.
	nested->setParent( sceneB->getRoot() );
	EXPECT_TRUE( button->getUISceneNode() == nested );
	EXPECT_TRUE( nested->getAccessibilityManager() == managerB );
	EXPECT_FALSE( managerA->isValid( refA ) );
	EXPECT_FALSE( managerA->isValid( groupRefA ) );
	auto refB = managerB->getNodeRef( button );
	ASSERT_TRUE( managerB->isValid( refB ) );
	eeDelete( nested );
	EXPECT_FALSE( managerB->isValid( refB ) );
}

UTEST( Accessibility, RebindingWithinHostPreservesIdentity ) {
	UIApplication::Settings settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
	settings.accessibilityPolicy = AccessibilityPolicy::Disabled;
	UIApplication app( WindowSettings( 320, 240, "Accessibility Shared Owner Test",
									   WindowStyle::Default, WindowBackend::Default, 32, {}, 1,
									   false, true ),
					   settings );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* nested = UISceneNode::New( app.getWindow() );
	nested->setParent( scene->getRoot() );
	auto* button = UIPushButton::New();
	button->setParent( scene->getRoot() );
	auto ref = manager->getNodeRef( button );
	button->setParent( nested->getRoot() );
	EXPECT_TRUE( manager->isValid( ref ) );
	EXPECT_TRUE( manager->getNodeRef( button ) == ref );
	button->setParent( scene->getRoot() );
	EXPECT_TRUE( manager->getNodeRef( button ) == ref );
	eeDelete( button );
	EXPECT_FALSE( manager->isValid( ref ) );
}

#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
UTEST( Accessibility, QueuedNativeInitializationOutlivesRemovedWindows ) {
	if ( std::getenv( "EEPP_DISABLE_ACCESSIBILITY" ) )
		UTEST_SKIP( "Native accessibility is disabled by the environment" );
	auto pool = ThreadPool::createShared( 1 );
	std::promise<void> release;
	auto ready = release.get_future().share();
	pool->run( [ready] { ready.wait(); } );
	{
		// Keep initialization queued until both window-owned scenes and Inputs are destroyed.
		// Release the worker even when an assertion returns early from this test.
		ScopedOp unblock( nullptr, [&release] { release.set_value(); } );
		UIApplication::Settings settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(),
										  1 );
		settings.accessibilityPolicy = AccessibilityPolicy::Enabled;
		settings.enableSystemFonts = false;
		settings.threadPool = pool;
		UIApplication app( WindowSettings( 320, 240, "Accessibility Queued Init Test",
										   WindowStyle::Default, WindowBackend::Default, 32, {}, 1,
										   false, true ),
						   settings );
		ASSERT_NE( app.getUI(), nullptr );
		auto* manager = app.getUI()->getAccessibilityManager();
		manager->update();
		EXPECT_FALSE( manager->isBackendInitializationComplete() );
		auto* button = UIPushButton::New();
		auto ref = manager->getNodeRef( button );
		manager->notify( ref, AccessibilityEvent::ValueChanged );
		eeDelete( button );
		EXPECT_FALSE( manager->isValid( ref ) );
		auto* secondary = app.createWindow(
			WindowSettings( 320, 240, "Accessibility Queued Secondary", WindowStyle::Default,
							WindowBackend::Default, 32, {}, 1, false, true ) );
		ASSERT_NE( secondary, nullptr );
		secondary->getAccessibilityManager()->update();
		EXPECT_FALSE( secondary->getAccessibilityManager()->isBackendInitializationComplete() );
	}
	std::promise<void> finished;
	auto completion = finished.get_future();
	pool->run( [&finished] { finished.set_value(); } );
	EXPECT_TRUE( completion.wait_for( Seconds( 5 ).toChrono() ) == std::future_status::ready );
	// Join before destroying the callback's promise, including on a failed timeout assertion.
	pool.reset();
}
#endif

UTEST( Accessibility, LiveProjectionIdentityActionsAndInvalidation ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Accessibility Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto scene = app.getUI();
	if ( !scene )
		UTEST_SKIP( "UIApplication initialization failed: a usable graphical display is required" );
	auto manager = scene->getAccessibilityManager();
	// Events are recorded only for a client that can receive them.
	manager->onNativeClientObserved();

	UIWidget* ignoredContainer = UIWidget::New();
	ignoredContainer->setParent( scene->getRoot() );
	UIPushButton* button = UIPushButton::New();
	button->setText( "Save" );
	button->setParent( ignoredContainer );
	UICheckBox* checkbox = UICheckBox::New();
	checkbox->setText( "Autosave" );
	checkbox->setParent( scene->getRoot() );

	auto root = manager->getRoot();
	auto buttonRef = manager->getNodeRef( button );
	auto checkboxRef = manager->getNodeRef( checkbox );
	EXPECT_TRUE( root.isValid() );
	EXPECT_EQ( manager->getNodeInfo( root ).role, AccessibilityRole::Application );
	EXPECT_TRUE( manager->getNodeInfo( root ).name == String( "eepp - Accessibility Test" ) );
	EXPECT_TRUE( buttonRef == manager->getNodeRef( button ) );
	EXPECT_EQ( manager->getChildCount( root ), 2u );
	EXPECT_TRUE( manager->getChild( root, 0 ) == buttonRef );
	auto rootChildren = manager->getChildren( root );
	EXPECT_EQ( rootChildren.size(), 2u );
	EXPECT_TRUE( rootChildren[0] == buttonRef );
	EXPECT_TRUE( rootChildren[1] == checkboxRef );
	EXPECT_TRUE( manager->getParent( buttonRef ) == root );
	ignoredContainer->applyProperty( CSS::StyleSheetProperty( "aria-hidden", "true" ) );
	EXPECT_EQ( manager->getChildCount( root ), 1u );
	ignoredContainer->applyProperty( CSS::StyleSheetProperty( "aria-hidden", "false" ) );

	auto buttonInfo = manager->getNodeInfo( buttonRef );
	EXPECT_EQ( buttonInfo.role, AccessibilityRole::Button );
	EXPECT_TRUE( buttonInfo.name == String( "Save" ) );
	EXPECT_TRUE( buttonInfo.actions & accessibilityActionMask( AccessibilityAction::Press ) );
	button->applyProperty( CSS::StyleSheetProperty( "aria-label", "Save item" ) );
	button->applyProperty( CSS::StyleSheetProperty( "aria-description", "Saves the item" ) );
	EXPECT_TRUE( manager->getNodeInfo( buttonRef ).name == String( "Save item" ) );
	EXPECT_TRUE( manager->getNodeInfo( buttonRef ).description == String( "Saves the item" ) );
	button->setAccessibilityLabel( {} );

	EXPECT_FALSE( checkbox->isChecked() );
	EXPECT_TRUE( manager->performAction( checkboxRef, { AccessibilityAction::Toggle, {} } ) );
	EXPECT_TRUE( checkbox->isChecked() );
	UISlider* slider = UISlider::NewHorizontal();
	slider->setMaxValue( 100.f );
	slider->setParent( scene->getRoot() );
	auto sliderRef = manager->getNodeRef( slider );
	auto sliderInfo = manager->getNodeInfo( sliderRef );
	EXPECT_TRUE( sliderInfo.range.valid );
	EXPECT_EQ( sliderInfo.range.minimum, 0. );
	EXPECT_EQ( sliderInfo.range.maximum, 100. );
	EXPECT_TRUE(
		manager->performAction( sliderRef, { AccessibilityAction::SetValue, String( "42" ) } ) );
	EXPECT_EQ( slider->getValue(), 42.f );
	UISelectButton* selectable = UISelectButton::New();
	selectable->setParent( scene->getRoot() );
	auto selectableRef = manager->getNodeRef( selectable );
	EXPECT_TRUE( manager->getNodeInfo( selectableRef ).actions &
				 accessibilityActionMask( AccessibilityAction::Select ) );
	EXPECT_TRUE(
		manager->performAction( selectableRef, { AccessibilityAction::Select, String() } ) );
	EXPECT_TRUE( selectable->isSelected() );
	EXPECT_TRUE( static_cast<Uint64>( manager->getNodeInfo( selectableRef ).states ) &
				 static_cast<Uint64>( AccessibilityState::Selected ) );

	UISpinBox* spinBox = UISpinBox::New();
	spinBox->setParent( scene->getRoot() );
	auto spinBoxRef = manager->getNodeRef( spinBox );
	EXPECT_EQ( manager->getNodeInfo( spinBoxRef ).role, AccessibilityRole::SpinButton );
	EXPECT_TRUE(
		manager->performAction( spinBoxRef, { AccessibilityAction::SetValue, String( "7.5" ) } ) );
	EXPECT_EQ( spinBox->getValue(), 7.5 );

	UIProgressBar* progressBar = UIProgressBar::New();
	progressBar->setProgress( 25.f );
	progressBar->setParent( scene->getRoot() );
	auto progressInfo = manager->getNodeInfo( manager->getNodeRef( progressBar ) );
	EXPECT_EQ( progressInfo.role, AccessibilityRole::ProgressBar );
	EXPECT_TRUE( progressInfo.range.valid );
	Float progressValue = 0;
	EXPECT_TRUE( String::fromString( progressValue, progressInfo.value.toUtf8() ) );
	EXPECT_EQ( progressValue, 25.f );

	UITextInput* textInput = UITextInput::New();
	textInput->setText( "Project" );
	textInput->getDocument().setSelection( { 0, 3 } );
	textInput->setParent( scene->getRoot() );
	auto textInputRef = manager->getNodeRef( textInput );
	auto textInputInfo = manager->getNodeInfo( textInputRef );
	EXPECT_TRUE( textInputInfo.text.valid );
	EXPECT_EQ( textInputInfo.text.caretOffset, 3 );
	EXPECT_EQ( textInputInfo.text.selectionStart, 3 );
	EXPECT_EQ( textInputInfo.text.selectionEnd, 3 );
	textInput->setText( String::fromUtf8( std::string( "A😀é" ) ) );
	textInput->getDocument().setSelection( { 0, 4 } );
	textInputInfo = manager->getNodeInfo( textInputRef );
	EXPECT_EQ( textInputInfo.text.caretOffset, 4 );
	EXPECT_TRUE( textInputInfo.actions &
				 accessibilityActionMask( AccessibilityAction::SetTextSelection ) );
	EXPECT_TRUE( manager->performAction(
		textInputRef, { AccessibilityAction::SetTextSelection, String( "2:4" ) } ) );
	textInputInfo = manager->getNodeInfo( textInputRef );
	EXPECT_EQ( textInputInfo.text.selectionStart, 2 );
	EXPECT_EQ( textInputInfo.text.selectionEnd, 4 );
	textInput->setMode( UITextInput::TextInputMode::Password );
	textInputInfo = manager->getNodeInfo( textInputRef );
	EXPECT_TRUE( static_cast<Uint64>( textInputInfo.states ) &
				 static_cast<Uint64>( AccessibilityState::Protected ) );
	EXPECT_FALSE( textInputInfo.text.valid );
	EXPECT_FALSE( textInputInfo.actions &
				  accessibilityActionMask( AccessibilityAction::SetTextSelection ) );

	UITextEdit* textEdit = UITextEdit::New();
	textEdit->setParent( scene->getRoot() );
	auto textEditRef = manager->getNodeRef( textEdit );
	EXPECT_EQ( manager->getNodeInfo( textEditRef ).role, AccessibilityRole::TextBox );
	EXPECT_TRUE( manager->performAction( textEditRef,
										 { AccessibilityAction::SetText, String( "Notes" ) } ) );
	EXPECT_TRUE( manager->getNodeInfo( textEditRef ).value == String( "Notes" ) );
	EXPECT_TRUE( manager->getNodeInfo( textEditRef ).name.empty() );
	EXPECT_TRUE( manager->getNodeInfo( textEditRef, false ).value.empty() );
	textEdit->setText( "first\nsecond" );
	textEdit->getDocument().setSelection( { 0, 2 }, { 1, 3 } );
	auto textEditInfo = manager->getNodeInfo( textEditRef );
	EXPECT_TRUE( textEditInfo.text.valid );
	EXPECT_EQ( textEditInfo.text.selectionStart, 2 );
	EXPECT_EQ( textEditInfo.text.selectionEnd, 9 );
	EXPECT_TRUE( manager->performAction(
		textEditRef, { AccessibilityAction::SetTextSelection, String( "6:8" ) } ) );
	auto textEditSelection = textEdit->getDocument().getSelection( true );
	EXPECT_EQ( textEditSelection.start().line(), 1 );
	EXPECT_EQ( textEditSelection.start().column(), 0 );
	EXPECT_EQ( textEditSelection.end().line(), 1 );
	EXPECT_EQ( textEditSelection.end().column(), 2 );
	EXPECT_TRUE( manager->performAction(
		textEditRef, { AccessibilityAction::SetTextSelection, String( "12:12" ) } ) );
	textEditSelection = textEdit->getDocument().getSelection( true );
	EXPECT_EQ( textEditSelection.start().line(), 1 );
	EXPECT_EQ( textEditSelection.start().column(), 6 );
	textEdit->setLocked( true );
	EXPECT_TRUE( static_cast<Uint64>( manager->getNodeInfo( textEditRef ).states ) &
				 static_cast<Uint64>( AccessibilityState::ReadOnly ) );
	EXPECT_FALSE( manager->performAction( textEditRef,
										  { AccessibilityAction::SetText, String( "Blocked" ) } ) );

	UIMenu* menu = UIMenu::New();
	menu->setParent( scene->getRoot() );
	UIMenuCheckBox* menuCheckBox = menu->addCheckBox( "Line numbers" );
	UIMenuRadioButton* menuRadioButton = menu->addRadioButton( "Dark theme" );
	auto menuCheckBoxRef = manager->getNodeRef( menuCheckBox );
	auto menuRadioButtonRef = manager->getNodeRef( menuRadioButton );
	EXPECT_EQ( manager->getNodeInfo( menuCheckBoxRef ).role, AccessibilityRole::CheckMenuItem );
	EXPECT_TRUE(
		manager->performAction( menuCheckBoxRef, { AccessibilityAction::Toggle, String() } ) );
	EXPECT_TRUE( menuCheckBox->isActive() );
	EXPECT_TRUE( static_cast<Uint64>( manager->getNodeInfo( menuCheckBoxRef ).states ) &
				 static_cast<Uint64>( AccessibilityState::Checked ) );
	EXPECT_TRUE(
		manager->performAction( menuRadioButtonRef, { AccessibilityAction::Select, String() } ) );
	EXPECT_TRUE( menuRadioButton->isActive() );

	UIComboBox* comboBox = UIComboBox::New();
	comboBox->setParent( scene->getRoot() );
	comboBox->getListBox()->addListBoxItem( "First" );
	comboBox->setText( "First" );
	auto comboBoxRef = manager->getNodeRef( comboBox );
	auto comboBoxInfo = manager->getNodeInfo( comboBoxRef );
	EXPECT_EQ( comboBoxInfo.role, AccessibilityRole::ComboBox );
	EXPECT_TRUE( comboBoxInfo.value == String( "First" ) );
	EXPECT_TRUE( comboBoxInfo.actions & accessibilityActionMask( AccessibilityAction::Expand ) );
	EXPECT_TRUE( manager->performAction( comboBoxRef, { AccessibilityAction::Expand, String() } ) );
	comboBoxInfo = manager->getNodeInfo( comboBoxRef );
	EXPECT_TRUE( static_cast<Uint64>( comboBoxInfo.states ) &
				 static_cast<Uint64>( AccessibilityState::Expanded ) );
	EXPECT_TRUE( comboBoxInfo.actions & accessibilityActionMask( AccessibilityAction::Collapse ) );
	EXPECT_TRUE(
		manager->performAction( comboBoxRef, { AccessibilityAction::Collapse, String() } ) );

	UITabWidget* tabs = UITabWidget::New();
	tabs->setParent( scene->getRoot() );
	UITab* firstTab = tabs->add( "General", UIWidget::New() );
	UITab* secondTab = tabs->add( "Advanced", UIWidget::New() );
	tabs->setTabSelected( secondTab );
	auto firstTabInfo = manager->getNodeInfo( manager->getNodeRef( firstTab ) );
	auto secondTabInfo = manager->getNodeInfo( manager->getNodeRef( secondTab ) );
	EXPECT_EQ( firstTabInfo.role, AccessibilityRole::Tab );
	EXPECT_FALSE( static_cast<Uint64>( firstTabInfo.states ) &
				  static_cast<Uint64>( AccessibilityState::Selected ) );
	EXPECT_TRUE( static_cast<Uint64>( secondTabInfo.states ) &
				 static_cast<Uint64>( AccessibilityState::Selected ) );
	EXPECT_TRUE( firstTabInfo.actions & accessibilityActionMask( AccessibilityAction::Select ) );
	EXPECT_TRUE( manager->performAction( manager->getNodeRef( firstTab ),
										 { AccessibilityAction::Select, String() } ) );
	EXPECT_TRUE( tabs->getTabSelected() == firstTab );

	UITableView* table = UITableView::New();
	table->setParent( scene->getRoot() );
	auto tableModel = ItemPairListOwnerModel<std::string, std::string>::create(
		{ { "Alpha", "One" }, { "Beta", "Two" } } );
	tableModel->setColumnName( 0, "Name" );
	tableModel->setColumnName( 1, "Value" );
	table->setModel( tableModel );
	auto tableRef = manager->getNodeRef( table );
	EXPECT_EQ( manager->getNodeInfo( tableRef ).role, AccessibilityRole::Table );
	EXPECT_EQ( manager->getChildCount( tableRef ), 2u );
	auto firstRowRef = manager->getChild( tableRef, 0 );
	EXPECT_TRUE( firstRowRef.source != tableRef.source );
	EXPECT_EQ( manager->getNodeInfo( firstRowRef ).role, AccessibilityRole::Row );
	EXPECT_EQ( manager->getChildCount( firstRowRef ), 2u );
	auto firstCellRef = manager->getChild( firstRowRef, 0 );
	EXPECT_EQ( manager->getNodeInfo( firstCellRef ).role, AccessibilityRole::Cell );
	EXPECT_TRUE( manager->getNodeInfo( firstCellRef ).name == String( "Name" ) );
	EXPECT_TRUE( manager->getNodeInfo( firstCellRef ).value == String( "Alpha" ) );
	EXPECT_TRUE( manager->getParent( firstCellRef ) == firstRowRef );
	EXPECT_TRUE( manager->performAction( firstRowRef, { AccessibilityAction::Select, String() } ) );
	EXPECT_TRUE( table->getSelection().containsRow( 0 ) );
	auto replacementModel = ItemPairListOwnerModel<std::string, std::string>::create(
		{ { "Gamma", "Three" }, { "Delta", "Four" } } );
	replacementModel->setColumnName( 0, "Name" );
	replacementModel->setColumnName( 1, "Value" );
	table->setModel( replacementModel );
	manager->notify( tableRef, AccessibilityEvent::ModelChanged );
	EXPECT_FALSE( manager->isValid( firstRowRef ) );
	firstRowRef = manager->getChild( tableRef, 0 );
	EXPECT_TRUE( manager->getNodeInfo( firstRowRef ).name == String( "Gamma" ) );

	UIListView* list = UIListView::New();
	list->setParent( scene->getRoot() );
	list->setModel( ItemListOwnerModel<std::string>::create( { "Red", "Green", "Blue" } ) );
	auto listRef = manager->getNodeRef( list );
	EXPECT_EQ( manager->getNodeInfo( listRef ).role, AccessibilityRole::List );
	EXPECT_EQ( manager->getChildCount( listRef ), 3u );
	EXPECT_EQ( manager->getChildren( listRef ).size(), 3u );
	auto listItemRef = manager->getChild( listRef, 1 );
	EXPECT_TRUE( manager->getChild( listRef, 1 ) == listItemRef );
	EXPECT_EQ( manager->getNodeInfo( listItemRef ).role, AccessibilityRole::ListItem );
	EXPECT_TRUE( manager->getNodeInfo( listItemRef ).name == String( "Green" ) );
	EXPECT_TRUE(
		manager->performAction( listItemRef, { AccessibilityAction::ScrollTo, String() } ) );
	EXPECT_TRUE( list->getSelection().isEmpty() );

	UITreeView* tree = UITreeView::New();
	tree->setParent( scene->getRoot() );
	std::map<std::string, std::vector<std::string>> treeItems{ { "Parent", { "Child" } } };
	tree->setModel( StringMapModel<>::create( treeItems ) );
	auto treeRef = manager->getNodeRef( tree );
	EXPECT_EQ( manager->getNodeInfo( treeRef ).role, AccessibilityRole::Tree );
	auto treeItemRef = manager->getChild( treeRef, 0 );
	EXPECT_EQ( manager->getNodeInfo( treeItemRef ).role, AccessibilityRole::TreeItem );
	EXPECT_EQ( manager->getChildCount( treeRef ), 1u );
	EXPECT_EQ( manager->getChildCount( treeItemRef ), 0u );
	EXPECT_TRUE( manager->getParent( treeItemRef ) == treeRef );
	EXPECT_TRUE( manager->getNodeInfo( treeItemRef ).actions &
				 accessibilityActionMask( AccessibilityAction::Expand ) );
	EXPECT_TRUE( manager->performAction( treeItemRef, { AccessibilityAction::Expand, String() } ) );
	EXPECT_TRUE( static_cast<Uint64>( manager->getNodeInfo( treeItemRef ).states ) &
				 static_cast<Uint64>( AccessibilityState::Expanded ) );
	EXPECT_EQ( manager->getChildCount( treeRef ), 2u );
	auto childTreeItemRef = manager->getChild( treeRef, 1 );
	EXPECT_EQ( manager->getNodeInfo( childTreeItemRef ).role, AccessibilityRole::TreeItem );
	EXPECT_TRUE( manager->getParent( childTreeItemRef ) == treeRef );
	EXPECT_TRUE(
		manager->performAction( treeItemRef, { AccessibilityAction::Collapse, String() } ) );
	EXPECT_EQ( manager->getChildCount( treeRef ), 1u );

	manager->clearPendingEvents();
	auto dynamicButton = UIPushButton::New();
	dynamicButton->setText( "Dynamic" );
	manager->clearPendingEvents();
	dynamicButton->setParent( ignoredContainer );
	auto dynamicButtonRef = manager->getNodeRef( dynamicButton );
	size_t createdEvents = 0;
	Int32 dynamicIndex = -1;
	const auto childrenAfterInsertion = manager->getChildren( root );
	for ( size_t index = 0; index < childrenAfterInsertion.size(); ++index ) {
		if ( childrenAfterInsertion[index] == dynamicButtonRef )
			dynamicIndex = static_cast<Int32>( index );
	}
	ASSERT_GE( dynamicIndex, 0 );
	for ( const auto& event : manager->getPendingEvents() ) {
		if ( event.related == dynamicButtonRef ) {
			EXPECT_TRUE( event.ref == root );
			EXPECT_EQ( event.type, AccessibilityEvent::Created );
			EXPECT_EQ( event.index, dynamicIndex );
			++createdEvents;
		}
	}
	EXPECT_EQ( createdEvents, 1u );

	manager->clearPendingEvents();
	eeDelete( dynamicButton );
	size_t removedEvents = 0;
	for ( const auto& event : manager->getPendingEvents() ) {
		if ( event.related == dynamicButtonRef ) {
			EXPECT_TRUE( event.ref == root );
			EXPECT_EQ( event.type, AccessibilityEvent::Destroyed );
			EXPECT_EQ( event.index, dynamicIndex );
			++removedEvents;
		}
	}
	EXPECT_EQ( removedEvents, 1u );

	button->setAccessibilityLabel( "Save project" );
	EXPECT_TRUE( manager->getNodeInfo( buttonRef ).name == String( "Save project" ) );
	// Repeated state notifications are never coalesced.
	manager->clearPendingEvents();
	manager->notify( buttonRef, AccessibilityEvent::NameChanged );
	manager->notify( buttonRef, AccessibilityEvent::NameChanged );
	EXPECT_EQ( manager->getPendingEvents().size(), 2u );

	eeDelete( button );
	EXPECT_FALSE( manager->isValid( buttonRef ) );
	bool destroyedEventFound = false;
	for ( const auto& event : manager->getPendingEvents() ) {
		destroyedEventFound |=
			event.ref == buttonRef && event.type == AccessibilityEvent::Destroyed;
	}
	EXPECT_TRUE( destroyedEventFound );
}

UTEST( Accessibility, ComboBoxStateNotificationsFollowPopupMutations ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - ComboBox Accessibility Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	ASSERT_NE( scene, nullptr );
	scene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
	scene->getUIThemeManager()->setDefaultEffectsEnabled( false );
	auto* manager = scene->getAccessibilityManager();
	manager->onNativeClientObserved();
	auto* combo = UIComboBox::New();
	combo->setParent( scene->getRoot() );
	combo->getListBox()->addListBoxItem( "First" );
	const auto ref = manager->getNodeRef( combo );
	bool earlyStateNotification = false;
	size_t visibilityChanges = 0;
	const auto listener = combo->getListBox()->on( Event::OnVisibleChange, [&]( const auto* ) {
		++visibilityChanges;
		for ( const auto& event : manager->getPendingEvents() ) {
			if ( event.type == AccessibilityEvent::StateChanged )
				earlyStateNotification = true;
		}
	} );
	const auto hasStateNotification = [&] {
		for ( const auto& event : manager->getPendingEvents() ) {
			if ( event.ref == ref && event.type == AccessibilityEvent::StateChanged )
				return true;
		}
		return false;
	};
	manager->clearPendingEvents();
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::Expand, {} } ) );
	EXPECT_TRUE( hasStateNotification() );
	manager->clearPendingEvents();
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::Collapse, {} } ) );
	EXPECT_TRUE( hasStateNotification() );
	EXPECT_FALSE( earlyStateNotification );
	EXPECT_EQ( visibilityChanges, 2u );
	combo->getListBox()->removeEventListener( listener );

	scene->getUIThemeManager()->setDefaultEffectsEnabled( true );
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::Expand, {} } ) );
	manager->clearPendingEvents();
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::Collapse, {} } ) );
	EXPECT_TRUE( hasStateNotification() );
	EXPECT_TRUE( combo->getListBox()->isVisible() );
	EXPECT_FALSE( combo->getListBox()->isEnabled() );
	auto info = manager->getNodeInfo( ref );
	EXPECT_FALSE( static_cast<Uint64>( info.states ) &
				  static_cast<Uint64>( AccessibilityState::Expanded ) );
	EXPECT_TRUE( info.actions & accessibilityActionMask( AccessibilityAction::Expand ) );
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::Expand, {} } ) );
	EXPECT_TRUE( combo->getListBox()->isEnabled() );
	info = manager->getNodeInfo( ref );
	EXPECT_TRUE( static_cast<Uint64>( info.states ) &
				 static_cast<Uint64>( AccessibilityState::Expanded ) );
}

UTEST( Accessibility, TableCellsFollowVisibleColumnOrder ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Table Accessibility Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	ASSERT_NE( scene, nullptr );
	scene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
	auto* manager = scene->getAccessibilityManager();
	manager->onNativeClientObserved();
	auto* table = UITableView::New();
	table->setParent( scene->getRoot() );
	auto model = ItemPairListOwnerModel<std::string, std::string>::create( { { "Alpha", "One" } } );
	model->setColumnName( 0, "Name" );
	model->setColumnName( 1, "Value" );
	table->setModel( model );
	const auto tableRef = manager->getNodeRef( table );
	const auto rowRef = manager->getChild( tableRef, 0 );
	const auto nameRef = manager->getChild( rowRef, 0 );
	const auto valueRef = manager->getChild( rowRef, 1 );
	EXPECT_TRUE( manager->getNodeInfo( nameRef ).name == String( "Name" ) );
	EXPECT_TRUE( manager->getNodeInfo( valueRef ).name == String( "Value" ) );
	manager->clearPendingEvents();
	EXPECT_TRUE( table->setColumnOrder( { 1, 0 } ) );
	bool childrenChanged = false;
	for ( const auto& event : manager->getPendingEvents() ) {
		if ( event.ref == tableRef && event.type == AccessibilityEvent::ChildrenChanged )
			childrenChanged = true;
	}
	EXPECT_TRUE( childrenChanged );
	EXPECT_TRUE( manager->getChild( rowRef, 0 ) == valueRef );
	EXPECT_TRUE( manager->getChild( rowRef, 1 ) == nameRef );
	table->setColumnHidden( 1, true );
	EXPECT_EQ( manager->getChildCount( rowRef ), 1u );
	EXPECT_TRUE( manager->getChild( rowRef, 0 ) == nameRef );
	table->setColumnHidden( 1, false );
	EXPECT_TRUE( table->moveColumn( 0, 0 ) );
	EXPECT_TRUE( manager->getChild( rowRef, 0 ) == nameRef );
	EXPECT_TRUE( manager->getChild( rowRef, 1 ) == valueRef );
}

UTEST( Accessibility, CodeEditorIsExposedAsEditableText ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* editor = UICodeEditor::New();
	editor->setParent( scene->getRoot() );
	editor->getDocument().textInput( "int main" );
	auto ref = manager->getNodeRef( editor );
	auto info = manager->getNodeInfo( ref );
	EXPECT_EQ( info.role, AccessibilityRole::TextBox );
	EXPECT_TRUE( info.value == String( "int main" ) );
	EXPECT_TRUE( info.text.valid );
	EXPECT_TRUE( ( static_cast<Uint64>( info.states ) &
				   static_cast<Uint64>( AccessibilityState::MultiLine ) ) != 0 );
	// SetText edits the document in place, so it stays undoable.
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::SetText, "return 0;" } ) );
	EXPECT_TRUE( editor->getDocument().getText() == String( "return 0;" ) );
	EXPECT_TRUE( editor->getDocument().hasUndo() );
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::SetTextSelection, "0:6" } ) );
	EXPECT_EQ( manager->getNodeInfo( ref ).text.selectionEnd, 6 );

	manager->onNativeClientObserved();
	manager->clearPendingEvents();
	editor->getDocument().textInput( "x" );
	bool valueChanged = false;
	for ( const auto& event : manager->getPendingEvents() )
		valueChanged |= event.ref == ref && event.type == AccessibilityEvent::ValueChanged;
	EXPECT_TRUE( valueChanged );

	editor->setLocked( true );
	info = manager->getNodeInfo( ref );
	EXPECT_TRUE( ( static_cast<Uint64>( info.states ) &
				   static_cast<Uint64>( AccessibilityState::ReadOnly ) ) != 0 );
	EXPECT_FALSE( info.actions & accessibilityActionMask( AccessibilityAction::SetText ) );
}

UTEST( Accessibility, TooltipNamesIconOnlyControls ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* iconButton = UIPushButton::New();
	iconButton->setParent( scene->getRoot() );
	iconButton->setTooltipText( "Save" );
	auto iconRef = manager->getNodeRef( iconButton );
	EXPECT_TRUE( manager->getNodeInfo( iconRef ).name == String( "Save" ) );
	EXPECT_TRUE( manager->getNodeInfo( iconRef ).description.empty() );

	auto* textButton = UIPushButton::New();
	textButton->setParent( scene->getRoot() );
	textButton->setText( "Build" );
	textButton->setTooltipText( "Builds the project" );
	auto textRef = manager->getNodeRef( textButton );
	EXPECT_TRUE( manager->getNodeInfo( textRef ).name == String( "Build" ) );
	EXPECT_TRUE( manager->getNodeInfo( textRef ).description == String( "Builds the project" ) );

	manager->onNativeClientObserved();
	manager->clearPendingEvents();
	iconButton->setTooltipText( "Save all" );
	iconButton->setTooltipText( "Save all" );
	size_t nameChanges = 0;
	for ( const auto& event : manager->getPendingEvents() )
		nameChanges += event.ref == iconRef && event.type == AccessibilityEvent::NameChanged;
	EXPECT_EQ( nameChanges, 1u );
}

UTEST( Accessibility, LabelledByAndDescribedByResolveFromTheScene ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* label = UITextView::New();
	label->setParent( scene->getRoot() );
	label->setId( "user-label" );
	label->setText( "User name" );
	auto* hint = UITextView::New();
	hint->setParent( scene->getRoot() );
	hint->setId( "user-hint" );
	hint->setText( "Your login" );
	auto* input = UITextInput::New();
	input->setParent( scene->getRoot() );
	input->applyProperty( CSS::StyleSheetProperty( "aria-labelledby", "user-label" ) );
	input->applyProperty( CSS::StyleSheetProperty( "aria-describedby", "user-hint" ) );
	auto ref = manager->getNodeRef( input );
	EXPECT_TRUE( manager->getNodeInfo( ref ).name == String( "User name" ) );
	EXPECT_TRUE( manager->getNodeInfo( ref ).description == String( "Your login" ) );
	// A missing target falls back to the widget's own name.
	input->setAccessibilityLabelledBy( "missing" );
	input->setAccessibilityLabel( "Login" );
	EXPECT_TRUE( manager->getNodeInfo( ref ).name == String( "Login" ) );
	// Mutual references cannot recurse.
	label->setAccessibilityLabelledBy( "loop-input" );
	input->setId( "loop-input" );
	input->setAccessibilityLabelledBy( "user-label" );
	EXPECT_TRUE( manager->getNodeInfo( ref ).name == String( "User name" ) );
}

UTEST( Accessibility, AnnouncementsAndLiveRegionsCoalescePerFrame ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	// Dormant: nothing is queued without a client.
	scene->announceForAccessibility( "Build finished" );
	EXPECT_EQ( manager->getPendingAnnouncements().size(), 0u );

	manager->onNativeClientObserved();
	scene->announceForAccessibility( "Build finished" );
	scene->announceForAccessibility( "" );
	scene->announceForAccessibility( "Ignored", AccessibilityLive::Off );
	ASSERT_EQ( manager->getPendingAnnouncements().size(), 1u );
	EXPECT_TRUE( manager->getPendingAnnouncements()[0].message == String( "Build finished" ) );
	manager->clearPendingEvents();

	auto* status = UILinearLayout::NewVertical();
	status->setParent( scene->getRoot() );
	status->applyProperty( CSS::StyleSheetProperty( "aria-live", "assertive" ) );
	auto* text = UITextView::New();
	text->setParent( status );
	text->setText( "Indexing 1%" );
	text->setText( "Indexing 2%" );
	ASSERT_EQ( manager->getPendingAnnouncements().size(), 1u );
	EXPECT_TRUE( manager->getPendingAnnouncements()[0].message == String( "Indexing 2%" ) );
	EXPECT_EQ( manager->getPendingAnnouncements()[0].priority, AccessibilityLive::Assertive );

	// Widgets outside a live region stay silent.
	manager->clearPendingEvents();
	auto* plain = UITextView::New();
	plain->setParent( scene->getRoot() );
	plain->setText( "Not live" );
	EXPECT_EQ( manager->getPendingAnnouncements().size(), 0u );

	// Content hidden from accessibility stays silent, whether the hiding is on the changed
	// widget or on an ancestor of the live region.
	auto* hiddenText = UITextView::New();
	hiddenText->setParent( status );
	hiddenText->applyProperty( CSS::StyleSheetProperty( "aria-hidden", "true" ) );
	hiddenText->setText( "Hidden detail" );
	EXPECT_EQ( manager->getPendingAnnouncements().size(), 0u );
	auto* hiddenHost = UILinearLayout::NewVertical();
	hiddenHost->setParent( scene->getRoot() );
	hiddenHost->applyProperty( CSS::StyleSheetProperty( "aria-hidden", "true" ) );
	status->setParent( hiddenHost );
	manager->clearPendingEvents();
	text->setText( "Indexing 3%" );
	EXPECT_EQ( manager->getPendingAnnouncements().size(), 0u );
}

UTEST( Accessibility, MenuItemExposesItsShortcut ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* menu = UIPopUpMenu::New();
	menu->setParent( scene->getRoot() );
	auto* save = menu->add( "Save", {}, "ctrl+shift+s" );
	auto* plain = menu->add( "About" );
	auto info = manager->getNodeInfo( manager->getNodeRef( save ) );
	EXPECT_FALSE( info.shortcut.empty() );
	EXPECT_TRUE( String::toLower( info.shortcut.key ) == "s" );
	EXPECT_EQ( info.shortcut.modifiers,
			   AccessibilityShortcut::Control | AccessibilityShortcut::Shift );
	EXPECT_TRUE( manager->getNodeInfo( manager->getNodeRef( plain ) ).shortcut.empty() );
}

UTEST( Accessibility, ScrollToBringsScrollViewContentIntoView ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* scrollView = UIScrollView::New();
	scrollView->setParent( scene->getRoot() );
	scrollView->setPixelsSize( 100, 100 );
	auto* content = UILinearLayout::NewVertical();
	content->setParent( scrollView );
	content->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );
	content->setPixelsSize( 80, 0 );
	UIPushButton* last = nullptr;
	for ( int i = 0; i < 20; ++i ) {
		last = UIPushButton::New();
		last->setParent( content );
		last->setText( "Item " + String::toString( i ) );
		last->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		last->setPixelsSize( 80, 30 );
	}
	scene->update( Time::Zero );
	auto ref = manager->getNodeRef( last );
	auto info = manager->getNodeInfo( ref );
	ASSERT_TRUE( info.actions & accessibilityActionMask( AccessibilityAction::ScrollTo ) );
	const auto viewBounds = scrollView->getWorldBounds();
	EXPECT_FALSE( viewBounds.contains( last->getWorldBounds() ) );
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::ScrollTo, {} } ) );
	EXPECT_GT( scrollView->getVerticalScrollBar()->getValue(), 0.f );
	const auto bounds = last->getWorldBounds();
	EXPECT_GE( bounds.Top, viewBounds.Top - 1.f );
	EXPECT_LE( bounds.Bottom, viewBounds.Bottom + 1.f );
	// Widgets outside any scroll view do not offer the action.
	auto* outside = UIPushButton::New();
	outside->setParent( scene->getRoot() );
	EXPECT_FALSE( manager->getNodeInfo( manager->getNodeRef( outside ) ).actions &
				  accessibilityActionMask( AccessibilityAction::ScrollTo ) );
}

UTEST( Accessibility, AuditReportsUnnamedControlsAndBrokenRelations ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* unnamed = UIPushButton::New();
	unnamed->setParent( scene->getRoot() );
	auto* tooltipNamed = UIPushButton::New();
	tooltipNamed->setParent( scene->getRoot() );
	tooltipNamed->setTooltipText( "Open" );
	auto* broken = UITextInput::New();
	broken->setParent( scene->getRoot() );
	broken->setAccessibilityLabelledBy( "nowhere" );
	auto* hidden = UIPushButton::New();
	hidden->setParent( scene->getRoot() );
	hidden->setAccessibilityHidden( true );

	auto issues = AccessibilityWidgetResolver::audit( scene->getRoot() );
	bool unnamedReported = false;
	bool brokenReported = false;
	for ( const auto& issue : issues ) {
		EXPECT_TRUE( issue.widget != tooltipNamed );
		EXPECT_TRUE( issue.widget != hidden );
		unnamedReported |= issue.widget == unnamed;
		brokenReported |= issue.widget == broken;
	}
	EXPECT_TRUE( unnamedReported );
	EXPECT_TRUE( brokenReported );
}

UTEST( Accessibility, LeafControlsHideTheirImplementationChildren ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* button = UIPushButton::New();
	button->setParent( scene->getRoot() );
	button->setText( "Save" );
	auto buttonRef = manager->getNodeRef( button );
	// The button's text view is its name, not a child label.
	EXPECT_EQ( manager->getChildCount( buttonRef ), 0u );
	EXPECT_TRUE( manager->getNodeInfo( buttonRef ).name == String( "Save" ) );

	auto* menu = UIPopUpMenu::New();
	menu->setParent( scene->getRoot() );
	auto* item = menu->add( "Open", {}, "ctrl+o" );
	auto itemRef = manager->getNodeRef( item );
	EXPECT_EQ( manager->getChildCount( itemRef ), 0u );
	EXPECT_FALSE( manager->getNodeInfo( itemRef ).shortcut.empty() );

	// Changing the inner text reports a name change on the button itself.
	manager->onNativeClientObserved();
	manager->clearPendingEvents();
	button->setText( "Save all" );
	bool buttonRenamed = false;
	for ( const auto& event : manager->getPendingEvents() ) {
		EXPECT_TRUE( event.ref == buttonRef || event.type != AccessibilityEvent::NameChanged );
		buttonRenamed |= event.ref == buttonRef && event.type == AccessibilityEvent::NameChanged;
	}
	EXPECT_TRUE( buttonRenamed );
	EXPECT_TRUE( AccessibilityWidgetResolver::getLeafOwner( button->getTextView() ) == button );

	// Containers still expose their element children.
	auto* group = UILinearLayout::NewVertical();
	group->setParent( scene->getRoot() );
	group->setAccessibilityRole( AccessibilityRole::Group );
	auto* label = UITextView::New();
	label->setParent( group );
	label->setText( "Label" );
	EXPECT_EQ( manager->getChildCount( manager->getNodeRef( group ) ), 1u );
}

UTEST( Accessibility, RangedTextQueriesMatchTheDocument ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* editor = UICodeEditor::New();
	editor->setParent( scene->getRoot() );
	editor->getDocument().textInput( "first\nsecond\nthird" );
	auto ref = manager->getNodeRef( editor );
	const String value = manager->getNodeInfo( ref ).value;
	ASSERT_EQ( manager->getTextLength( ref ), static_cast<Int32>( value.size() ) );
	EXPECT_EQ( manager->getTextLength( ref ), 18 );
	EXPECT_TRUE( manager->getTextRange( ref, 6, 13 ) == String( "second\n" ) );
	EXPECT_TRUE( manager->getTextRange( ref, 13, 99 ) == String( "third" ) );
	EXPECT_TRUE( manager->getTextRange( ref, 4, 4 ).empty() );
	Int32 start = -1;
	Int32 end = -1;
	ASSERT_TRUE( manager->getTextLineBounds( ref, 8, start, end ) );
	EXPECT_EQ( start, 6 );
	EXPECT_EQ( end, 13 );
	// The last line's newline is not part of the exposed text.
	ASSERT_TRUE( manager->getTextLineBounds( ref, 18, start, end ) );
	EXPECT_EQ( start, 13 );
	EXPECT_EQ( end, 18 );

	// Revisions change with the text, including wholesale resets, and only then.
	const auto revision = manager->getTextRevision( ref );
	EXPECT_TRUE( revision.isValid() );
	EXPECT_TRUE( manager->getTextRevision( ref ) == revision );
	editor->getDocument().textInput( "!" );
	const auto edited = manager->getTextRevision( ref );
	EXPECT_TRUE( edited != revision );
	editor->getDocument().reset();
	EXPECT_TRUE( manager->getTextRevision( ref ) != edited );
	EXPECT_EQ( manager->getTextLength( ref ), 0 );

	// Password inputs never expose their text.
	auto* password = UITextInput::New();
	password->setParent( scene->getRoot() );
	password->setText( "secret" );
	password->setMode( UITextInput::TextInputMode::Password );
	auto passwordRef = manager->getNodeRef( password );
	EXPECT_EQ( manager->getTextLength( passwordRef ), 0 );
	EXPECT_TRUE( manager->getTextRange( passwordRef, 0, 6 ).empty() );
	EXPECT_FALSE( manager->getTextRevision( passwordRef ).isValid() );
}

UTEST( Accessibility, DocumentRemovalsExposeTheRemovedTextDuringNotification ) {
	Doc::TextDocument document;
	document.textInput( "hello world" );
	struct Seen {
		String inserted;
		String removed;
	};
	std::vector<Seen> seen;
	class Recorder : public Doc::TextDocument::Client {
	  public:
		Recorder( Doc::TextDocument& document, std::vector<Seen>& seen ) :
			mDocument( document ), mSeen( seen ) {}

		void onDocumentTextChanged( const Doc::DocumentContentChange& change ) override {
			// An edit made from a callback is notified while the outer one is still in progress.
			if ( nestedEdit ) {
				nestedEdit = false;
				mDocument.insert( 0, mDocument.endOfDoc(), "!" );
			}
			mSeen.push_back( { change.text, mDocument.getNotifiedRemovedText() } );
		}

		void onDocumentUndoRedo( const Doc::TextDocument::UndoRedo& ) override {}

		void onDocumentCursorChange( const Doc::TextPosition& ) override {}

		void onDocumentSelectionChange( const Doc::TextRange& ) override {}

		void onDocumentLineCountChange( const size_t&, const size_t& ) override {}

		void onDocumentLineChanged( const Int64& ) override {}

		void onDocumentSaved( Doc::TextDocument* ) override {}

		void onDocumentClosed( Doc::TextDocument* ) override {}

		void onDocumentDirtyOnFileSystem( Doc::TextDocument* ) override {}

		void onDocumentMoved( Doc::TextDocument* ) override {}

		void onDocumentReset( Doc::TextDocument* ) override {}

		Type getTextDocumentClientType() override { return Type::Auxiliary; }

		bool nestedEdit{ false };

	  private:
		Doc::TextDocument& mDocument;
		std::vector<Seen>& mSeen;
	} recorder( document, seen );
	document.registerClient( &recorder );
	document.remove( 0, { { 0, 5 }, { 0, 11 } } );
	ASSERT_EQ( seen.size(), 1u );
	EXPECT_TRUE( seen[0].removed == String( " world" ) );
	EXPECT_TRUE( seen[0].inserted.empty() );
	EXPECT_TRUE( document.getText() == String( "hello" ) );
	// Outside a notification there is nothing to report.
	EXPECT_TRUE( document.getNotifiedRemovedText().empty() );

	// A nested insertion sees no removed text, and the outer removal sees its own afterwards.
	seen.clear();
	recorder.nestedEdit = true;
	document.remove( 0, { { 0, 0 }, { 0, 2 } } );
	document.unregisterClient( &recorder );
	ASSERT_EQ( seen.size(), 2u );
	EXPECT_TRUE( seen[0].inserted == String( "!" ) );
	EXPECT_TRUE( seen[0].removed.empty() );
	EXPECT_TRUE( seen[1].removed == String( "he" ) );
	EXPECT_TRUE( document.getText() == String( "llo!" ) );
}

namespace {

class CustomAccessibilityWidget : public UIWidget {
  public:
	CustomAccessibilityWidget() : UIWidget( "custom-accessibility" ) { setTabFocusable(); }

	AccessibilityRole semanticRole{ AccessibilityRole::Button };
	unsigned presses{};
	bool named{ true };
	bool valued{ true };
	bool advertisePress{ true };
	bool inheritActions{ true };

	AccessibilityRole getAccessibilityRole() const override {
		return resolveAccessibilityRole( semanticRole );
	}

	String getAccessibilityName() const override {
		return named ? String( "Custom control" ) : UIWidget::getAccessibilityName();
	}

	String getAccessibilityDescription() const override { return "Custom description"; }

	String getAccessibilityValue() const override { return valued ? String( "7" ) : String(); }

	AccessibilityRangeInfo getAccessibilityRange() const override {
		return { 0., 10., 1., 2., true };
	}

	AccessibilityState getAccessibilityState() const override {
		return UIWidget::getAccessibilityState() | AccessibilityState::Selected;
	}

	AccessibilityActions getAccessibilityActions() const override {
		return ( inheritActions ? UIWidget::getAccessibilityActions() : 0 ) |
			   ( advertisePress ? accessibilityActionMask( AccessibilityAction::Press ) : 0 );
	}

	bool performAccessibilityAction( const AccessibilityActionRequest& request ) override {
		if ( request.action == AccessibilityAction::Press && advertisePress ) {
			++presses;
			return true;
		}
		return UIWidget::performAccessibilityAction( request );
	}
};

// Inspect the real base member without casting a standard control to a test subclass.
class AccessibilityMetadataAccess : public UIWidget {
  public:
	static bool hasMetadata( const UIWidget* widget ) {
		return ( widget->*&AccessibilityMetadataAccess::mAccessibilityProperties ) != nullptr;
	}
};

/** Records what the manager delivers. While ignoring, it rejects text changes the way a backend
 * does when it has nothing to report them to. */
class RecordingBackend : public AccessibilityBackend {
  public:
	bool ignoring{ false };
	std::vector<AccessibilityTextChange> changes;
	std::vector<String> announcements;

	std::vector<AccessibilityPendingEvent> events;
	bool active{ true };
	bool exactTextChanges{ true };
	std::function<void()> textQuery;

	bool isAvailable() const override { return true; }

	bool hasActiveClients() const override { return active; }

	void onEvent( const AccessibilityPendingEvent& event ) override { events.push_back( event ); }

	bool supportsTextChanges() const override { return exactTextChanges; }

	bool onTextChanged( AccessibilityNodeRef, const AccessibilityTextChange& change ) override {
		if ( ignoring )
			return false;
		changes.push_back( change );
		if ( textQuery )
			textQuery();
		return true;
	}

	void announce( const String& message, AccessibilityLive ) override {
		announcements.push_back( message );
	}
};

bool hasPendingEvent( const AccessibilityManager* manager, AccessibilityNodeRef ref,
					  AccessibilityEvent event ) {
	for ( const auto& pending : manager->getPendingEvents() ) {
		if ( pending.ref == ref && pending.type == event )
			return true;
	}
	return false;
}

} // namespace

UTEST( Accessibility, AsyncDocumentLoadKeepsAccessibilityEventsOnMainThread ) {
	class ThreadRecordingBackend : public RecordingBackend {
	  public:
		size_t workerEvents{ 0 };

		void onEvent( const AccessibilityPendingEvent& event ) override {
			if ( !Engine::isMainThread() ) {
				++workerEvents;
				return;
			}
			RecordingBackend::onEvent( event );
		}
	};

	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<ThreadRecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* editor = UICodeEditor::New();
	editor->getDocument().textInput( "before loading" );
	const auto ref = manager->getNodeRef( editor );
	manager->getTextLength( ref );
	recorder->events.clear();
	recorder->changes.clear();
	manager->clearPendingEvents();

	const std::string slash = FileSystem::getOSSlash();
	const std::string path = Sys::getProcessPath() + "assets" + slash + "textformat" + slash +
							 "english.utf8.crlf.nobom.txt";
	auto pool = ThreadPool::createShared( 1 );
	bool loaded = false;
	ASSERT_TRUE( editor->loadAsyncFromFile(
		path, pool,
		[&]( std::shared_ptr<Doc::TextDocument>, bool success ) { loaded = success; } ) );
	// Join the loader before querying the recording backend, without processing UI completions.
	// A native backend must never receive the worker's intermediate selection/value events.
	pool.reset();
	EXPECT_EQ( 0u, recorder->workerEvents );
	EXPECT_FALSE( loaded );

	Clock clock;
	while ( !loaded && clock.getElapsedTime() < Seconds( 5 ) ) {
		scene->update( Milliseconds( 1 ) );
		Sys::sleep( Milliseconds( 1 ) );
	}
	EXPECT_TRUE( loaded );
	ASSERT_FALSE( recorder->changes.empty() );
	EXPECT_TRUE( recorder->changes.back().isWholeText() );
	bool valueChanged = false;
	for ( const auto& event : recorder->events ) {
		if ( event.ref == ref && event.type == AccessibilityEvent::ValueChanged )
			valueChanged = true;
	}
	EXPECT_TRUE( valueChanged );
}

UTEST( Accessibility, CustomWidgetsExposeVirtualSemanticsAndActions ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* custom = eeNew( CustomAccessibilityWidget, () );
	auto* manager = app.getUI()->getAccessibilityManager();
	const auto ref = manager->getNodeRef( custom );
	const auto info = manager->getNodeInfo( ref );
	EXPECT_FALSE( custom->isType( UI_TYPE_PUSHBUTTON ) );
	EXPECT_EQ( info.role, AccessibilityRole::Button );
	EXPECT_TRUE( info.name == String( "Custom control" ) );
	EXPECT_TRUE( info.description == String( "Custom description" ) );
	EXPECT_TRUE( info.value == String( "7" ) );
	EXPECT_TRUE( info.range.valid );
	EXPECT_EQ( info.range.minimum, 0. );
	EXPECT_EQ( info.range.maximum, 10. );
	EXPECT_EQ( info.range.smallChange, 1. );
	EXPECT_EQ( info.range.largeChange, 2. );
	EXPECT_EQ( info.states, custom->getAccessibilityState() );
	EXPECT_EQ( info.actions, custom->getAccessibilityActions() );
	EXPECT_FALSE( info.text.valid );
	EXPECT_EQ( manager->getNodeRole( ref ), info.role );
	EXPECT_EQ( manager->getNodeState( ref ), info.states );
	EXPECT_TRUE( manager->getNodeInfo( ref, false ).value.empty() );
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::Press, {} } ) );
	EXPECT_EQ( custom->presses, 1u );
	// The override advertises Press, but retains default Focus and its action implementation.
	EXPECT_TRUE( manager->performAction( ref, { AccessibilityAction::Focus, {} } ) );
	EXPECT_TRUE( manager->getKeyboardFocusedNode() == ref );
	custom->inheritActions = false;
	EXPECT_EQ( manager->getNodeInfo( ref ).actions,
			   accessibilityActionMask( AccessibilityAction::Press ) );
	EXPECT_FALSE( manager->performAction( ref, { AccessibilityAction::Focus, {} } ) );
	custom->inheritActions = true;
	custom->advertisePress = false;
	EXPECT_FALSE( manager->getNodeInfo( ref ).actions &
				  accessibilityActionMask( AccessibilityAction::Press ) );
	EXPECT_FALSE( manager->performAction( ref, { AccessibilityAction::Press, {} } ) );
	EXPECT_EQ( custom->presses, 1u );
	custom->advertisePress = true;
	custom->setEnabled( false );
	EXPECT_FALSE( manager->performAction( ref, { AccessibilityAction::Press, {} } ) );
	EXPECT_EQ( custom->presses, 1u );
	EXPECT_EQ( manager->getNodeState( ref ), custom->getAccessibilityState() );

	EXPECT_TRUE( AccessibilityWidgetResolver::audit( custom ).empty() );
	custom->named = false;
	custom->valued = false;
	EXPECT_EQ( AccessibilityWidgetResolver::audit( custom ).size(), 1u );
	custom->named = true;
	EXPECT_TRUE( AccessibilityWidgetResolver::audit( custom ).empty() );
	custom->named = false;
	custom->valued = true;
	EXPECT_TRUE( AccessibilityWidgetResolver::audit( custom ).empty() );
}

UTEST( Accessibility, RelationTargetsUseCustomNamesWithoutFollowingRelationChains ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* custom = eeNew( CustomAccessibilityWidget, () );
	custom->setId( "custom-name" );
	auto* linked = UITextView::New();
	linked->setId( "linked-name" );
	linked->setText( "Linked name" );
	// Both a relation chain and a cycle must retain the existing one-hop naming rule.
	custom->setAccessibilityLabelledBy( linked->getId() );
	linked->setAccessibilityLabelledBy( custom->getId() );
	auto* input = UITextInput::New();
	input->setAccessibilityLabelledBy( custom->getId() );
	input->setAccessibilityDescribedBy( custom->getId() );
	auto* manager = app.getUI()->getAccessibilityManager();
	const auto ref = manager->getNodeRef( input );
	auto info = manager->getNodeInfo( ref );
	EXPECT_TRUE( info.name == String( "Custom control" ) );
	EXPECT_TRUE( info.description == String( "Custom control" ) );

	custom->named = false;
	custom->setAccessibilityLabel( "Own name" );
	EXPECT_TRUE( custom->getAccessibilityName() == String( "Linked name" ) );
	info = manager->getNodeInfo( ref );
	EXPECT_TRUE( info.name == String( "Own name" ) );
	EXPECT_TRUE( info.description == String( "Own name" ) );
	EXPECT_TRUE( custom->getAccessibilityName() == String( "Linked name" ) );
}

UTEST( Accessibility, CustomLeafRolesProjectHierarchyFocusAndEvents ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* custom = eeNew( CustomAccessibilityWidget, () );
	custom->setPixelsPosition( { 20, 20 } );
	custom->setPixelsSize( { 120, 80 } );
	auto* child = UIPushButton::New();
	child->setParent( custom );
	child->setPixelsSize( { 30, 20 } );
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	const auto ref = manager->getNodeRef( custom );
	EXPECT_EQ( manager->getChildCount( ref ), 0u );
	EXPECT_TRUE( manager->getChildren( ref ).empty() );
	EXPECT_EQ( AccessibilityWidgetResolver::getLeafOwner( child ), custom );
	EXPECT_EQ(
		AccessibilityWidgetResolver::getEventTarget( child, AccessibilityEvent::NameChanged ),
		custom );
	EXPECT_TRUE( AccessibilityWidgetResolver::audit( custom ).empty() );
	child->setFocus();
	EXPECT_TRUE( manager->getKeyboardFocusedNode() == ref );
	EXPECT_TRUE( static_cast<Uint64>( manager->getNodeState( ref ) ) &
				 static_cast<Uint64>( AccessibilityState::Focused ) );
	const auto bounds = child->getWorldBounds();
	EXPECT_TRUE( manager->hitTest( { ( bounds.Left + bounds.Right ) / 2,
									 ( bounds.Top + bounds.Bottom ) / 2 } ) == ref );
	manager->clearPendingEvents();
	child->setText( "Implementation text" );
	EXPECT_TRUE( hasPendingEvent( manager, ref, AccessibilityEvent::NameChanged ) );
}

UTEST( Accessibility, CustomContainerRolesPreserveSemanticChildren ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* custom = eeNew( CustomAccessibilityWidget, () );
	custom->semanticRole = AccessibilityRole::Group;
	auto* child = UIPushButton::New();
	child->setText( "Child" );
	child->setParent( custom );
	auto* manager = app.getUI()->getAccessibilityManager();
	const auto ref = manager->getNodeRef( custom );
	const auto childRef = manager->getNodeRef( child );
	EXPECT_EQ( manager->getNodeRole( ref ), AccessibilityRole::Group );
	EXPECT_EQ( manager->getChildCount( ref ), 1u );
	EXPECT_TRUE( manager->getChild( ref, 0 ) == childRef );
	EXPECT_TRUE( manager->getParent( childRef ) == ref );
	EXPECT_EQ( AccessibilityWidgetResolver::getLeafOwner( child ), nullptr );
	child->setFocus();
	EXPECT_TRUE( manager->getKeyboardFocusedNode() == childRef );
	EXPECT_FALSE( static_cast<Uint64>( manager->getNodeState( ref ) ) &
				  static_cast<Uint64>( AccessibilityState::Focused ) );
}

UTEST( Accessibility, CustomWidgetConstructionKeepsAccessibilityDormant ) {
	for ( auto policy : { AccessibilityPolicy::Disabled, AccessibilityPolicy::Auto } ) {
		auto settings = accessibilityTestSettings();
		settings.accessibilityPolicy = policy;
		UIApplication app( accessibilityTestWindow(), settings );
		ASSERT_NE( app.getUI(), nullptr );
		const auto* scene = app.getUI();
		ASSERT_EQ( scene->getAccessibilityManager(), nullptr );
		const UIWidget* widgets[] = { eeNew( CustomAccessibilityWidget, () ), UIWidget::New(),
									  UIPushButton::New(), UISpinBox::New(), UITextInput::New() };
		for ( auto* widget : widgets )
			EXPECT_FALSE( AccessibilityMetadataAccess::hasMetadata( widget ) );
		EXPECT_EQ( scene->getAccessibilityManager(), nullptr );
		EXPECT_FALSE( scene->hasActiveAccessibilityClients() );
		EXPECT_FALSE( Accessibility::isActive() );
	}
}

UTEST( Accessibility, DirectionChangesPreserveSemanticIdentityAndGeometry ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* row = UILinearLayout::NewHorizontal();
	row->setAccessibilityRole( AccessibilityRole::Group );
	row->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	row->setPixelsSize( 280, 60 );
	row->setParent( scene->getRoot() );
	auto* button = UIPushButton::New();
	button->setText( "Save" );
	button->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	button->setPixelsSize( 60, 40 );
	button->setParent( row );
	auto* checkbox = UICheckBox::New();
	checkbox->setText( "Autosave" );
	checkbox->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	checkbox->setPixelsSize( 80, 40 );
	checkbox->setParent( row );
	checkbox->setChecked( true );
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	button->setFocus();
	scene->update( Time::Zero );
	row->updateLayout();
	const auto rowRef = manager->getNodeRef( row );
	const auto buttonRef = manager->getNodeRef( button );
	const auto checkboxRef = manager->getNodeRef( checkbox );
	const auto children = manager->getChildren( rowRef );
	const auto buttonInfo = manager->getNodeInfo( buttonRef );
	const auto checkboxInfo = manager->getNodeInfo( checkboxRef );
	const auto firstBounds = buttonInfo.bounds;
	EXPECT_LT( firstBounds.Left, checkboxInfo.bounds.Left );
	for ( auto direction : { UIDirection::RightToLeft, UIDirection::LeftToRight } ) {
		recorder->events.clear();
		scene->setDirection( direction );
		scene->update( Time::Zero );
		row->updateLayout();
		EXPECT_TRUE( manager->isValid( buttonRef ) && manager->isValid( checkboxRef ) );
		EXPECT_TRUE( manager->getNodeRef( button ) == buttonRef );
		EXPECT_TRUE( manager->getNodeRef( checkbox ) == checkboxRef );
		EXPECT_TRUE( manager->getParent( buttonRef ) == rowRef );
		EXPECT_TRUE( manager->getChildren( rowRef ) == children );
		EXPECT_TRUE( manager->getKeyboardFocusedNode() == buttonRef );
		const auto currentButton = manager->getNodeInfo( buttonRef );
		const auto currentCheckbox = manager->getNodeInfo( checkboxRef );
		EXPECT_EQ( currentButton.role, buttonInfo.role );
		EXPECT_TRUE( currentButton.name == buttonInfo.name );
		EXPECT_EQ( currentButton.states, buttonInfo.states );
		EXPECT_EQ( currentButton.actions, buttonInfo.actions );
		EXPECT_EQ( currentCheckbox.role, checkboxInfo.role );
		EXPECT_TRUE( currentCheckbox.name == checkboxInfo.name );
		EXPECT_EQ( currentCheckbox.states, checkboxInfo.states );
		EXPECT_EQ( currentCheckbox.actions, checkboxInfo.actions );
		EXPECT_TRUE( currentButton.bounds == button->getWorldBounds() );
		EXPECT_TRUE( currentCheckbox.bounds == checkbox->getWorldBounds() );
		if ( direction == UIDirection::RightToLeft ) {
			EXPECT_GT( currentButton.bounds.Left, currentCheckbox.bounds.Left );
		} else {
			EXPECT_TRUE( currentButton.bounds == firstBounds );
		}
		for ( const auto& event : recorder->events ) {
			EXPECT_TRUE( event.type != AccessibilityEvent::Created &&
						 event.type != AccessibilityEvent::Destroyed &&
						 event.type != AccessibilityEvent::ChildrenChanged &&
						 event.type != AccessibilityEvent::ModelChanged );
		}
	}
}

UTEST( Accessibility, DirectedReparentingPreservesFocusSelectionAndEventOrder ) {
	class IndexedGroup : public UIWidget {
	  public:
		IndexedGroup() : UIWidget( "widget" ) {}

		using Node::childAddAt;
	};

	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* ltr = eeNew( IndexedGroup, () );
	ltr->setAccessibilityRole( AccessibilityRole::Group );
	ltr->setDirection( UIDirection::LeftToRight );
	auto* rtl = eeNew( IndexedGroup, () );
	rtl->setAccessibilityRole( AccessibilityRole::Group );
	rtl->setDirection( UIDirection::RightToLeft );
	auto* bridge = Node::New();
	bridge->setParent( ltr );
	auto* button = UISelectButton::New();
	button->setText( "Selected control" );
	button->setParent( ltr );
	button->select();
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	button->setFocus();
	const auto ref = manager->getNodeRef( button );
	const auto ltrRef = manager->getNodeRef( ltr );
	const auto rtlRef = manager->getNodeRef( rtl );
	const auto info = manager->getNodeInfo( ref );
	const auto move = [&]( Node* node, Node* destination, IndexedGroup* semanticParent,
						   UIDirection direction, bool indexed = false ) {
		const auto oldParent = manager->getParent( ref );
		// Prime both children caches so a missed event cannot be hidden by a fresh traversal.
		manager->getChildren( ltrRef );
		manager->getChildren( rtlRef );
		recorder->events.clear();
		if ( indexed ) {
			semanticParent->childAddAt( node, 0 );
		} else {
			node->setParent( destination );
		}
		EXPECT_EQ( button->getDirection(), direction );
		EXPECT_TRUE( manager->isValid( ref ) );
		EXPECT_TRUE( manager->getNodeRef( button ) == ref );
		const auto newParent = manager->getNodeRef( semanticParent );
		EXPECT_TRUE( manager->getParent( ref ) == newParent );
		EXPECT_EQ( manager->getChildCount( oldParent ), 0u );
		EXPECT_EQ( manager->getChildCount( newParent ), 1u );
		EXPECT_TRUE( manager->getChild( newParent, 0 ) == ref );
		EXPECT_TRUE( manager->getKeyboardFocusedNode() == ref );
		EXPECT_TRUE( button->isSelected() );
		const auto movedInfo = manager->getNodeInfo( ref );
		EXPECT_EQ( movedInfo.role, info.role );
		EXPECT_TRUE( movedInfo.name == info.name );
		EXPECT_EQ( movedInfo.states, info.states );
		EXPECT_EQ( movedInfo.actions, info.actions );
		SmallVector<AccessibilityPendingEvent, 2> structural;
		for ( const auto& event : recorder->events ) {
			if ( event.type == AccessibilityEvent::Created ||
				 event.type == AccessibilityEvent::Destroyed ) {
				structural.push_back( event );
			}
		}
		ASSERT_EQ( structural.size(), 2u );
		EXPECT_EQ( structural[0].type, AccessibilityEvent::Destroyed );
		EXPECT_TRUE( structural[0].ref == oldParent && structural[0].related == ref );
		EXPECT_EQ( structural[0].index, 0 );
		EXPECT_EQ( structural[1].type, AccessibilityEvent::Created );
		EXPECT_TRUE( structural[1].ref == newParent && structural[1].related == ref );
		EXPECT_EQ( structural[1].index, 0 );
	};
	move( button, rtl, rtl, UIDirection::RightToLeft );
	move( button, bridge, ltr, UIDirection::LeftToRight );
	// Moving a transparent plain-node subtree must notify for its semantic roots too.
	move( bridge, rtl, rtl, UIDirection::RightToLeft );
	move( bridge, ltr, ltr, UIDirection::LeftToRight );
	move( bridge, rtl, rtl, UIDirection::RightToLeft, true );
	move( bridge, ltr, ltr, UIDirection::LeftToRight, true );
}

UTEST( Accessibility, HitTestingFollowsMirroredLayoutGeometry ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* row = UILinearLayout::NewHorizontal();
	row->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	row->setPixelsSize( 280, 60 );
	auto* first = UIPushButton::New();
	first->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	first->setPixelsSize( 140, 40 );
	first->setParent( row );
	auto* second = UIPushButton::New();
	second->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	second->setPixelsSize( 140, 40 );
	second->setParent( row );
	auto* manager = scene->getAccessibilityManager();
	manager->setBackend( std::make_unique<RecordingBackend>() );
	manager->onNativeClientObserved();
	scene->update( Time::Zero );
	row->updateLayout();
	const auto firstRef = manager->getNodeRef( first );
	const auto secondRef = manager->getNodeRef( second );
	const auto leftPoint = first->getWorldBounds().getCenter();
	const auto rightPoint = second->getWorldBounds().getCenter();
	EXPECT_TRUE( manager->hitTest( leftPoint ) == firstRef );
	EXPECT_TRUE( manager->hitTest( rightPoint ) == secondRef );
	scene->setDirection( UIDirection::RightToLeft );
	scene->update( Time::Zero );
	row->updateLayout();
	EXPECT_TRUE( manager->hitTest( leftPoint ) == secondRef );
	EXPECT_TRUE( manager->hitTest( rightPoint ) == firstRef );
	scene->setDirection( UIDirection::LeftToRight );
	scene->update( Time::Zero );
	row->updateLayout();
	EXPECT_TRUE( manager->hitTest( leftPoint ) == firstRef );
	EXPECT_TRUE( manager->hitTest( rightPoint ) == secondRef );
}

UTEST( Accessibility, BackendsWithoutTextChangesSkipEditRecords ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	recorder->exactTextChanges = false;
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* input = UITextInput::New();
	input->setParent( app.getUI()->getRoot() );
	input->setText( "hello" );
	manager->update();
	recorder->changes.clear();
	recorder->events.clear();
	for ( int i = 0; i < 6; ++i )
		input->getDocument().textInput( "!" );
	EXPECT_TRUE( recorder->changes.empty() );
	EXPECT_FALSE( recorder->events.empty() );
	// Opting in later still has the full exact-edit budget.
	recorder->exactTextChanges = true;
	for ( int i = 0; i < 4; ++i )
		input->getDocument().textInput( "!" );
	ASSERT_EQ( recorder->changes.size(), 4u );
	for ( const auto& change : recorder->changes )
		EXPECT_FALSE( change.isWholeText() );
}

UTEST( Accessibility, PolicyChangesWaitUntilNativeDispatchCompletes ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	manager->setBackend( std::make_unique<RecordingBackend>() );
	auto* button = UIPushButton::New();
	button->setParent( scene->getRoot() );
	button->onClick( [scene, manager, utest_result]( auto ) {
		scene->setAccessibilityPolicy( AccessibilityPolicy::Enabled );
		// A callback can re-enter update without destroying the ongoing native action.
		scene->update( Time::Zero );
		EXPECT_TRUE( scene->getAccessibilityManager() == manager );
		// The last request wins, including a request to return to the current policy.
		scene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
	} );
	EXPECT_TRUE(
		manager->performAction( manager->getNodeRef( button ), { AccessibilityAction::Press } ) );
	EXPECT_TRUE( manager->isBackendAvailable() );
	scene->update( Time::Zero );
	EXPECT_EQ( scene->getAccessibilityPolicy(), AccessibilityPolicy::Disabled );
	EXPECT_TRUE( scene->getAccessibilityManager() == manager );
	{
		AccessibilityManager::ScopedDispatch dispatch( *manager );
		scene->setAccessibilityPolicy( AccessibilityPolicy::Enabled );
	}
	// An immediate request also supersedes a deferred change when it keeps the current policy.
	scene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
	scene->update( Time::Zero );
	EXPECT_TRUE( scene->getAccessibilityManager() == manager );
	// A real change is applied after dispatch; there is no in-call backend teardown.
	{
		AccessibilityManager::ScopedDispatch dispatch( *manager );
		scene->setAccessibilityPolicy( AccessibilityPolicy::Enabled );
		EXPECT_TRUE( scene->getAccessibilityManager() == manager );
	}
	scene->update( Time::Zero );
	EXPECT_EQ( scene->getAccessibilityPolicy(), AccessibilityPolicy::Enabled );
	// Disable immediately outside native dispatch to avoid starting a real backend in the fixture.
	scene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
}

UTEST( Accessibility, PolicyChangesDuringBackendUpdateAreDeferred ) {
	bool destroyed = false;
	bool completed = false;
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	scene->setAccessibilityPolicy( AccessibilityPolicy::Enabled );
	auto* manager = scene->getAccessibilityManager();
	class PolicyBackend : public RecordingBackend {
	  public:
		PolicyBackend( UISceneNode* scene, bool& destroyed, bool& completed ) :
			scene( scene ), destroyed( destroyed ), completed( completed ) {}

		~PolicyBackend() override { destroyed = true; }

		void update() override {
			scene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
			// Recursively updating a scene must not dispatch this backend again.
			scene->update( Time::Zero );
			completed = !destroyed;
		}

	  private:
		UISceneNode* scene;
		bool& destroyed;
		bool& completed;
	};
	manager->setBackend( std::make_unique<PolicyBackend>( scene, destroyed, completed ) );
	scene->update( Time::Zero );
	EXPECT_TRUE( completed );
	EXPECT_FALSE( destroyed );
	EXPECT_EQ( scene->getAccessibilityPolicy(), AccessibilityPolicy::Enabled );
	scene->update( Time::Zero );
	EXPECT_TRUE( destroyed );
	EXPECT_EQ( scene->getAccessibilityPolicy(), AccessibilityPolicy::Disabled );
	EXPECT_TRUE( static_cast<const UISceneNode*>( scene )->getAccessibilityManager() == nullptr );
}

UTEST( Accessibility, HitTestingDescendsExposedContainersButNotLeaves ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* window = UIWidget::New();
	window->setAccessibilityRole( AccessibilityRole::Window );
	window->setParent( scene->getRoot() );
	window->setPixelsSize( 300, 200 );
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	group->setParent( window );
	group->setPixelsSize( 200, 150 );
	auto* button = UIPushButton::New();
	button->setParent( group );
	button->setPixelsPosition( 10, 10 );
	button->setPixelsSize( 80, 30 );
	button->setText( "Hit target" );
	scene->update( Time::Zero );
	EXPECT_TRUE( manager->hitTest( button->getWorldBounds().getCenter() ) ==
				 manager->getNodeRef( button ) );
	EXPECT_TRUE( manager->hitTest( group->getWorldBounds().getCenter() ) ==
				 manager->getNodeRef( group ) );
	button->setAccessibilityHidden( true );
	EXPECT_TRUE( manager->hitTest( button->getWorldBounds().getCenter() ) ==
				 manager->getNodeRef( group ) );
}

UTEST( Accessibility, MovingTransparentSubtreesRefreshesSemanticParents ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	manager->setBackend( std::make_unique<RecordingBackend>() );
	manager->onNativeClientObserved();
	auto* first = UIWidget::New();
	first->setAccessibilityRole( AccessibilityRole::Group );
	first->setParent( scene->getRoot() );
	auto* second = UIWidget::New();
	second->setAccessibilityRole( AccessibilityRole::Group );
	second->setParent( scene->getRoot() );
	auto* layout = UIWidget::New();
	layout->setParent( first );
	auto* inner = UIWidget::New();
	inner->setParent( layout );
	auto* button = UIPushButton::New();
	button->setParent( inner );
	const auto firstRef = manager->getNodeRef( first );
	const auto secondRef = manager->getNodeRef( second );
	const auto buttonRef = manager->getNodeRef( button );
	ASSERT_EQ( manager->getChildren( firstRef ).size(), 1u );
	EXPECT_TRUE( manager->getChildren( secondRef ).empty() );
	manager->clearPendingEvents();
	layout->setParent( second );
	EXPECT_TRUE( manager->getChildren( firstRef ).empty() );
	ASSERT_EQ( manager->getChildren( secondRef ).size(), 1u );
	EXPECT_TRUE( manager->getChild( secondRef, 0 ) == buttonRef );
	EXPECT_TRUE( manager->getParent( buttonRef ) == secondRef );
	bool removed = false, added = false;
	for ( const auto& event : manager->getPendingEvents() ) {
		if ( event.related != buttonRef )
			continue;
		EXPECT_EQ( event.index, 0 );
		removed |= event.ref == firstRef && event.type == AccessibilityEvent::Destroyed;
		added |= event.ref == secondRef && event.type == AccessibilityEvent::Created;
	}
	EXPECT_TRUE( removed );
	EXPECT_TRUE( added );
	// Setting the same parent is a no-op.
	manager->clearPendingEvents();
	layout->setParent( second );
	EXPECT_TRUE( manager->getPendingEvents().empty() );
}

UTEST( Accessibility, AddedChildrenReportTheirSemanticIndex ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	manager->setBackend( std::make_unique<RecordingBackend>() );
	manager->onNativeClientObserved();
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	group->setParent( scene->getRoot() );
	const auto groupRef = manager->getNodeRef( group );
	// Every reported index must match the parent's children after the change.
	const auto expectAddedTo = [&]( AccessibilityNodeRef parentRef, UIWidget* widget,
									Int32 expected ) {
		const auto ref = manager->getNodeRef( widget );
		Int32 reported = -2;
		bool otherStructuralEvents = false;
		for ( const auto& event : manager->getPendingEvents() ) {
			if ( event.type == AccessibilityEvent::Created && event.ref == parentRef &&
				 event.related == ref ) {
				reported = event.index;
			} else if ( event.type == AccessibilityEvent::Created ||
						event.type == AccessibilityEvent::Destroyed ) {
				otherStructuralEvents = true;
			}
		}
		manager->clearPendingEvents();
		return reported == expected && !otherStructuralEvents &&
			   manager->getChild( parentRef, expected ) == ref;
	};
	const auto expectAddedAt = [&]( UIWidget* widget, Int32 expected ) {
		return expectAddedTo( groupRef, widget, expected );
	};
	manager->clearPendingEvents();
	std::vector<UIWidget*> buttons;
	for ( Int32 i = 0; i < 4; ++i ) {
		buttons.push_back( UIPushButton::New() );
		buttons.back()->setParent( group );
		EXPECT_TRUE( expectAddedAt( buttons.back(), i ) );
	}
	// A hidden sibling between appends shifts the next index.
	buttons[1]->setAccessibilityHidden( true );
	manager->clearPendingEvents();
	auto* afterHidden = UIPushButton::New();
	afterHidden->setParent( group );
	EXPECT_TRUE( expectAddedAt( afterHidden, 3 ) );
	// An unexposed node between appends contributes no index.
	auto* spacer = UIWidget::New();
	spacer->setParent( group );
	manager->clearPendingEvents();
	auto* afterSpacer = UIPushButton::New();
	afterSpacer->setParent( group );
	EXPECT_TRUE( expectAddedAt( afterSpacer, 4 ) );
	// Moving the previously appended child resets the next append's index.
	afterSpacer->toBack();
	manager->clearPendingEvents();
	auto* afterMove = UIPushButton::New();
	afterMove->setParent( group );
	EXPECT_TRUE( expectAddedAt( afterMove, 5 ) );
	// Removing an earlier sibling shifts the next append.
	auto* holder = UIWidget::New();
	holder->setAccessibilityHidden( true );
	holder->setParent( scene->getRoot() );
	buttons[0]->close();
	scene->update( Time::Zero );
	manager->clearPendingEvents();
	auto* afterRemoval = UIPushButton::New();
	afterRemoval->setParent( group );
	EXPECT_TRUE( expectAddedAt( afterRemoval, 5 ) );
	// Moving an earlier sibling out of view shifts the next append too.
	buttons[2]->setParent( holder );
	manager->clearPendingEvents();
	auto* afterMoveOut = UIPushButton::New();
	afterMoveOut->setParent( group );
	EXPECT_TRUE( expectAddedAt( afterMoveOut, 5 ) );
	// Widgets are usually labelled while still under the scene root, then moved into a layout.
	// Labelling an unseen widget registers nothing, and leaving the root announces nothing.
	const auto rootRef = manager->getRoot();
	auto* layout = UILinearLayout::NewVertical();
	layout->setParent( scene->getRoot() );
	const Int32 first = manager->getIndexInParent( groupRef ) + 1;
	manager->clearPendingEvents();
	for ( Int32 i = 0; i < 3; ++i ) {
		auto* button = UIPushButton::New();
		button->setText( "Item" );
		EXPECT_FALSE( manager->findNodeRef( button ).isValid() );
		button->setParent( layout );
		EXPECT_TRUE( expectAddedTo( rootRef, button, first + i ) );
	}
}

UTEST( Accessibility, ReorderedChildrenReportRemovalAndArrival ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	const auto groupRef = manager->getNodeRef( group );
	UIWidget* buttons[3];
	for ( auto& button : buttons ) {
		button = UIPushButton::New();
		button->setParent( group );
	}
	const auto expectMove = [&]( UIWidget* widget, Int32 oldIndex, Int32 newIndex ) {
		const auto ref = manager->findNodeRef( widget );
		const auto& events = manager->getPendingEvents();
		const bool correct =
			events.size() == 2 && events[0].ref == groupRef && events[0].related == ref &&
			events[0].index == oldIndex && events[0].type == AccessibilityEvent::Destroyed &&
			events[1].ref == groupRef && events[1].related == ref && events[1].index == newIndex &&
			events[1].type == AccessibilityEvent::Created;
		manager->clearPendingEvents();
		return correct && manager->getChild( groupRef, newIndex ) == ref;
	};
	manager->clearPendingEvents();
	buttons[0]->toFront();
	EXPECT_TRUE( expectMove( buttons[0], 0, 2 ) );
	buttons[0]->toBack();
	EXPECT_TRUE( expectMove( buttons[0], 2, 0 ) );
	buttons[0]->toPosition( 2 );
	EXPECT_TRUE( expectMove( buttons[0], 0, 2 ) );
	// No-op moves, including an out-of-range append of the last child, stay silent.
	buttons[0]->toPosition( 2 );
	buttons[0]->toPosition( 100 );
	buttons[1]->toPosition( 0 );
	buttons[2]->toPosition( 1 );
	buttons[0]->toFront();
	buttons[1]->toBack();
	buttons[0]->setParent( group );
	EXPECT_TRUE( manager->getPendingEvents().empty() );
	auto* destination = UIWidget::New();
	destination->setAccessibilityRole( AccessibilityRole::Group );
	const auto destinationRef = manager->getNodeRef( destination );
	manager->clearPendingEvents();
	buttons[0]->setParent( destination );
	const auto& reparented = manager->getPendingEvents();
	ASSERT_EQ( reparented.size(), 2u );
	EXPECT_TRUE( reparented[0].ref == groupRef );
	EXPECT_TRUE( reparented[1].ref == destinationRef );
	EXPECT_EQ( reparented[0].type, AccessibilityEvent::Destroyed );
	EXPECT_EQ( reparented[1].type, AccessibilityEvent::Created );
	// A transparent subtree reports each semantic root at its old and new index.
	auto* layout = UILinearLayout::NewVertical();
	layout->setParent( group );
	UIWidget* nested[2];
	for ( auto& button : nested ) {
		button = UIPushButton::New();
		button->setParent( layout );
	}
	manager->clearPendingEvents();
	layout->toBack();
	const auto& moved = manager->getPendingEvents();
	ASSERT_EQ( moved.size(), 4u );
	for ( Int32 i = 0; i < 2; ++i ) {
		const auto ref = manager->findNodeRef( nested[i] );
		EXPECT_TRUE( moved[i].ref == groupRef && moved[i].related == ref );
		EXPECT_EQ( moved[i].type, AccessibilityEvent::Destroyed );
		EXPECT_EQ( moved[i].index, 2 + i );
		EXPECT_TRUE( moved[2 + i].ref == groupRef && moved[2 + i].related == ref );
		EXPECT_EQ( moved[2 + i].type, AccessibilityEvent::Created );
		EXPECT_EQ( moved[2 + i].index, i );
	}
	manager->clearPendingEvents();
	// Even previously queried widgets remain silent when no client is attached.
	recorder->active = false;
	app.getUI()->update( Time::Zero );
	layout->toFront();
	EXPECT_TRUE( manager->getPendingEvents().empty() );
}

UTEST( Accessibility, IndexedReparentingReportsOnlyTheFinalArrival ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	// Tab construction can expose it through child-creation events when a client is active.
	// Construct this one before activation so it genuinely has no identity at insertion time.
	auto* freshTab = UITab::New();
	freshTab->setOwnedWidget( UIWidget::New() );
	auto* manager = app.getUI()->getAccessibilityManager();
	manager->setBackend( std::make_unique<RecordingBackend>() );
	manager->onNativeClientObserved();
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	const auto groupRef = manager->getNodeRef( group );
	const auto expectInsertion = [&]( UIWidget* widget, AccessibilityNodeRef destination,
									  Int32 index, bool wasExposed ) {
		const auto ref = manager->findNodeRef( widget );
		SmallVector<AccessibilityPendingEvent, 4> structural;
		for ( const auto& event : manager->getPendingEvents() ) {
			if ( event.related == ref && ( event.type == AccessibilityEvent::Created ||
										   event.type == AccessibilityEvent::Destroyed ) ) {
				structural.push_back( event );
			}
		}
		const bool correct =
			structural.size() == ( wasExposed ? 2u : 1u ) &&
			( !wasExposed || ( structural[0].type == AccessibilityEvent::Destroyed &&
							   structural[0].ref == groupRef && structural[0].related == ref &&
							   structural[0].index == 0 ) ) &&
			structural.back().type == AccessibilityEvent::Created &&
			structural.back().ref == destination && structural.back().related == ref &&
			structural.back().index == index;
		manager->clearPendingEvents();
		return correct && manager->getChild( destination, index ) == ref;
	};
	auto* menu = UIMenu::New();
	menu->add( "First" );
	menu->add( "Second" );
	menu->add( "Third" );
	const auto menuRef = manager->getNodeRef( menu );
	auto* item = UIMenuItem::New();
	item->setParent( group );
	manager->getNodeRef( item );
	manager->clearPendingEvents();
	menu->insert( item, 1 );
	EXPECT_TRUE( expectInsertion( item, menuRef, 1, true ) );
	auto* freshItem = UIMenuItem::New();
	manager->clearPendingEvents();
	menu->insert( freshItem, 1 );
	EXPECT_TRUE( expectInsertion( freshItem, menuRef, 1, false ) );
	// The old parent's removal callback can change the destination before we link the child.
	auto* callbackItem = UIMenuItem::New();
	callbackItem->setParent( group );
	manager->getNodeRef( callbackItem );
	auto* firstMenuChild = menu->getFirstChild();
	group->on( Event::OnChildCountChanged, [callbackItem, firstMenuChild]( const Event* event ) {
		const auto* change = event->asChildCountChangedEvent();
		if ( change->removed() && change->child() == callbackItem )
			firstMenuChild->toFront();
	} );
	manager->clearPendingEvents();
	menu->insert( callbackItem, 1 );
	EXPECT_TRUE( menu->getLastChild() == firstMenuChild );
	EXPECT_TRUE( expectInsertion( callbackItem, menuRef, 1, true ) );
	// The same rule applies to a genuine sibling move; its callback can reorder siblings too.
	const auto listener =
		menu->on( Event::OnChildCountChanged, [callbackItem, firstMenuChild]( const Event* event ) {
			const auto* change = event->asChildCountChangedEvent();
			if ( change->removed() && change->child() == callbackItem )
				firstMenuChild->toBack();
		} );
	manager->clearPendingEvents();
	callbackItem->toPosition( 3 );
	menu->removeEventListener( listener );
	const auto callbackRef = manager->findNodeRef( callbackItem );
	EXPECT_TRUE( manager->getChild( menuRef, 3 ) == callbackRef );
	int structuralCount = 0;
	for ( const auto& event : manager->getPendingEvents() ) {
		if ( event.related != callbackRef )
			continue;
		if ( event.type == AccessibilityEvent::Destroyed ) {
			++structuralCount;
			EXPECT_EQ( event.index, 1 );
		} else if ( event.type == AccessibilityEvent::Created ) {
			++structuralCount;
			EXPECT_EQ( event.index, 3 );
		}
	}
	EXPECT_EQ( structuralCount, 2 );
	manager->clearPendingEvents();
	// Tabs exercise the other indexed-insertion caller, including its parent-change hooks.
	auto* tabs = UITabWidget::New();
	tabs->add( "First", UIWidget::New() );
	tabs->add( "Second", UIWidget::New() );
	const auto tabsRef = manager->getNodeRef( tabs );
	auto* tab = UITab::New();
	tab->setOwnedWidget( UIWidget::New() );
	tab->setParent( group );
	manager->getNodeRef( tab );
	manager->clearPendingEvents();
	// orderTabs() also reorders existing siblings; inspect only the inserted tab's events.
	tabs->insertTab( tab, 0 );
	EXPECT_TRUE( expectInsertion( tab, tabsRef, 0, true ) );
	auto* freshTabs = UITabWidget::New();
	freshTabs->add( "First", UIWidget::New() );
	freshTabs->add( "Second", UIWidget::New() );
	const auto freshTabsRef = manager->getNodeRef( freshTabs );
	EXPECT_FALSE( manager->findNodeRef( freshTab ).isValid() );
	manager->clearPendingEvents();
	freshTabs->insertTab( freshTab, 0 );
	EXPECT_TRUE( expectInsertion( freshTab, freshTabsRef, 0, false ) );
}

UTEST( Accessibility, ScalarQueriesDoNotTrackUnreadRelations ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	manager->setBackend( std::make_unique<RecordingBackend>() );
	manager->onNativeClientObserved();
	auto* label = UITextView::New();
	label->setId( "scalar-query-label" );
	label->setText( "Before" );
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	group->setAccessibilityLabelledBy( label->getId() );
	const auto ref = manager->getNodeRef( group );
	manager->clearPendingEvents();
	EXPECT_EQ( manager->getNodeRole( ref ), AccessibilityRole::Group );
	EXPECT_EQ( manager->getNodeState( ref ), group->getAccessibilityState() );
	EXPECT_EQ( manager->getNodeRole( {} ), AccessibilityRole::None );
	EXPECT_EQ( manager->getNodeState( {} ), AccessibilityState::None );
	EXPECT_FALSE( manager->isRelationTarget( label->getIdHash() ) );
	label->setText( "After scalar query" );
	for ( const auto& event : manager->getPendingEvents() )
		EXPECT_FALSE( event.ref == ref );
	EXPECT_TRUE( manager->getNodeInfo( ref ).name == String( "After scalar query" ) );
	EXPECT_TRUE( manager->isRelationTarget( label->getIdHash() ) );
	manager->clearPendingEvents();
	label->setText( "After metadata query" );
	bool dependentNotified = false;
	for ( const auto& event : manager->getPendingEvents() )
		dependentNotified |= event.ref == ref && event.type == AccessibilityEvent::NameChanged;
	EXPECT_TRUE( dependentNotified );
}

UTEST( Accessibility, RoleExposureChangesNotifyTheSemanticParent ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	manager->setBackend( std::make_unique<RecordingBackend>() );
	manager->onNativeClientObserved();
	const auto root = manager->getRoot();
	auto* layout = UILinearLayout::NewVertical();
	auto* container = UIWidget::New();
	container->setParent( layout );
	auto* button = UIPushButton::New();
	button->setParent( container );
	const auto buttonRef = manager->getNodeRef( button );
	ASSERT_TRUE( manager->getChild( root, 0 ) == buttonRef );
	manager->clearPendingEvents();
	container->setAccessibilityRole( AccessibilityRole::Group );
	EXPECT_TRUE( hasPendingEvent( manager, root, AccessibilityEvent::ChildrenChanged ) );
	const auto containerRef = manager->getNodeRef( container );
	EXPECT_TRUE( manager->getChild( root, 0 ) == containerRef );
	EXPECT_TRUE( manager->getChild( containerRef, 0 ) == buttonRef );
	manager->clearPendingEvents();
	container->setAccessibilityRole( AccessibilityRole::None );
	EXPECT_TRUE( hasPendingEvent( manager, root, AccessibilityEvent::ChildrenChanged ) );
	EXPECT_TRUE( manager->getChild( root, 0 ) == buttonRef );
	// Exposed-to-exposed changes affect the container's own children, not its membership.
	container->setAccessibilityRole( AccessibilityRole::Group );
	manager->clearPendingEvents();
	container->setAccessibilityRole( AccessibilityRole::Button );
	EXPECT_TRUE( hasPendingEvent( manager, containerRef, AccessibilityEvent::ChildrenChanged ) );
	EXPECT_EQ( manager->getChildCount( containerRef ), 0u );
	// Plain nodes between a widget and its exposed ancestor are transparent: the group whose
	// children change is notified, not the scene root, even through an unexposed widget.
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	auto* plain = UINode::New();
	plain->setParent( group );
	auto* transparent = UIWidget::New();
	transparent->setParent( plain );
	auto* nested = UIWidget::New();
	nested->setParent( transparent );
	auto* nestedButton = UIPushButton::New();
	nestedButton->setParent( nested );
	const auto groupRef = manager->getNodeRef( group );
	ASSERT_TRUE( manager->getChild( groupRef, 0 ) == manager->getNodeRef( nestedButton ) );
	manager->clearPendingEvents();
	nested->setAccessibilityRole( AccessibilityRole::Group );
	EXPECT_TRUE( hasPendingEvent( manager, groupRef, AccessibilityEvent::ChildrenChanged ) );
	EXPECT_FALSE( hasPendingEvent( manager, root, AccessibilityEvent::ChildrenChanged ) );
	EXPECT_TRUE( manager->getChild( groupRef, 0 ) == manager->getNodeRef( nested ) );
}

UTEST( Accessibility, ColumnVisibilityInvalidatesCachedVirtualChildren ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	manager->setBackend( std::make_unique<RecordingBackend>() );
	manager->onNativeClientObserved();
	auto* table = UITableView::New();
	// Use a two-column model so cached cells can disagree with a fresh child count.
	class ColumnsModel : public AccessibilityRowsModel {
	  public:
		size_t columnCount( const ModelIndex& = {} ) const override { return 2; }
	};
	table->setModel( std::make_shared<ColumnsModel>() );
	const auto tableRef = manager->getNodeRef( table );
	const auto row = manager->getChild( tableRef, 0 );
	ASSERT_EQ( manager->getChildren( row ).size(), 2u );
	const auto firstCell = manager->getChild( row, 0 );
	const auto secondCell = manager->getChild( row, 1 );
	manager->clearPendingEvents();
	table->setColumnHidden( 1, true );
	EXPECT_TRUE( hasPendingEvent( manager, tableRef, AccessibilityEvent::ChildrenChanged ) );
	EXPECT_EQ( manager->getChildCount( row ), 1u );
	ASSERT_EQ( manager->getChildren( row ).size(), 1u );
	EXPECT_TRUE( manager->getChild( row, 0 ) == firstCell );
	manager->clearPendingEvents();
	table->setColumnsHidden( { 1 }, false );
	EXPECT_TRUE( hasPendingEvent( manager, tableRef, AccessibilityEvent::ChildrenChanged ) );
	ASSERT_EQ( manager->getChildren( row ).size(), 2u );
	EXPECT_TRUE( manager->getChild( row, 1 ) == secondCell );
	manager->clearPendingEvents();
	table->setColumnHidden( 1, false );
	table->setColumnsHidden( { 0, 1 }, false );
	EXPECT_TRUE( manager->getPendingEvents().empty() );
	// Replacing the visible set also refreshes cached cells, keeping surviving identities.
	table->setColumnsVisible( { 0 } );
	EXPECT_TRUE( hasPendingEvent( manager, tableRef, AccessibilityEvent::ChildrenChanged ) );
	EXPECT_EQ( manager->getChildCount( row ), 1u );
	ASSERT_EQ( manager->getChildren( row ).size(), 1u );
	EXPECT_TRUE( manager->getChild( row, 0 ) == firstCell );
	manager->clearPendingEvents();
	table->setColumnsVisible( { 0, 1 } );
	EXPECT_TRUE( hasPendingEvent( manager, tableRef, AccessibilityEvent::ChildrenChanged ) );
	ASSERT_EQ( manager->getChildren( row ).size(), 2u );
	EXPECT_TRUE( manager->getChild( row, 1 ) == secondCell );
	manager->clearPendingEvents();
	table->setColumnsVisible( { 0, 1 } );
	EXPECT_TRUE( manager->getPendingEvents().empty() );
}

UTEST( Accessibility, TreeExpansionNotifiesOnlyQueriedRowsWhoseStateChanged ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* tree = UITreeView::New();
	auto model = std::make_shared<AccessibilityTreeModel>();
	tree->setModel( model );
	const auto treeRef = manager->getNodeRef( tree );
	const auto row = manager->getChild( treeRef, 0 );
	const auto expectStateChange = [&]( bool expanded ) {
		int stateEvents = 0;
		for ( const auto& event : manager->getPendingEvents() ) {
			if ( event.type == AccessibilityEvent::StateChanged ) {
				EXPECT_TRUE( event.ref == row );
				++stateEvents;
			}
		}
		EXPECT_EQ( stateEvents, 1 );
		EXPECT_EQ( ( static_cast<Uint64>( manager->getNodeState( row ) ) &
					 static_cast<Uint64>( AccessibilityState::Expanded ) ) != 0,
				   expanded );
		EXPECT_TRUE( hasPendingEvent( manager, treeRef, AccessibilityEvent::ChildrenChanged ) );
		manager->clearPendingEvents();
	};
	manager->clearPendingEvents();
	EXPECT_TRUE( manager->performAction( row, { AccessibilityAction::Expand } ) );
	expectStateChange( true );
	EXPECT_TRUE( manager->performAction( row, { AccessibilityAction::Collapse } ) );
	expectStateChange( false );
	// Keyboard/mouse callbacks use onOpenTreeModelIndex; both go through the same invalidation.
	tree->setExpanded( model->index( 0 ), true );
	expectStateChange( true );
	tree->setExpanded( model->index( 0 ), true );
	EXPECT_FALSE( hasPendingEvent( manager, row, AccessibilityEvent::StateChanged ) );
	manager->clearPendingEvents();
	tree->collapseAll();
	expectStateChange( false );
	tree->expandAll();
	expectStateChange( true );
	// Never create row identities just to report expansion while no client is connected.
	recorder->active = false;
	app.getUI()->update( Time::Zero );
	tree->collapseAll();
	EXPECT_TRUE( manager->getPendingEvents().empty() );
	EXPECT_FALSE( manager->isValid( row ) );
}

UTEST( Accessibility, VirtualScalarQueriesSkipModelDisplayData ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	for ( int kind = 0; kind < 3; ++kind ) {
		std::shared_ptr<AccessibilityRowsModel> model;
		Abstract::UIAbstractTableView* view;
		if ( kind == 0 ) {
			view = UIListView::New();
			model = std::make_shared<AccessibilityRowsModel>();
		} else if ( kind == 1 ) {
			view = UITableView::New();
			model = std::make_shared<AccessibilityRowsModel>();
		} else {
			view = UITreeView::New();
			model = std::make_shared<AccessibilityTreeModel>();
		}
		view->setModel( model );
		view->getSelection().set( model->index( 0 ) );
		if ( kind == 2 )
			static_cast<UITreeView*>( view )->setExpanded( model->index( 0 ), true );
		const auto host = manager->getNodeRef( view );
		const auto row = manager->getChild( host, 0 );
		ASSERT_TRUE( row.isValid() );
		const auto checkScalarQueries = [&]( AccessibilityNodeRef ref ) {
			const auto info = manager->getNodeInfo( ref );
			model->resetDataCalls();
			for ( int i = 0; i < 32; ++i ) {
				EXPECT_EQ( manager->getNodeRole( ref ), info.role );
				EXPECT_EQ( manager->getNodeState( ref ), info.states );
			}
			EXPECT_EQ( model->dataCalls(), 0u );
		};
		checkScalarQueries( row );
		if ( kind == 1 )
			checkScalarQueries( manager->getChild( row, 0 ) );
		view->setEnabled( false );
		view->setVisible( false );
		checkScalarQueries( row );
		model->resetDataCalls();
		const auto selected = manager->getSelectedChildren( host );
		ASSERT_EQ( selected.size(), 1u );
		EXPECT_TRUE( selected.front() == row );
		EXPECT_EQ( model->dataCalls(), 0u );
	}
}

UTEST( Accessibility, HiddenSubtreesDoNotEmitNativeOrTextEvents ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	group->setParent( scene->getRoot() );
	auto* input = UITextInput::New();
	input->setParent( group );
	auto* label = UITextView::New();
	label->setId( "hidden-label" );
	label->setText( "Before" );
	label->setParent( group );
	auto* visible = UITextInput::New();
	visible->setParent( scene->getRoot() );
	visible->setAccessibilityLabelledBy( label->getId() );
	const auto visibleRef = manager->getNodeRef( visible );
	manager->getNodeInfo( visibleRef );
	const auto root = manager->getRoot();
	manager->getChildren( root );
	manager->clearPendingEvents();
	group->setAccessibilityHidden( true );
	EXPECT_TRUE( hasPendingEvent( manager, root, AccessibilityEvent::ChildrenChanged ) );
	EXPECT_EQ( manager->getChildCount( root ), 1u );
	manager->clearPendingEvents();
	recorder->changes.clear();
	recorder->events.clear();
	input->getDocument().textInput( "hidden edit" );
	input->setEnabled( false );
	input->setFocus();
	auto* inserted = UITextInput::New();
	inserted->setParent( group );
	inserted->setText( "hidden insertion" );
	EXPECT_TRUE( recorder->changes.empty() );
	EXPECT_TRUE( recorder->events.empty() );
	EXPECT_TRUE( manager->getPendingEvents().empty() );

	// Hidden labels still rename their visible dependents, but not hidden dependents.
	input->setAccessibilityLabelledBy( label->getId() );
	manager->getNodeInfo( manager->getNodeRef( input ) );
	label->setText( "After" );
	ASSERT_EQ( recorder->events.size(), 1u );
	EXPECT_TRUE( recorder->events[0].ref == visibleRef );
	EXPECT_EQ( recorder->events[0].type, AccessibilityEvent::NameChanged );
	EXPECT_TRUE( manager->getNodeInfo( visibleRef ).name == String( "After" ) );
	manager->clearPendingEvents();
	recorder->events.clear();
	// Removals still evict previously queried identities, but cannot name an exposed parent
	// as losing children that were never in its tree.
	const auto inputRef = manager->getNodeRef( input );
	// Exercise actual reparenting within the hidden subtree, not an injected removal callback.
	input->setParent( label );
	EXPECT_TRUE( manager->isValid( inputRef ) );
	EXPECT_TRUE( manager->getNodeRef( input ) == inputRef );
	EXPECT_TRUE( recorder->events.empty() );
	EXPECT_TRUE( manager->getPendingEvents().empty() );
	eeDelete( inserted );
	eeDelete( input );
	EXPECT_FALSE( manager->isValid( inputRef ) );
	for ( const auto& event : recorder->events ) {
		EXPECT_EQ( event.type, AccessibilityEvent::Destroyed );
		EXPECT_FALSE( event.related.isValid() );
	}
	manager->clearPendingEvents();
	group->setAccessibilityHidden( false );
	EXPECT_TRUE( hasPendingEvent( manager, root, AccessibilityEvent::ChildrenChanged ) );
	EXPECT_EQ( manager->getChildCount( root ), 2u );
}

UTEST( Accessibility, IdChangeCallbacksCanReplaceTheManager ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	manager->onNativeClientObserved();
	auto* label = UITextView::New();
	label->setParent( scene->getRoot() );
	label->setId( "old-label" );
	auto* input = UITextInput::New();
	input->setParent( scene->getRoot() );
	input->setAccessibilityLabelledBy( label->getId() );
	manager->getNodeInfo( manager->getNodeRef( input ) );
	label->addEventListener( Event::OnIdChange, [scene]( const Event* ) {
		scene->setAccessibilityPolicy( AccessibilityPolicy::Enabled );
	} );
	label->setId( "new-label" );
	EXPECT_FALSE( scene->hasActiveAccessibilityClients() );
	// A rename must not recreate a manager after the callback destroyed it.
	EXPECT_TRUE( static_cast<const UISceneNode*>( scene )->getAccessibilityManager() == nullptr );
	EXPECT_TRUE( label->getId() == "new-label" );
}

UTEST( Accessibility, IdChangeCallbacksCanMoveTheRelationTarget ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* sceneA = app.getUI();
	auto* sceneB = UISceneNode::New( app.getWindow() );
	Scene::SceneManager::instance()->add( sceneB );
	sceneB->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
	auto* managerA = sceneA->getAccessibilityManager();
	auto* managerB = sceneB->getAccessibilityManager();
	managerA->onNativeClientObserved();
	managerB->onNativeClientObserved();
	auto* label = UITextView::New();
	label->setParent( sceneA->getRoot() );
	label->setId( "old-label" );
	label->setText( "Name" );
	auto* inputA = UITextInput::New();
	inputA->setParent( sceneA->getRoot() );
	inputA->setAccessibilityLabelledBy( label->getId() );
	auto* inputB = UITextInput::New();
	inputB->setParent( sceneB->getRoot() );
	inputB->setAccessibilityLabelledBy( "new-label" );
	const auto refA = managerA->getNodeRef( inputA );
	const auto refB = managerB->getNodeRef( inputB );
	managerA->getNodeInfo( refA );
	managerB->getNodeInfo( refB );
	managerA->clearPendingEvents();
	managerB->clearPendingEvents();
	label->addEventListener( Event::OnIdChange, [label, sceneB]( const Event* ) {
		label->setParent( sceneB->getRoot() );
	} );
	label->setId( "new-label" );
	EXPECT_TRUE( hasPendingEvent( managerA, refA, AccessibilityEvent::NameChanged ) );
	EXPECT_TRUE( hasPendingEvent( managerB, refB, AccessibilityEvent::NameChanged ) );
	EXPECT_TRUE( managerA->getNodeInfo( refA ).name.empty() );
	EXPECT_TRUE( managerB->getNodeInfo( refB ).name == String( "Name" ) );
}

UTEST( Accessibility, VirtualRowsFollowTheirViewsEnabledAndVisibleStates ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto model = std::make_shared<AccessibilityTreeModel>();
	Abstract::UIAbstractTableView* views[] = { UIListView::New(), UITableView::New(),
											   UITreeView::New() };
	for ( auto* view : views ) {
		view->setParent( scene->getRoot() );
		view->setModel( model );
		view->setSize( 200, 100 );
		const auto host = manager->getNodeRef( view );
		const auto row = manager->getChild( host, 0 );
		ASSERT_TRUE( manager->isValid( row ) );
		view->setEnabled( false );
		EXPECT_FALSE( hasState( manager->getNodeInfo( row ).states, AccessibilityState::Enabled ) );
		EXPECT_FALSE( manager->performAction( row, { AccessibilityAction::Select, {} } ) );
		EXPECT_FALSE( manager->performAction( row, { AccessibilityAction::ScrollTo, {} } ) );
		if ( view->isType( UI_TYPE_TREEVIEW ) ) {
			EXPECT_FALSE( manager->performAction( row, { AccessibilityAction::Expand, {} } ) );
			EXPECT_FALSE( static_cast<UITreeView*>( view )->isExpanded( model->index( 0 ) ) );
		}
		EXPECT_TRUE( view->getSelection().isEmpty() );
		view->setEnabled( true );
		EXPECT_TRUE( hasState( manager->getNodeInfo( row ).states, AccessibilityState::Enabled ) );
		view->setVisible( false );
		const auto states = manager->getNodeInfo( row ).states;
		EXPECT_FALSE( hasState( states, AccessibilityState::Visible ) );
		EXPECT_FALSE( hasState( states, AccessibilityState::Showing ) );
	}
}

UTEST( Accessibility, IgnoredTextChangesDoNotConsumeTheFrameBudget ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* input = UITextInput::New();
	input->setParent( scene->getRoot() );
	input->setText( "eepp" );
	manager->update();
	recorder->changes.clear();

	// The ignored replacement includes a whole-text reset; it must not silence later edits.
	recorder->ignoring = true;
	input->setText( "replaced" );
	recorder->ignoring = false;
	ASSERT_TRUE( recorder->changes.empty() );
	for ( int i = 0; i < 6; ++i )
		input->getDocument().textInput( "!" );
	// The frame still has its full budget: four exact edits, then one whole-text change that
	// covers the rest of the frame.
	ASSERT_EQ( recorder->changes.size(), 5u );
	for ( size_t i = 0; i < 4; ++i ) {
		EXPECT_EQ( recorder->changes[i].offset, static_cast<Int32>( 8 + i ) );
		EXPECT_TRUE( recorder->changes[i].inserted == String( "!" ) );
	}
	EXPECT_TRUE( recorder->changes[4].isWholeText() );

	// The budget resets every frame.
	manager->update();
	recorder->changes.clear();
	input->getDocument().textInput( "?" );
	ASSERT_EQ( recorder->changes.size(), 1u );
	EXPECT_FALSE( recorder->changes[0].isWholeText() );
}

UTEST( Accessibility, QueriedTextIndexesSurviveMutedAndCoalescedEdits ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* editor = UICodeEditor::New();
	auto& document = editor->getDocument();
	document.textInput( "first\nsecond\nthird" );
	const auto ref = manager->getNodeRef( editor );
	EXPECT_EQ( manager->getTextLength( ref ), 18 );
	// The index must advance on Windows/macOS too, before supportsTextChanges() returns false.
	recorder->exactTextChanges = false;
	document.insert( 0, { 0, 0 }, "a\nb\n" );
	EXPECT_EQ( manager->getTextLength( ref ), 22 );
	EXPECT_TRUE( manager->getTextRange( ref, 4, 9 ) == String( "first" ) );
	recorder->exactTextChanges = true;
	manager->setSuppressedTextChanges( ref );
	document.insert( 0, { 0, 0 }, "suppressed\n" );
	EXPECT_EQ( manager->getTextLength( ref ), 33 );
	manager->setSuppressedTextChanges( {} );
	manager->update();
	// More edits than the exact-event budget still update the queried index.
	for ( size_t edit = 0; edit < 8; ++edit )
		document.insert( 0, { 0, 0 }, "x\n" );
	EXPECT_EQ( manager->getTextLength( ref ), 49 );
	EXPECT_TRUE( manager->getTextRange( ref, 16, 26 ) == String( "suppressed" ) );
	recorder->ignoring = true;
	document.insert( 0, { 0, 0 }, "ignored\n" );
	EXPECT_EQ( manager->getTextLength( ref ), 57 );
	EXPECT_TRUE( manager->getTextRange( ref, 0, 7 ) == String( "ignored" ) );
}

UTEST( Accessibility, UnqueriedEditorsReportTheirFirstExactChange ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	UICodeEditor* editors[] = { UICodeEditor::New(), UICodeEditor::New() };
	for ( auto* editor : editors )
		editor->getDocument().textInput( "first\nsecond\nthird" );
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	// No getNodeInfo(), offset query or focus event has warmed either editor's index.
	editors[0]->getDocument().insert( 0, { 0, 0 }, "x" );
	editors[1]->getDocument().insert( 0, { 2, 0 }, "y" );
	ASSERT_EQ( recorder->changes.size(), 2u );
	EXPECT_FALSE( recorder->changes[0].isWholeText() );
	EXPECT_FALSE( recorder->changes[1].isWholeText() );
	EXPECT_EQ( recorder->changes[0].offset, 0 );
	EXPECT_EQ( recorder->changes[1].offset, 13 );
	EXPECT_TRUE( recorder->changes[0].inserted == String( "x" ) );
	EXPECT_TRUE( recorder->changes[1].inserted == String( "y" ) );
	for ( auto* editor : editors )
		EXPECT_EQ( manager->getTextLength( manager->getNodeRef( editor ) ), 19 );
}

UTEST( Accessibility, InspectorPropertiesUpdateWithoutNativeClients ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* editor = UICodeEditor::New();
	editor->setAccessibilityLabel( "Source" );
	editor->getDocument().textInput( "hello\nworld" );
	auto* inspector = Tools::UIWidgetInspector::create( scene );
	ASSERT_NE( inspector, nullptr );
	auto* tree = inspector->find<UITreeView>( "widget_inspector_nodetree" );
	auto* table = inspector->find<UITableView>( "widget_inspector_accessibility" );
	ASSERT_NE( tree, nullptr );
	ASSERT_NE( table, nullptr );
	auto* treeModel = static_cast<Models::WidgetTreeModel*>( tree->getModel() );
	tree->setSelection( treeModel->getModelIndex( editor ) );
	auto property = [&]( const char* name ) { return inspectorProperty( table, name ); };
	EXPECT_FALSE( table->getAutoColumnsWidth() );
	EXPECT_TRUE( table->getColumnsWidthPercentage() == std::vector<Float>( { 35.f, 65.f } ) );
	EXPECT_NE( inspector->find<UIPushButton>( "widget_inspector_accessibility_copy" ), nullptr );
	EXPECT_FALSE( scene->hasActiveAccessibilityClients() );
	EXPECT_TRUE( property( "Name" ) == "Source" );
	EXPECT_TRUE( property( "Value" ) == "hello\\nworld" );
	EXPECT_TRUE( property( "Role" ) == "TextBox (" + editor->getElementTag() + ")" );
	editor->getDocument().insert( 0, { 1, 0 }, "new " );
	EXPECT_TRUE( property( "Value" ) == "hello\\nnew world" );
	EXPECT_FALSE( property( "Stable ID" ).empty() );
	EXPECT_FALSE( property( "Bounds" ).empty() );
	EXPECT_TRUE( property( "Caret" ).empty() );
	EXPECT_FALSE( scene->hasActiveAccessibilityClients() );
}

UTEST( Accessibility, InspectorMultilineMetadataKeepsRowsCompactAndFontResponsive ) {
	UIApplication app( WindowSettings( 900, 640, "Accessibility inspector rows" ),
					   accessibilityTestSettings() );
	auto* scene = app.getUI();
	scene->getUIThemeManager()->setDefaultEffectsEnabled( false );
	InspectorTestClipboard clipboard( app.getWindow() );
	auto* editor = UICodeEditor::New();
	editor->getDocument().textInput( "short" );
	auto* inspector = Tools::UIWidgetInspector::create( scene );
	ASSERT_NE( inspector, nullptr );
	inspector->setSize( 860, 580 );
	inspector->setPosition( 0, 0 );
	auto* tree = inspector->find<UITreeView>( "widget_inspector_nodetree" );
	auto* table = inspector->find<UITableView>( "widget_inspector_accessibility" );
	auto* tabs = inspector->findByType<UITabWidget>( UI_TYPE_TABWIDGET );
	ASSERT_NE( tree, nullptr );
	ASSERT_NE( table, nullptr );
	ASSERT_NE( tabs, nullptr );
	tabs->setTabSelected( 2 );
	auto* treeModel = static_cast<Models::WidgetTreeModel*>( tree->getModel() );
	tree->setSelection( treeModel->getModelIndex( editor ) );
	auto render = [&] {
		for ( int frame = 0; frame < 5; ++frame ) {
			scene->update( Milliseconds( 16 ) );
			app.getWindow()->clear();
			scene->draw();
			app.getWindow()->display( false, false );
		}
	};
	render();
	const auto rowHeight = table->getRowHeight();
	const auto fontSize = table->getHeaderColumn( 0 )->getTextView()->getFontSize();
	std::string contents;
	for ( int line = 0; line < 80; ++line )
		contents += "line\n";
	editor->setAccessibilityLabel( "Editor\nname" );
	editor->setAccessibilityDescription( "First\r\nsecond\tcolumn" );
	editor->getDocument().reset();
	editor->getDocument().textInput( contents );
	render();
	EXPECT_EQ( table->getRowHeight(), rowHeight );
	EXPECT_TRUE( inspectorProperty( table, "Value" ) == String::escape( contents ) );
	EXPECT_TRUE( inspectorProperty( table, "Name" ) == "Editor\\nname" );
	EXPECT_TRUE( inspectorProperty( table, "Description" ) == "First\\r\\nsecond\\tcolumn" );
	for ( size_t row = 0; row < table->getModel()->rowCount(); ++row ) {
		const auto value = table->getModel()->data( table->getModel()->index( row, 1 ) ).toString();
		EXPECT_TRUE( value.find_first_of( "\r\n\t" ) == std::string::npos );
	}
	auto* manager = scene->getAccessibilityManager();
	const auto info = manager->getNodeInfo( manager->getNodeRef( editor ), true, false );
	EXPECT_TRUE( info.value == String( contents ) );
	EXPECT_TRUE( info.name == String( "Editor\nname" ) );
	auto* copy = inspector->find<UIPushButton>( "widget_inspector_accessibility_copy" );
	ASSERT_NE( copy, nullptr );
	copy->sendMouseEvent( Event::MouseClick, {}, EE_BUTTON_LMASK );
	EXPECT_TRUE( clipboard.text == contents );
	scene->applyDefaultFont( nullptr, fontSize * 2 );
	render();
	EXPECT_GT( table->getRowHeight(), rowHeight );
	EXPECT_EQ( table->getRowHeight(), table->getHeaderHeight() );
	scene->applyDefaultFont( nullptr, fontSize );
	render();
	EXPECT_EQ( table->getRowHeight(), rowHeight );
}

UTEST( Accessibility, InspectorValuePreviewIsBoundedWithoutChangingNativeValues ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* editor = UICodeEditor::New();
	auto* input = UITextInput::New();
	auto* inspector = Tools::UIWidgetInspector::create( scene );
	ASSERT_NE( inspector, nullptr );
	auto* tree = inspector->find<UITreeView>( "widget_inspector_nodetree" );
	auto* table = inspector->find<UITableView>( "widget_inspector_accessibility" );
	ASSERT_NE( tree, nullptr );
	ASSERT_NE( table, nullptr );
	auto* treeModel = static_cast<Models::WidgetTreeModel*>( tree->getModel() );
	tree->setSelection( treeModel->getModelIndex( editor ) );
	const std::string large( 100000, 'a' );
	editor->getDocument().textInput( large );
	const std::string expected = std::string( 1024, 'a' ) + " … [truncated]";
	EXPECT_TRUE( inspectorProperty( table, "Value (preview)" ) == expected );
	EXPECT_FALSE( inspectorPropertyIndex( table, "Value" ).isValid() );
	auto* manager = scene->getAccessibilityManager();
	EXPECT_TRUE( manager->getNodeInfo( manager->getNodeRef( editor ), true, false ).value ==
				 String( large ) );
	const auto previewIndex = inspectorPropertyIndex( table, "Value (preview)" );
	const auto* cached =
		table->getModel()->data( previewIndex, ModelRole::Display ).asStdStringView().data();
	editor->sendCommonEvent( Event::OnPositionChange );
	EXPECT_EQ( table->getModel()->data( previewIndex, ModelRole::Display ).asStdStringView().data(),
			   cached );
	editor->setEnabled( false );
	EXPECT_TRUE( inspectorProperty( table, "States" ).find( "Enabled" ) == std::string::npos );
	EXPECT_TRUE( inspectorProperty( table, "Value (preview)" ) == expected );
	editor->getDocument().reset();
	EXPECT_TRUE( inspectorProperty( table, "Value" ).empty() );
	EXPECT_FALSE( inspectorPropertyIndex( table, "Value (preview)" ).isValid() );
	// The document adds a synthetic final newline; it is not part of the accessible value.
	editor->getDocument().textInput( std::string( 1024, 'b' ) );
	EXPECT_TRUE( inspectorProperty( table, "Value" ) == std::string( 1024, 'b' ) );
	editor->getDocument().textInput( "c" );
	EXPECT_TRUE( inspectorProperty( table, "Value (preview)" ) ==
				 std::string( 1024, 'b' ) + " … [truncated]" );
	editor->getDocument().reset();
	editor->getDocument().textInput( "literal … [truncated]" );
	EXPECT_TRUE( inspectorProperty( table, "Value" ) == "literal … [truncated]" );
	EXPECT_FALSE( inspectorPropertyIndex( table, "Value (preview)" ).isValid() );
	std::string multiline;
	for ( size_t line = 0; line < 2000; ++line )
		multiline += "x\n";
	editor->getDocument().loadFromMemory( reinterpret_cast<const Uint8*>( multiline.data() ),
										  multiline.size() );
	// The low-level memory loader does not publish OnDocumentLoaded; the editor/file-load
	// lifecycle does, after all lines have been installed.
	editor->sendCommonEvent( Event::OnDocumentLoaded );
	EXPECT_TRUE( inspectorProperty( table, "Value (preview)" ) ==
				 String::escape( multiline.substr( 0, 1024 ) ) + " … [truncated]" );
	// The limit counts Unicode code points rather than bytes, preserving a multibyte boundary.
	const auto unicode = std::string( 1023, 'a' ) + "😀z";
	input->setText( unicode );
	tree->setSelection( treeModel->getModelIndex( input ) );
	EXPECT_TRUE( inspectorProperty( table, "Value (preview)" ) ==
				 std::string( 1023, 'a' ) + "😀 … [truncated]" );
	EXPECT_TRUE( manager->getNodeInfo( manager->getNodeRef( input ), true, false ).value ==
				 String( unicode ) );
	input->setMode( UITextInput::TextInputMode::Password );
	EXPECT_TRUE( inspectorProperty( table, "Value" ).empty() );
	EXPECT_FALSE( inspectorPropertyIndex( table, "Value (preview)" ).isValid() );
	input->setMode( UITextInput::TextInputMode::Normal );
	EXPECT_TRUE( inspectorProperty( table, "Value (preview)" ) ==
				 std::string( 1023, 'a' ) + "😀 … [truncated]" );
	EXPECT_FALSE( scene->hasActiveAccessibilityClients() );
}

UTEST( Accessibility, InspectorCopiesTheFullValueWithoutCopyingPasswordContents ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	InspectorTestClipboard clipboard( app.getWindow() );
	auto* scene = app.getUI();
	auto* editor = UICodeEditor::New();
	const auto contents = std::string( 2048, 'a' ) + "\n😀\n" + std::string( 2048, 'b' );
	editor->getDocument().textInput( contents );
	auto* input = UITextInput::New();
	input->setText( contents );
	auto* inspector = Tools::UIWidgetInspector::create( scene );
	ASSERT_NE( inspector, nullptr );
	auto* tree = inspector->find<UITreeView>( "widget_inspector_nodetree" );
	auto* table = inspector->find<UITableView>( "widget_inspector_accessibility" );
	auto* copy = inspector->find<UIPushButton>( "widget_inspector_accessibility_copy" );
	ASSERT_NE( tree, nullptr );
	ASSERT_NE( table, nullptr );
	ASSERT_NE( copy, nullptr );
	auto* treeModel = static_cast<Models::WidgetTreeModel*>( tree->getModel() );
	tree->setSelection( treeModel->getModelIndex( editor ) );
	EXPECT_TRUE( inspectorPropertyIndex( table, "Value (preview)" ).isValid() );
	EXPECT_EQ( clipboard.writes, 0u );
	Scene::MouseEvent click( copy, Event::MouseClick, {}, EE_BUTTON_LMASK );
	copy->sendEvent( &click );
	EXPECT_TRUE( clipboard.text == contents );
	EXPECT_EQ( clipboard.writes, 1u );
	tree->setSelection( treeModel->getModelIndex( input ) );
	copy->sendEvent( &click );
	EXPECT_TRUE( clipboard.text == input->getText().toUtf8() );
	EXPECT_EQ( clipboard.writes, 2u );
	input->setMode( UITextInput::TextInputMode::Password );
	copy->sendEvent( &click );
	EXPECT_TRUE( clipboard.text.empty() );
	EXPECT_EQ( clipboard.writes, 3u );
	input->setMode( UITextInput::TextInputMode::Normal );
	copy->sendEvent( &click );
	EXPECT_TRUE( clipboard.text == input->getText().toUtf8() );
	EXPECT_EQ( clipboard.writes, 4u );
	EXPECT_FALSE( scene->hasActiveAccessibilityClients() );
}

UTEST( Accessibility, PasswordModeChangesNotifyValueAndProtectionWithoutEditingText ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* input = UITextInput::New();
	input->setText( "secret" );
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->update();
	manager->onNativeClientObserved();
	const auto ref = manager->getNodeRef( input );
	const auto revision = input->getDocument().getModificationId();
	size_t valueEvents = 0;
	size_t textEvents = 0;
	input->on( Event::OnValueChange, [&]( const auto* ) { ++valueEvents; } );
	input->on( Event::OnTextChanged, [&]( const auto* ) { ++textEvents; } );
	recorder->events.clear();
	input->setMode( UITextInput::TextInputMode::Password );
	EXPECT_EQ( valueEvents, 1u );
	EXPECT_EQ( textEvents, 0u );
	ASSERT_EQ( recorder->events.size(), 2u );
	EXPECT_EQ( recorder->events[0].type, AccessibilityEvent::StateChanged );
	EXPECT_EQ( recorder->events[1].type, AccessibilityEvent::ValueChanged );
	EXPECT_TRUE( recorder->events[0].ref == ref );
	EXPECT_TRUE( hasState( manager->getNodeState( ref ), AccessibilityState::Protected ) );
	EXPECT_TRUE( manager->getNodeInfo( ref ).value.empty() );
	EXPECT_FALSE( manager->getTextInfo( ref ).valid );
	recorder->events.clear();
	input->setMode( UITextInput::TextInputMode::Password );
	EXPECT_EQ( valueEvents, 1u );
	EXPECT_TRUE( recorder->events.empty() );
	input->setMode( UITextInput::TextInputMode::Normal );
	EXPECT_EQ( valueEvents, 2u );
	EXPECT_EQ( textEvents, 0u );
	ASSERT_EQ( recorder->events.size(), 2u );
	EXPECT_EQ( recorder->events[0].type, AccessibilityEvent::StateChanged );
	EXPECT_EQ( recorder->events[1].type, AccessibilityEvent::ValueChanged );
	EXPECT_FALSE( hasState( manager->getNodeState( ref ), AccessibilityState::Protected ) );
	EXPECT_TRUE( manager->getNodeInfo( ref ).value == "secret" );
	EXPECT_TRUE( manager->getTextInfo( ref ).valid );
	EXPECT_EQ( input->getDocument().getModificationId(), revision );
	EXPECT_TRUE( recorder->changes.empty() );
}

UTEST( Accessibility, InspectorValueTracksDocumentIdentityAndWorkerNotifications ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto first = std::make_shared<Doc::TextDocument>();
	auto second = std::make_shared<Doc::TextDocument>();
	first->textInput( "first document" );
	second->textInput( "second document" );
	ASSERT_EQ( first->getModificationId(), second->getModificationId() );
	auto* editor = UICodeEditor::New();
	editor->setDocument( first );
	auto* inspector = Tools::UIWidgetInspector::create( scene );
	ASSERT_NE( inspector, nullptr );
	auto* tree = inspector->find<UITreeView>( "widget_inspector_nodetree" );
	auto* table = inspector->find<UITableView>( "widget_inspector_accessibility" );
	ASSERT_NE( tree, nullptr );
	ASSERT_NE( table, nullptr );
	auto* treeModel = static_cast<Models::WidgetTreeModel*>( tree->getModel() );
	tree->setSelection( treeModel->getModelIndex( editor ) );
	EXPECT_TRUE( inspectorProperty( table, "Value" ) == "first document" );
	editor->setDocument( second );
	EXPECT_TRUE( inspectorProperty( table, "Value" ) == "second document" );
	editor->getDocument().setLines(
		{ Doc::TextDocumentLine( String( "replacement\n" ), nullptr ) } );
	// setLines() changes the revision without an editor event; the next non-text refresh
	// must not blindly reuse the preview solely because it was not a text event.
	editor->sendCommonEvent( Event::OnSelectionChanged );
	EXPECT_TRUE( inspectorProperty( table, "Value" ) == "replacement" );
	// A loader may temporarily leave no lines. Do not call endOfDoc() or retain a cached
	// preview of incomplete contents; a later non-text event must recover the ready value.
	editor->getDocument().setLines( {} );
	editor->sendCommonEvent( Event::OnSelectionChanged );
	EXPECT_TRUE( inspectorProperty( table, "Value" ).empty() );
	auto* copy = inspector->find<UIPushButton>( "widget_inspector_accessibility_copy" );
	ASSERT_NE( copy, nullptr );
	// An incomplete document must return before full extraction or clipboard access.
	Scene::MouseEvent click( copy, Event::MouseClick, {}, EE_BUTTON_LMASK );
	copy->sendEvent( &click );
	editor->getDocument().setLines(
		{ Doc::TextDocumentLine( String( "replacement\n" ), nullptr ) } );
	editor->sendCommonEvent( Event::OnSelectionChanged );
	EXPECT_TRUE( inspectorProperty( table, "Value" ) == "replacement" );
	size_t updates = 0;
	bool mainThread = true;
	table->getModel()->setOnUpdate( [&] {
		++updates;
		mainThread = mainThread && Engine::instance()->isMainThread();
	} );
	std::thread worker( [&] { editor->sendCommonEvent( Event::OnDocumentLoaded ); } );
	worker.join();
	EXPECT_EQ( updates, 0u );
	scene->update( Time::Zero );
	EXPECT_GT( updates, 0u );
	EXPECT_TRUE( mainThread );
	EXPECT_TRUE( inspectorProperty( table, "Value" ) == "replacement" );
	std::thread delayed( [&] { editor->sendCommonEvent( Event::OnDocumentReloaded ); } );
	delayed.join();
	tree->setSelection( treeModel->getModelIndex( scene->getRoot() ) );
	updates = 0;
	scene->update( Time::Zero );
	EXPECT_EQ( updates, 0u );
	table->getModel()->setOnUpdate( {} );
	// An action already queued on the editor must also tolerate destruction of the Inspector.
	tree->setSelection( treeModel->getModelIndex( editor ) );
	std::thread closing( [&] { editor->sendCommonEvent( Event::OnDocumentLoaded ); } );
	closing.join();
	inspector->closeWindow();
	scene->update( Time::Zero );
	EXPECT_FALSE( scene->hasActiveAccessibilityClients() );
}

UTEST( Accessibility, NestedTextCallbacksUseWholeTextInsteadOfOutOfOrderDeltas ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* editor = UICodeEditor::New();
	auto& document = editor->getDocument();
	document.textInput( "original" );
	const auto ref = manager->getNodeRef( editor );
	EXPECT_EQ( manager->getTextLength( ref ), 8 );
	manager->update();
	recorder->changes.clear();
	bool nested = false;
	editor->on( Event::OnTextChanged, [&]( const Event* ) {
		if ( !nested ) {
			nested = true;
			document.insert( 0, { 0, 0 }, "inner\n" );
		}
	} );
	document.insert( 0, { 0, 0 }, "outer\n" );
	// Common event callbacks run before the editor forwards its document change. Reporting
	// inner then outer as exact insertions at zero would give clients outer+inner, not inner+outer.
	ASSERT_EQ( recorder->changes.size(), 1u );
	EXPECT_TRUE( recorder->changes[0].isWholeText() );
	EXPECT_TRUE( manager->getTextRange( ref, 0, manager->getTextLength( ref ) ) ==
				 String( "inner\nouter\noriginal" ) );
	manager->update();
	recorder->changes.clear();
	document.insert( 0, { 0, 0 }, "x" );
	ASSERT_EQ( recorder->changes.size(), 1u );
	EXPECT_FALSE( recorder->changes[0].isWholeText() );
	EXPECT_TRUE( recorder->changes[0].inserted == String( "x" ) );
}

UTEST( Accessibility, SharedTextAmbiguitySurvivesQueriesUntilTheFrameBoundary ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto document = std::make_shared<Doc::TextDocument>();
	document->textInput( "original" );
	auto* first = UICodeEditor::New();
	auto* second = UICodeEditor::New();
	first->setDocument( document );
	second->setDocument( document );
	const auto firstRef = manager->getNodeRef( first );
	const auto secondRef = manager->getNodeRef( second );
	EXPECT_EQ( manager->getTextLength( firstRef ), 8 );
	EXPECT_EQ( manager->getTextLength( secondRef ), 8 );
	manager->update();
	recorder->changes.clear();
	// Native callbacks may read text immediately after a whole-text hint. Rebuilding the
	// shared index must not allow the other editor to report the reordered edits as exact.
	recorder->textQuery = [&] {
		manager->getTextLength( firstRef );
		manager->getTextLength( secondRef );
	};
	bool nested = false;
	auto edit = [&]( const Event* ) {
		if ( !nested ) {
			nested = true;
			document->insert( 0, { 0, 0 }, "inner\n" );
		}
	};
	first->on( Event::OnTextChanged, edit );
	second->on( Event::OnTextChanged, edit );
	document->insert( 0, { 0, 0 }, "outer\n" );
	ASSERT_EQ( recorder->changes.size(), 2u );
	for ( const auto& change : recorder->changes )
		EXPECT_TRUE( change.isWholeText() );
	manager->update();
	recorder->changes.clear();
	document->insert( 0, { 0, 0 }, "x" );
	ASSERT_EQ( recorder->changes.size(), 2u );
	for ( const auto& change : recorder->changes )
		EXPECT_FALSE( change.isWholeText() );
}

UTEST( Accessibility, ChildCountsDoNotCreateDescendantIdentities ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto* group = UIWidget::New();
	group->setAccessibilityRole( AccessibilityRole::Group );
	auto* first = UIPushButton::New();
	first->setParent( group );
	auto* plain = UINode::New();
	plain->setParent( group );
	auto* transparent = UIWidget::New();
	transparent->setParent( plain );
	auto* second = UIPushButton::New();
	second->setParent( transparent );
	auto* hidden = UIPushButton::New();
	hidden->setParent( group );
	hidden->setAccessibilityHidden( true );
	manager->setBackend( std::make_unique<RecordingBackend>() );
	manager->onNativeClientObserved();
	const auto ref = manager->getNodeRef( group );
	EXPECT_EQ( manager->getChildCount( ref ), 2u );
	EXPECT_FALSE( manager->findNodeRef( first ).isValid() );
	EXPECT_FALSE( manager->findNodeRef( second ).isValid() );
	EXPECT_EQ( manager->getChildren( ref ).size(), 2u );
	EXPECT_EQ( manager->getChildCount( ref ), 2u );
	EXPECT_TRUE( manager->findNodeRef( first ).isValid() );
	group->setAccessibilityRole( AccessibilityRole::Button );
	EXPECT_EQ( manager->getChildCount( ref ), 0u );
}

UTEST( Accessibility, LiveAnnouncementFromTimerReachesClientWhileLoopSleeps ) {
	// The manager delivers announcements at the start of the next update, before the widget
	// update that queued them: an idle loop in sleep mode must be woken for that update.
	auto settings = accessibilityTestSettings();
	settings.idle.enabled = true;
	settings.idle.idleGrace = Milliseconds( 100 );
	settings.idle.maxSleep = std::nullopt;
	UIApplication app( accessibilityTestWindow(), settings );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	class TimedBackend : public RecordingBackend {
	  public:
		std::chrono::steady_clock::time_point announcedAt;
		void announce( const String& message, AccessibilityLive priority ) override {
			announcedAt = std::chrono::steady_clock::now();
			RecordingBackend::announce( message, priority );
		}
	};
	auto backend = std::make_unique<TimedBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* status = UILinearLayout::NewVertical();
	status->setParent( scene->getRoot() );
	status->applyProperty( CSS::StyleSheetProperty( "aria-live", "polite" ) );
	auto* text = UITextView::New();
	text->setParent( status );

	// Wakes the loop every 3 s so a missing wake fails by timing instead of hanging.
	std::atomic<bool> stop{ false };
	std::thread watchdog( [&] {
		for ( int i = 0; !stop; ++i ) {
			std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
			if ( i % 30 == 29 )
				Input::tryWakeUpEventLoop();
		}
	} );
	const auto start = std::chrono::steady_clock::now();
	auto elapsedMs = [&] {
		return std::chrono::duration_cast<std::chrono::milliseconds>(
				   std::chrono::steady_clock::now() - start )
			.count();
	};
	while ( !app.getIdleWaiter().isSleeping() && elapsedMs() < 2000 )
		app.runFrame();
	ASSERT_TRUE( app.getIdleWaiter().isSleeping() );

	std::chrono::steady_clock::time_point changedAt;
	scene->getRoot()->setTimeout(
		[&] {
			changedAt = std::chrono::steady_clock::now();
			text->setText( "Build finished" );
		},
		Milliseconds( 300 ) );
	const size_t before = recorder->announcements.size();
	while ( recorder->announcements.size() == before && elapsedMs() < 5000 )
		app.runFrame();
	stop = true;
	watchdog.join();

	ASSERT_EQ( recorder->announcements.size(), before + 1 );
	const auto latency =
		std::chrono::duration_cast<std::chrono::milliseconds>( recorder->announcedAt - changedAt )
			.count();
	EXPECT_LT( latency, 100 );
}

UTEST( Accessibility, QueuedLiveAnnouncementsAreRevalidatedOnDelivery ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* status = UILinearLayout::NewVertical();
	status->setParent( scene->getRoot() );
	status->applyProperty( CSS::StyleSheetProperty( "aria-live", "polite" ) );
	auto* text = UITextView::New();
	text->setParent( status );
	text->setText( "Saved" );
	manager->update();
	ASSERT_EQ( recorder->announcements.size(), 1u );

	// Hidden after the change was queued, before delivery.
	text->setText( "Saving" );
	status->setAccessibilityHidden( true );
	manager->update();
	EXPECT_EQ( recorder->announcements.size(), 1u );

	// Gone before delivery.
	status->setAccessibilityHidden( false );
	text->setText( "Saved again" );
	eeDelete( text );
	manager->update();
	EXPECT_EQ( recorder->announcements.size(), 1u );
}

UTEST( Accessibility, RelationTargetChangesNotifyDependents ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	manager->onNativeClientObserved();
	auto* label = UITextView::New();
	label->setParent( scene->getRoot() );
	label->setId( "name_label" );
	label->setText( "Name" );
	auto* hint = UITextView::New();
	hint->setParent( scene->getRoot() );
	hint->setId( "name_hint" );
	hint->setText( "Your full name" );
	auto* input = UITextInput::New();
	input->setParent( scene->getRoot() );
	input->applyProperty( CSS::StyleSheetProperty( "aria-labelledby", "name_label" ) );
	input->applyProperty( CSS::StyleSheetProperty( "aria-describedby", "name_hint" ) );
	const auto ref = manager->getNodeRef( input );
	// A client reads the input, caching its name and description.
	EXPECT_TRUE( manager->getNodeInfo( ref ).name == String( "Name" ) );
	manager->clearPendingEvents();

	label->setText( "Full name" );
	EXPECT_TRUE( hasPendingEvent( manager, ref, AccessibilityEvent::NameChanged ) );
	EXPECT_FALSE( hasPendingEvent( manager, ref, AccessibilityEvent::DescriptionChanged ) );
	EXPECT_TRUE( manager->getNodeInfo( ref ).name == String( "Full name" ) );
	manager->clearPendingEvents();

	hint->setText( "As on your passport" );
	EXPECT_TRUE( hasPendingEvent( manager, ref, AccessibilityEvent::DescriptionChanged ) );
	EXPECT_FALSE( hasPendingEvent( manager, ref, AccessibilityEvent::NameChanged ) );
	manager->clearPendingEvents();

	// Renaming the target's id breaks the relation; removing it does too.
	label->setId( "other_label" );
	EXPECT_TRUE( hasPendingEvent( manager, ref, AccessibilityEvent::NameChanged ) );
	manager->clearPendingEvents();
	eeDelete( hint );
	EXPECT_TRUE( hasPendingEvent( manager, ref, AccessibilityEvent::DescriptionChanged ) );
	manager->clearPendingEvents();

	// Unrelated widgets with ids do not touch the input.
	auto* other = UITextView::New();
	other->setParent( scene->getRoot() );
	other->setId( "unrelated" );
	other->setText( "Other" );
	EXPECT_FALSE( hasPendingEvent( manager, ref, AccessibilityEvent::NameChanged ) );
}

UTEST( Accessibility, SuppressedTextChangesStayWithinTheirWindow ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* secondary = app.createWindow(
		WindowSettings( 320, 240, "Accessibility Shared Document", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ) );
	ASSERT_NE( secondary, nullptr );
	// One document shown in both windows.
	auto document = std::make_shared<Doc::TextDocument>();
	document->textInput( "eepp" );
	UISceneNode* scenes[2] = { app.getUI(), secondary };
	AccessibilityManager* managers[2]{};
	RecordingBackend* recorders[2]{};
	AccessibilityNodeRef refs[2];
	UICodeEditor* editors[2]{};
	auto addEditor = [&]( size_t i ) {
		// A widget is built for the current scene's window: one for the secondary window is
		// built with that scene current, never moved there from the main one.
		SceneNode* previous = SceneManager::instance()->setCurrentSceneNode( scenes[i] );
		ScopedOp restore(
			nullptr, [previous] { SceneManager::instance()->setCurrentSceneNode( previous ); } );
		editors[i] = UICodeEditor::New();
		editors[i]->setParent( scenes[i]->getRoot() );
		editors[i]->setDocument( document );
		refs[i] = managers[i]->getNodeRef( editors[i] );
	};
	for ( size_t i = 0; i < 2; ++i ) {
		managers[i] = scenes[i]->getAccessibilityManager();
		auto backend = std::make_unique<RecordingBackend>();
		recorders[i] = backend.get();
		managers[i]->setBackend( std::move( backend ) );
		managers[i]->onNativeClientObserved();
		addEditor( i );
	}
	// Node refs are manager-local and each manager allocates its own sequence. Recreate the
	// editor of the window that is behind until both editors get the same ref, the case where a
	// shared identity would collide. Ids are never reused, so each retry advances that sequence.
	for ( int attempt = 0; attempt < 64 && !( refs[0] == refs[1] ); ++attempt ) {
		const size_t behind = refs[0].id < refs[1].id ? 0 : 1;
		eeDelete( editors[behind] );
		addEditor( behind );
	}
	ASSERT_TRUE( refs[0] == refs[1] );
	for ( size_t i = 0; i < 2; ++i ) {
		managers[i]->update();
		recorders[i]->changes.clear();
	}

	// A client replaces the text through the first window, which reports the change itself.
	managers[0]->setSuppressedTextChanges( refs[0] );
	EXPECT_TRUE( managers[0]->performAction( refs[0], { AccessibilityAction::SetText, "eepp2" } ) );
	managers[0]->setSuppressedTextChanges( {} );
	EXPECT_TRUE( recorders[0]->changes.empty() );
	// The second window's editor changed too and must say so.
	ASSERT_EQ( recorders[1]->changes.size(), 2u );
	EXPECT_TRUE( recorders[1]->changes[0].removed == String( "eepp" ) );
	EXPECT_TRUE( recorders[1]->changes[1].inserted == String( "eepp2" ) );

	// Suppression ended, and it consumed none of the first window's budget.
	for ( int i = 0; i < 4; ++i )
		document->textInput( "!" );
	EXPECT_EQ( recorders[0]->changes.size(), 4u );
	for ( const auto& change : recorders[0]->changes )
		EXPECT_FALSE( change.isWholeText() );
}

UTEST( Accessibility, ExactRemovalRecordsCarryTheRemovedText ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* editor = UICodeEditor::New();
	editor->setParent( app.getUI()->getRoot() );
	auto& document = editor->getDocument();
	document.textInput( "hello" );
	auto nextFrame = [&] {
		manager->update();
		recorder->changes.clear();
	};
	nextFrame();

	document.deleteToPreviousChar();
	ASSERT_EQ( recorder->changes.size(), 1u );
	EXPECT_EQ( recorder->changes[0].offset, 4 );
	EXPECT_TRUE( recorder->changes[0].removed == String( "o" ) );
	EXPECT_TRUE( recorder->changes[0].inserted.empty() );
	nextFrame();

	// The quick typing and the deletion form one undo group: undo reinserts "o", then removes
	// "hello"; redo replays both in the original order.
	document.undo();
	ASSERT_EQ( recorder->changes.size(), 2u );
	EXPECT_TRUE( recorder->changes[0].inserted == String( "o" ) );
	EXPECT_TRUE( recorder->changes[0].removed.empty() );
	EXPECT_EQ( recorder->changes[1].offset, 0 );
	EXPECT_TRUE( recorder->changes[1].removed == String( "hello" ) );
	EXPECT_TRUE( document.isEmpty() );
	nextFrame();
	document.redo();
	ASSERT_EQ( recorder->changes.size(), 2u );
	EXPECT_TRUE( recorder->changes[0].inserted == String( "hello" ) );
	EXPECT_TRUE( recorder->changes[1].removed == String( "o" ) );
	EXPECT_TRUE( document.getText() == String( "hell" ) );
	nextFrame();

	// A replacement is a removal followed by an insertion.
	document.setSelection( { { 0, 0 }, { 0, 4 } } );
	document.textInput( "J" );
	ASSERT_EQ( recorder->changes.size(), 2u );
	EXPECT_TRUE( recorder->changes[0].removed == String( "hell" ) );
	EXPECT_TRUE( recorder->changes[1].inserted == String( "J" ) );
	EXPECT_TRUE( document.getText() == String( "J" ) );
}

namespace {

/** Reads the node back from inside each name and description notification, the way a synchronous
 * native observer would. */
class ObservingBackend : public AccessibilityBackend {
  public:
	explicit ObservingBackend( AccessibilityManager& manager ) : mManager( manager ) {}

	std::vector<std::pair<AccessibilityEvent, String>> observed;

	bool isAvailable() const override { return true; }

	bool hasActiveClients() const override { return true; }

	void onEvent( const AccessibilityPendingEvent& event ) override {
		if ( event.type == AccessibilityEvent::NameChanged )
			observed.emplace_back( event.type, mManager.getNodeInfo( event.ref ).name );
		else if ( event.type == AccessibilityEvent::DescriptionChanged )
			observed.emplace_back( event.type, mManager.getNodeInfo( event.ref ).description );
	}

  private:
	AccessibilityManager& mManager;
};

} // namespace

UTEST( Accessibility, IdChangesNotifyOnlyRememberedRelationTargets ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<ObservingBackend>( *manager );
	auto* observer = backend.get();
	manager->setBackend( std::move( backend ) );
	scene->update( Time::Zero );
	ASSERT_TRUE( scene->hasActiveAccessibilityClients() );
	// Ids longer than any small-string buffer.
	const std::string labelId( "field_label_" + std::string( 64, 'l' ) );
	const std::string hintId( "field_hint_" + std::string( 64, 'h' ) );
	const std::string movedId( "moved_" + std::string( 64, 'm' ) );
	const std::string unrelatedId( "unrelated_" + std::string( 64, 'u' ) );
	auto* label = UITextView::New();
	label->setParent( scene->getRoot() );
	label->setId( labelId );
	label->setText( "Name" );
	auto* hint = UITextView::New();
	hint->setParent( scene->getRoot() );
	hint->setId( hintId );
	hint->setText( "Hint" );
	auto* unrelated = UIWidget::New();
	unrelated->setParent( scene->getRoot() );
	unrelated->setId( unrelatedId );
	auto* input = UITextInput::New();
	input->setParent( scene->getRoot() );
	input->setAccessibilityLabelledBy( labelId );
	input->setAccessibilityDescribedBy( hintId );
	const auto ref = manager->getNodeRef( input );
	const auto info = manager->getNodeInfo( ref );
	EXPECT_TRUE( info.name == String( "Name" ) );
	EXPECT_TRUE( info.description == String( "Hint" ) );
	EXPECT_TRUE( manager->isRelationTarget( String::hash( labelId ) ) );
	EXPECT_TRUE( manager->isRelationTarget( String::hash( hintId ) ) );
	EXPECT_FALSE( manager->isRelationTarget( String::hash( unrelatedId ) ) );
	observer->observed.clear();

	// An unreferenced long id changes without notifying anyone.
	unrelated->setId( unrelatedId + "_renamed" );
	unrelated->setId( unrelatedId );
	EXPECT_TRUE( observer->observed.empty() );

	// The observer reads the relation after the rename, not before it.
	label->setId( movedId );
	ASSERT_EQ( observer->observed.size(), 1u );
	EXPECT_EQ( observer->observed[0].first, AccessibilityEvent::NameChanged );
	EXPECT_FALSE( observer->observed[0].second == String( "Name" ) );
	EXPECT_TRUE( observer->observed[0].second == manager->getNodeInfo( ref ).name );
	observer->observed.clear();

	// A missing target becoming available again renames the input through the new id.
	label->setId( labelId );
	ASSERT_EQ( observer->observed.size(), 1u );
	EXPECT_EQ( observer->observed[0].first, AccessibilityEvent::NameChanged );
	EXPECT_TRUE( observer->observed[0].second == String( "Name" ) );
	observer->observed.clear();

	hint->setId( movedId );
	ASSERT_EQ( observer->observed.size(), 1u );
	EXPECT_EQ( observer->observed[0].first, AccessibilityEvent::DescriptionChanged );
	EXPECT_FALSE( observer->observed[0].second == String( "Hint" ) );
	observer->observed.clear();
	hint->setId( hintId );
	ASSERT_EQ( observer->observed.size(), 1u );
	EXPECT_TRUE( observer->observed[0].second == String( "Hint" ) );
}

UTEST( Accessibility, RootOnlyDeletionStillNotifiesRelationDependents ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* root = scene->getRoot();
	auto* label = UITextView::New();
	label->setParent( root );
	label->setId( "root_label" );
	label->setText( "Window name" );
	auto* hint = UITextView::New();
	hint->setParent( root );
	hint->setId( "root_hint" );
	hint->setText( "Window hint" );
	root->setAccessibilityLabelledBy( "root_label" );
	root->setAccessibilityDescribedBy( "root_hint" );
	auto* manager = scene->getAccessibilityManager();
	manager->onNativeClientObserved();
	// The client reads only the root: it is the single widget with an identity.
	const auto ref = manager->getNodeRef( root );
	EXPECT_TRUE( manager->getNodeInfo( ref ).name == String( "Window name" ) );
	manager->clearPendingEvents();

	eeDelete( label );
	EXPECT_TRUE( hasPendingEvent( manager, ref, AccessibilityEvent::NameChanged ) );
	manager->clearPendingEvents();
	eeDelete( hint );
	EXPECT_TRUE( hasPendingEvent( manager, ref, AccessibilityEvent::DescriptionChanged ) );
}

UTEST( Accessibility, SceneLifecycleNeverCreatesAManager ) {
	auto hasManager = []( const UISceneNode* scene ) {
		return scene->getAccessibilityManager() != nullptr;
	};
	for ( auto policy : { AccessibilityPolicy::Disabled, AccessibilityPolicy::Auto } ) {
		auto settings = accessibilityTestSettings();
		settings.accessibilityPolicy = policy;
		UIApplication app( accessibilityTestWindow(), settings );
		ASSERT_NE( app.getUI(), nullptr );
		auto* host = app.getUI();
		auto* secondHost = app.createWindow( accessibilityTestWindow() );
		ASSERT_NE( secondHost, nullptr );
		// Neither host has been updated yet, so neither has a manager.
		ASSERT_FALSE( hasManager( host ) );
		ASSERT_FALSE( hasManager( secondHost ) );

		// Two nesting levels, populated, moved to another host and destroyed.
		auto* nested = UISceneNode::New( app.getWindow() );
		nested->setParent( host->getRoot() );
		auto* inner = UISceneNode::New( app.getWindow() );
		inner->setParent( nested->getRoot() );
		for ( auto* scene : { nested, inner } ) {
			auto* widget = UIWidget::New();
			widget->setParent( scene->getRoot() );
			eeDelete( widget );
			UIPushButton::New()->setParent( scene->getRoot() );
		}
		EXPECT_FALSE( hasManager( host ) );
		nested->setParent( secondHost->getRoot() );
		EXPECT_FALSE( hasManager( host ) );
		EXPECT_FALSE( hasManager( secondHost ) );
		eeDelete( inner );
		eeDelete( nested );
		EXPECT_FALSE( hasManager( host ) );
		EXPECT_FALSE( hasManager( secondHost ) );

		// A Disabled host never gets one, not even from its own updates.
		host->update( Time::Zero );
		EXPECT_EQ( hasManager( host ), policy != AccessibilityPolicy::Disabled );
	}
}

UTEST( Accessibility, ProcessActivityTracksIndependentScenes ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	EXPECT_FALSE( Accessibility::isActive() );
	auto* manager = app.getUI()->getAccessibilityManager();
	manager->onNativeClientObserved();
	EXPECT_TRUE( Accessibility::isActive() );
	auto* otherScene = UISceneNode::New( app.getWindow() );
	otherScene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
	auto* otherManager = otherScene->getAccessibilityManager();
	otherManager->onNativeClientObserved();
	otherManager->onNativeClientObserved();
	// Clearing one scene must not disable hierarchy reporting for the other window.
	app.getUI()->update( Time::Zero );
	EXPECT_FALSE( app.getUI()->hasActiveAccessibilityClients() );
	EXPECT_TRUE( Accessibility::isActive() );
	auto* button = UIPushButton::New();
	button->setParent( otherScene->getRoot() );
	EXPECT_FALSE( otherManager->getPendingEvents().empty() );
	eeDelete( otherScene );
	EXPECT_FALSE( Accessibility::isActive() );
	manager->onNativeClientObserved();
	EXPECT_TRUE( Accessibility::isActive() );
	app.getUI()->update( Time::Zero );
	EXPECT_FALSE( Accessibility::isActive() );
}

UTEST( Accessibility, DormantDeletionInvalidatesExplicitSemanticQueries ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	ASSERT_FALSE( scene->hasActiveAccessibilityClients() );
	for ( bool registerRoot : { false, true } ) {
		if ( registerRoot )
			manager->getRoot();
		auto* group = UIWidget::New();
		group->setParent( scene->getRoot() );
		auto* button = UIPushButton::New();
		button->setParent( group );
		// A sole identity need not be the native root. An unqueried ancestor must still
		// invalidate it, even though no screen reader has ever connected.
		const auto buttonRef = manager->getNodeRef( button );
		// An unrelated manager's teardown must not skip cleanup of this retained identity.
		auto* otherScene = UISceneNode::New( app.getWindow() );
		otherScene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
		otherScene->getAccessibilityManager()->getRoot();
		eeDelete( otherScene );
		auto* unqueried = UIWidget::New();
		unqueried->setParent( scene->getRoot() );
		eeDelete( unqueried );
		EXPECT_TRUE( manager->isValid( buttonRef ) );
		manager->onSubtreeRemoved( group );
		EXPECT_FALSE( manager->isValid( buttonRef ) );
		const auto reboundRef = manager->getNodeRef( button );
		EXPECT_TRUE( manager->isValid( reboundRef ) );
		eeDelete( group );
		EXPECT_FALSE( manager->isValid( reboundRef ) );
		EXPECT_TRUE( manager->getPendingEvents().empty() );

		// Inspector text queries also retain an index without enabling native notifications.
		auto* editor = UICodeEditor::New();
		editor->setParent( scene->getRoot() );
		editor->getDocument().textInput( "First\nSecond" );
		const auto editorRef = manager->getNodeRef( editor );
		EXPECT_TRUE( manager->getNodeInfo( editorRef ).value == String( "First\nSecond" ) );
		eeDelete( editor );
		EXPECT_FALSE( manager->isValid( editorRef ) );
		EXPECT_FALSE( scene->hasActiveAccessibilityClients() );
	}
}

UTEST( Accessibility, DormantReparentingPreservesOnlySameOwnerReferences ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* first = UIWidget::New();
	first->setAccessibilityRole( AccessibilityRole::Group );
	auto* second = UIWidget::New();
	second->setAccessibilityRole( AccessibilityRole::Group );
	auto* carrier = Node::New();
	carrier->setParent( first );
	auto* subtree = UIWidget::New();
	subtree->setAccessibilityRole( AccessibilityRole::Group );
	subtree->setParent( carrier );
	auto* button = UIPushButton::New();
	button->setText( "Move me" );
	button->setParent( subtree );
	auto* editor = UICodeEditor::New();
	editor->setParent( subtree );
	editor->getDocument().textInput( "First\nSecond" );
	const auto subtreeRef = manager->getNodeRef( subtree );
	const auto buttonRef = manager->getNodeRef( button );
	const auto editorRef = manager->getNodeRef( editor );
	const auto firstRef = manager->getNodeRef( first );
	const auto secondRef = manager->getNodeRef( second );
	EXPECT_TRUE( manager->getTextInfo( editorRef ).valid );
	EXPECT_TRUE( manager->getParent( subtreeRef ) == firstRef );
	EXPECT_EQ( manager->getChildren( firstRef ).size(), 1u );
	EXPECT_FALSE( Accessibility::isActive() );

	carrier->setParent( second );
	EXPECT_TRUE( manager->getNodeRef( subtree ) == subtreeRef );
	EXPECT_TRUE( manager->getNodeRef( button ) == buttonRef );
	EXPECT_TRUE( manager->getNodeRef( editor ) == editorRef );
	EXPECT_TRUE( manager->getParent( subtreeRef ) == secondRef );
	EXPECT_TRUE( manager->getChildren( firstRef ).empty() );
	EXPECT_TRUE( manager->getChild( secondRef, 0 ) == subtreeRef );
	subtree->setParent( first );
	EXPECT_TRUE( manager->getParent( subtreeRef ) == firstRef );
	EXPECT_TRUE( manager->getChildren( secondRef ).empty() );
	subtree->setParent( carrier );
	EXPECT_TRUE( manager->getParent( subtreeRef ) == secondRef );
	EXPECT_TRUE( manager->getNodeRef( button ) == buttonRef );

	// Moving between scenes sharing a window is supported; their semantic managers differ.
	auto* otherScene = UISceneNode::New( app.getWindow() );
	otherScene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
	auto* otherManager = otherScene->getAccessibilityManager();
	carrier->setParent( otherScene->getRoot() );
	EXPECT_FALSE( manager->isValid( subtreeRef ) );
	EXPECT_FALSE( manager->isValid( buttonRef ) );
	EXPECT_FALSE( manager->isValid( editorRef ) );
	EXPECT_FALSE( manager->getTextInfo( editorRef ).valid );
	EXPECT_TRUE( manager->getChildren( secondRef ).empty() );
	EXPECT_EQ( button->getUISceneNode(), otherScene );
	EXPECT_EQ( editor->getUISceneNode(), otherScene );
	const auto otherSubtreeRef = otherManager->getNodeRef( subtree );
	const auto otherButtonRef = otherManager->getNodeRef( button );
	const auto otherEditorRef = otherManager->getNodeRef( editor );
	EXPECT_TRUE( otherManager->isValid( otherSubtreeRef ) );
	EXPECT_TRUE( otherManager->isValid( otherButtonRef ) );
	EXPECT_TRUE( otherManager->getParent( otherButtonRef ) == otherSubtreeRef );
	EXPECT_TRUE( otherManager->getTextInfo( otherEditorRef ).valid );
	EXPECT_TRUE( otherManager->getNodeInfo( otherEditorRef ).value == String( "First\nSecond" ) );

	carrier->setParent( first );
	EXPECT_FALSE( otherManager->isValid( otherSubtreeRef ) );
	EXPECT_FALSE( otherManager->isValid( otherButtonRef ) );
	EXPECT_FALSE( otherManager->isValid( otherEditorRef ) );
	const auto returnedRef = manager->getNodeRef( subtree );
	EXPECT_TRUE( manager->isValid( returnedRef ) );
	EXPECT_FALSE( returnedRef == subtreeRef );
	EXPECT_TRUE( manager->getParent( returnedRef ) == firstRef );
	EXPECT_TRUE( manager->getNodeInfo( manager->getNodeRef( button ) ).name ==
				 String( "Move me" ) );
	EXPECT_TRUE( manager->getPendingEvents().empty() );
	EXPECT_TRUE( otherManager->getPendingEvents().empty() );
	EXPECT_FALSE( scene->hasActiveAccessibilityClients() );
	EXPECT_FALSE( otherScene->hasActiveAccessibilityClients() );
	eeDelete( otherScene );
}

UTEST( Accessibility, IndexedInsertionHandlesDestinationChildCountReentrancy ) {
	class IndexedGroup : public UIWidget {
	  public:
		IndexedGroup() : UIWidget( "group" ) { setAccessibilityRole( AccessibilityRole::Group ); }

		using Node::childAddAt;
	};
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* manager = app.getUI()->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	manager->onNativeClientObserved();
	auto* source = UIWidget::New();
	source->setAccessibilityRole( AccessibilityRole::Group );
	auto* destination = eeNew( IndexedGroup, () );
	auto* first = UIPushButton::New();
	first->setParent( destination );
	UIPushButton::New()->setParent( destination );
	UIPushButton::New()->setParent( destination );
	auto* incoming = UIPushButton::New();
	incoming->setParent( source );
	const auto sourceRef = manager->getNodeRef( source );
	const auto destinationRef = manager->getNodeRef( destination );
	const auto incomingRef = manager->getNodeRef( incoming );
	manager->getChildren( sourceRef );
	manager->getChildren( destinationRef );
	bool callbackRan = false;
	const auto listener = destination->on( Event::OnChildCountChanged, [&]( const Event* event ) {
		const auto* change = event->asChildCountChangedEvent();
		if ( !change->removed() && change->child() == incoming ) {
			callbackRan = true;
			// This moves the inserted child from index 1 to index 0 before its arrival is reported.
			first->toFront();
		}
	} );
	recorder->events.clear();
	manager->clearPendingEvents();
	destination->childAddAt( incoming, 1 );
	destination->removeEventListener( listener );
	EXPECT_TRUE( callbackRan );
	EXPECT_EQ( destination->getFirstChild(), incoming );
	EXPECT_EQ( destination->getLastChild(), first );
	EXPECT_TRUE( manager->getNodeRef( incoming ) == incomingRef );
	EXPECT_TRUE( manager->getParent( incomingRef ) == destinationRef );
	EXPECT_TRUE( manager->getChildren( sourceRef ).empty() );
	EXPECT_TRUE( manager->getChild( destinationRef, 0 ) == incomingRef );
	SmallVector<AccessibilityPendingEvent, 2> structural;
	for ( const auto& event : recorder->events ) {
		if ( event.related == incomingRef && ( event.type == AccessibilityEvent::Created ||
											   event.type == AccessibilityEvent::Destroyed ) ) {
			structural.push_back( event );
		}
	}
	ASSERT_EQ( structural.size(), 2u );
	EXPECT_EQ( structural[0].type, AccessibilityEvent::Destroyed );
	EXPECT_TRUE( structural[0].ref == sourceRef );
	EXPECT_EQ( structural[0].index, 0 );
	EXPECT_EQ( structural[1].type, AccessibilityEvent::Created );
	EXPECT_TRUE( structural[1].ref == destinationRef );
	EXPECT_EQ( structural[1].index, 0 );
}

UTEST( Accessibility, DisconnectedClientsOnlyInvalidateOnRemoval ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	scene->update( Time::Zero );
	ASSERT_TRUE( scene->hasActiveAccessibilityClients() );
	auto* group = UIWidget::New();
	group->setParent( scene->getRoot() );
	auto* button = UIPushButton::New();
	button->setParent( group );
	auto* edited = UIPushButton::New();
	edited->setParent( group );
	// The client knows the buttons, not their parent.
	const auto buttonRef = manager->getNodeRef( button );
	const auto editedRef = manager->getNodeRef( edited );

	recorder->active = false;
	scene->update( Time::Zero );
	ASSERT_FALSE( scene->hasActiveAccessibilityClients() );
	recorder->events.clear();
	eeDelete( button );
	manager->onSubtreeRemoved( edited );
	// Identities are gone and the backend detached their wrappers...
	EXPECT_FALSE( manager->isValid( buttonRef ) );
	EXPECT_FALSE( manager->isValid( editedRef ) );
	ASSERT_EQ( recorder->events.size(), 2u );
	for ( const auto& event : recorder->events ) {
		EXPECT_EQ( event.type, AccessibilityEvent::Destroyed );
		EXPECT_FALSE( event.related.isValid() );
	}
	// ...but nothing was queued for a client, and the parent was not resolved to announce it.
	EXPECT_TRUE( manager->getPendingEvents().empty() );

	// A reconnecting client starts from a consistent tree.
	recorder->active = true;
	scene->update( Time::Zero );
	const auto groupRef = manager->getNodeRef( group );
	ASSERT_EQ( manager->getChildCount( groupRef ), 1u );
	EXPECT_TRUE( manager->getChild( groupRef, 0 ) == manager->getNodeRef( edited ) );
	EXPECT_FALSE( manager->getNodeRef( edited ) == editedRef );
}

UTEST( Accessibility, SpinBoxExposesOnlyItselfWithoutHidingItsInput ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto* spin = UISpinBox::New();
	spin->setParent( scene->getRoot() );
	spin->setPixelsSize( 120, 32 );
	spin->setMinValue( 0 );
	spin->setMaxValue( 10 );
	spin->setValue( 4 );
	spin->setAccessibilityLabel( "Copies" );
	scene->update( Time::Zero );
	// The leaf role hides the input; it needs no accessibility metadata of its own.
	EXPECT_FALSE( spin->getTextInput()->isAccessibilityHidden() );
	const auto ref = manager->getNodeRef( spin );
	const auto info = manager->getNodeInfo( ref );
	EXPECT_EQ( info.role, AccessibilityRole::SpinButton );
	EXPECT_TRUE( info.name == String( "Copies" ) );
	EXPECT_TRUE( info.range.valid );
	EXPECT_EQ( info.range.maximum, 10. );
	EXPECT_EQ( std::stod( info.value.toUtf8() ), 4. );
	EXPECT_EQ( manager->getChildCount( ref ), 0u );
	EXPECT_TRUE( manager->hitTest( spin->getTextInput()->getWorldBounds().getCenter() ) == ref );
	spin->getTextInput()->setFocus();
	EXPECT_TRUE( manager->getKeyboardFocusedNode() == ref );
}

UTEST( Accessibility, AriaPropertiesSurviveUntilAClientAttaches ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	// Ids longer than the inline string capacity.
	const std::string labelId( "accessibility-relation-label-with-a-long-identifier" );
	const std::string hintId( "accessibility-relation-hint-with-a-long-identifier" );
	auto* label = UITextView::New();
	label->setParent( scene->getRoot() );
	label->setId( labelId );
	label->setText( "Destination" );
	auto* hint = UITextView::New();
	hint->setParent( scene->getRoot() );
	hint->setId( hintId );
	hint->setText( "Where files are copied" );
	auto* input = UITextInput::New();
	input->setParent( scene->getRoot() );
	auto* status = UITextView::New();
	status->setParent( scene->getRoot() );
	auto* button = UIPushButton::New();
	button->setParent( scene->getRoot() );

	// Set while no client exists.
	input->applyProperty( CSS::StyleSheetProperty( "aria-labelledby", labelId ) );
	input->applyProperty( CSS::StyleSheetProperty( "aria-describedby", hintId ) );
	status->applyProperty( CSS::StyleSheetProperty( "aria-live", "ASSERTIVE" ) );
	button->applyProperty( CSS::StyleSheetProperty( "aria-label", "@string(copy_now, Copy now)" ) );
	EXPECT_TRUE( input->getAccessibilityLabelledBy() == labelId );
	EXPECT_EQ( status->getAccessibilityLive(), AccessibilityLive::Assertive );
	status->applyProperty( CSS::StyleSheetProperty( "aria-live", "Polite" ) );
	EXPECT_EQ( status->getAccessibilityLive(), AccessibilityLive::Polite );

	// A client attaching later reads all of it.
	manager->onNativeClientObserved();
	auto info = manager->getNodeInfo( manager->getNodeRef( input ) );
	EXPECT_TRUE( info.name == String( "Destination" ) );
	EXPECT_TRUE( info.description == String( "Where files are copied" ) );
	EXPECT_TRUE( manager->getNodeInfo( manager->getNodeRef( button ) ).name ==
				 String( "Copy now" ) );

	// Reapplying unchanged values reports nothing.
	manager->clearPendingEvents();
	input->applyProperty( CSS::StyleSheetProperty( "aria-labelledby", labelId ) );
	input->applyProperty( CSS::StyleSheetProperty( "aria-describedby", hintId ) );
	button->applyProperty( CSS::StyleSheetProperty( "aria-label", "@string(copy_now, Copy now)" ) );
	status->applyProperty( CSS::StyleSheetProperty( "aria-live", "polite" ) );
	EXPECT_TRUE( manager->getPendingEvents().empty() );

	// Resetting to empty removes the metadata.
	input->applyProperty( CSS::StyleSheetProperty( "aria-labelledby", "" ) );
	button->applyProperty( CSS::StyleSheetProperty( "aria-label", "" ) );
	status->applyProperty( CSS::StyleSheetProperty( "aria-live", "off" ) );
	EXPECT_TRUE( input->getAccessibilityLabelledBy().empty() );
	EXPECT_EQ( status->getAccessibilityLive(), AccessibilityLive::Off );
	EXPECT_TRUE( manager->getNodeInfo( manager->getNodeRef( button ) ).name.empty() );
}

UTEST( Accessibility, DisconnectReleasesQueriedRowsAndReconnectsFresh ) {
	UIApplication app( accessibilityTestWindow(), accessibilityTestSettings() );
	ASSERT_NE( app.getUI(), nullptr );
	auto* scene = app.getUI();
	auto* manager = scene->getAccessibilityManager();
	auto backend = std::make_unique<RecordingBackend>();
	auto* recorder = backend.get();
	manager->setBackend( std::move( backend ) );
	scene->update( Time::Zero );
	auto model = std::make_shared<AccessibilityRowsModel>( 6 );
	auto* list = UIListView::New();
	list->setParent( scene->getRoot() );
	list->setModel( model );
	const auto listRef = manager->getNodeRef( list );
	ASSERT_EQ( manager->getChildCount( listRef ), 6u );
	for ( size_t row = 0; row < 6; ++row )
		manager->getChild( listRef, row );
	const auto staleRow = manager->getChild( listRef, 3 );
	ASSERT_TRUE( manager->isValid( staleRow ) );
	// A registration made outside accessibility, sharing row 3's handle.
	Models::PersistentModelIndex probe( model->index( 3 ) );
	EXPECT_EQ( model->persistentCount(), 6u );

	recorder->active = false;
	scene->update( Time::Zero );
	// The client's rows are gone and their handles released; the probe's survives.
	EXPECT_FALSE( manager->isValid( staleRow ) );
	EXPECT_EQ( model->persistentCount(), 1u );
	model->insertAt( 0, 5 );
	EXPECT_EQ( probe.row(), 4 );

	recorder->active = true;
	scene->update( Time::Zero );
	ASSERT_EQ( manager->getChildCount( listRef ), 7u );
	const auto freshRow = manager->getChild( listRef, 4 );
	EXPECT_TRUE( manager->isValid( freshRow ) );
	EXPECT_FALSE( freshRow == staleRow );
	EXPECT_TRUE( manager->getNodeInfo( freshRow ).name == String( "40" ) );
	EXPECT_FALSE( manager->isValid( staleRow ) );
}
