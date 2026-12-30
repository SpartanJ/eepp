#ifndef EE_GRAPHICS_UILAYOUT_HPP
#define EE_GRAPHICS_UILAYOUT_HPP

#include <eepp/ui/uiwidget.hpp>

namespace EE { namespace UI {

class GridLayouter;

class EE_API UILayout : public UIWidget {
  public:
	struct Metrics {
		Uint64 autoSizeChildren{ 0 };
		Uint64 childCountChanges{ 0 };
		Uint64 flexItemLayouts{ 0 };
		Uint64 invalidations{ 0 };
		Uint64 richTextRebuilds{ 0 };
		Uint64 synchronousUpdates{ 0 };
		Uint64 treeUpdates{ 0 };
	};

	virtual Uint32 getType() const { return UI_TYPE_LAYOUT; }

	virtual bool isType( const Uint32& type ) const {
		return UILayout::getType() == type || UIWidget::isType( type );
	}

	virtual const Sizef& getSize() const;

	virtual void updateLayout();

	bool isGravityOwner() const;

	void setGravityOwner( bool gravityOwner );

	virtual bool isPacking() const { return mPacking; }

	bool isLayoutDirty() const { return mDirtyLayout; }

	void onAutoSizeChild( UIWidget* child );

	void setLayoutDirty();

	void setLayoutDirty( LayoutInvalidationFlags reasons );

	static void resetMetrics();

	static Metrics getMetrics();

	static void setMetricsEnabled( bool enabled );

	static void countRichTextRebuild();

	static void countFlexItemLayout();

  protected:
	friend class GridLayouter;
	friend class UISceneNode;
	friend class UILayouter;

	UnorderedSet<UILayout*> mLayouts;
	bool mDirtyLayout{ false };
	LayoutInvalidationFlags mDirtyReasons{ 0 };
	LayoutInvalidationFlags mCurrentLayoutReasons{ 0 };
	// True only while updateLayoutTree() is actively updating this layout and walking its
	// descendants. This is intentionally narrower than mDirtyLayout: code that receives layout
	// notifications can use it to distinguish "already scheduled for a future pass" from
	// "currently rebuilding/positioning children, so re-entering now would duplicate work."
	bool mUpdatingLayoutTree{ false };
	bool mPacking{ false };
	bool mGravityOwner{ false };
	/** Where the last range drawn started. Only valid while mSubtreeFit is DrawnInColumn or
	 * DrawnInRow, which any change to the children resets. */
	Node* mFirstDrawn{ nullptr };

	explicit UILayout( const std::string& tag );

	/**
	 * Draws the children in view. When they advance along one axis, as in a linear layout or in
	 * block flow, the ones out of view aren't even visited: the walk starts from where the last
	 * one did and stops after the last child in view, so it costs what is seen plus what was
	 * scrolled since.
	 */
	virtual void drawChildren();

	void findChildrenOrder();

	bool drawChildrenInView();

	virtual void onSizeChange();

	virtual void onPaddingChange();

	virtual void onParentSizeChange( const Vector2f& SizeChange );

	virtual void onChildCountChange( Node* child, const bool& removed );

	virtual void onLayoutUpdate();

	virtual void onUISceneNodeChange( UISceneNode* scene );

	virtual void tryUpdateLayout();

	virtual void updateLayoutTree();

	virtual void updateLayoutWrappingContents();

	bool setMatchParentIfNeededVerticalGrowth();
};

}} // namespace EE::UI

#endif
