#ifndef EE_UI_UITREEVIEW_HPP
#define EE_UI_UITREEVIEW_HPP

#include <eepp/ui/abstract/uiabstracttableview.hpp>
#include <eepp/ui/uiicon.hpp>
#include <eepp/ui/uitablerow.hpp>

using namespace EE::UI::Abstract;

namespace EE { namespace UI {

class UITableRow;

class EE_API UITreeViewCell : public UITableCell {
  public:
	static UITreeViewCell* New() { return eeNew( UITreeViewCell, () ); }

	Uint32 getType() const { return UI_TYPE_TREEVIEW_CELL; }

	bool isType( const Uint32& type ) const;

	UIImage* getImage() const { return mImage; }

	Rectf calculatePadding() const;

	void setIndentation( const Float& indent );

	const Float& getIndentation() const { return mIndent; }

  protected:
	mutable UIImage* mImage{ nullptr };
	Float mIndent{ 0 };

	UITreeViewCell( const std::function<UITextView*( UIPushButton* )>& newTextViewCb = nullptr );

	virtual UIWidget* getExtraInnerWidget() const;
};

class EE_API UITreeView : public UIAbstractTableView {
  public:
	static UITreeView* New();

	virtual ~UITreeView();

	Uint32 getType() const;

	bool isType( const Uint32& type ) const;

	const Float& getIndentWidth() const;

	void setIndentWidth( const Float& indentWidth );

	virtual Sizef getContentSize() const;

	virtual void drawChildren();

	virtual Node* overFind( const Vector2f& point );

	bool isExpanded( const ModelIndex& index ) const;

	std::vector<ModelIndex> getVisibleModelIndexes() const;

	void setExpanded( const std::vector<ModelIndex>& index, bool expanded );

	void setExpanded( const ModelIndex& index, bool expanded );

	void expandAll( const ModelIndex& index = {} );

	void collapseAll( const ModelIndex& index = {} );

	virtual void selectAll();

	UIIcon* getExpandIcon() const;

	void setExpandedIcon( UIIcon* expandIcon );

	void setExpandedIcon( const std::string& expandIcon );

	UIIcon* getContractIcon() const;

	void setContractedIcon( UIIcon* contractIcon );

	void setContractedIcon( const std::string& contractIcon );

	bool getExpandersAsIcons() const;

	void setExpandersAsIcons( bool expandersAsIcons );

	Float getMaxColumnContentWidth( const size_t& colIndex, bool bestGuess = false );

	const size_t& getExpanderIconSize() const;

	void setExpanderIconSize( const size_t& expanderSize );

	virtual ModelIndex findRowWithText(
		const std::string& text, const bool& caseSensitive = false,
		FindRowWithTextMatchKind matchKind = FindRowWithTextMatchKind::StartsWith ) const;

	ModelIndex openRowWithPath( std::string path, bool selectOpenedRow = true );

	virtual ModelIndex openRowWithPath( const std::vector<std::string>& pathTree,
										bool selectOpenedRow = true );

	virtual void setSelection( const ModelIndex& index, bool scrollToSelection = true,
							   bool openModelIndexTree = true );

	virtual void openModelIndexParentTree( const ModelIndex& index );

	bool tryOpenModelIndex( const ModelIndex& index, bool forceUpdate = true );

	void updateContentSize();

	virtual void onOpenTreeModelIndex( const ModelIndex& index, bool open );

	bool getDisableCellClipping() const;

	void setDisableCellClipping( bool disableCellClipping );

	void clearViewMetadata();

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	virtual void setTableFlags( Uint32 flags );

  protected:
	virtual void onPixelDensityChange( Float oldDensity, Float newDensity );

	enum class IterationDecision {
		Continue,
		Break,
		Stop,
	};

	static constexpr Float DefaultIndentWidth = 6.f;
	static constexpr Float DefaultExpanderIconSize = 12.f;
	Float mIndentWidth;
	Sizef mContentSize;
	UIIcon* mExpandIcon{ nullptr };
	UIIcon* mContractIcon{ nullptr };
	size_t mExpanderIconSize{ 16 };
	Uint8 mDensityDefaultTreeMetrics{ 3 };
	bool mExpandersAsIcons{ false };
	bool mDisableCellClipping{ false };

	UITreeView();

	virtual void createOrUpdateColumns( bool resetColumnData );

	struct MetadataForIndex {
		bool open{ false };
	};

	typedef std::function<IterationDecision( const int&, const ModelIndex&, const size_t&,
											 const double& )>
		TreeViewCallback;

	mutable std::unordered_map<void*, MetadataForIndex> mViewMetadata;

	virtual size_t getItemCount() const;

	std::vector<ModelIndex> getSelectionRange( const ModelIndex& start,
											   const ModelIndex& end ) const;

	UITreeView::MetadataForIndex& getIndexMetadata( const ModelIndex& index ) const;

	virtual void onColumnSizeChange( const size_t& colIndex, bool fromUserInteraction = false );

	virtual void onModelIndexDeleted( const void* internalData );

	virtual UIWidget* updateCell( const Vector2<Int64>& posIndex, const ModelIndex& index,
								  const size_t& indentLevel, const double& yOffset );

	virtual UIWidget* createCell( UIWidget* rowWidget, const ModelIndex& index );

	virtual Uint32 onKeyDown( const KeyEvent& event );

	void setAllExpanded( const ModelIndex& index = {}, bool expanded = true );

	virtual UIWidget* setupCell( UITableCell* widget, UIWidget* rowWidget,
								 const ModelIndex& index );

	virtual void onModelSelectionChange();

	virtual void bindNavigationClick( UIWidget* widget );

	struct TraverseTreeVars {
		UITreeView::TreeViewCallback callback;
		const Model& model;
		int indentLevel = 0;
		double yOffset = 0;
		int rowIndex = -1;
		Float rowHeight = 0;
	};

	IterationDecision traverseIndex( TraverseTreeVars& v, const ModelIndex& index ) const;

	void traverseTree( TreeViewCallback ) const;
};

}} // namespace EE::UI

#endif // EE_UI_UITREEVIEW_HPP
