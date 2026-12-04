#ifndef EE_UI_TOOLS_UIDIFFVIEW_HPP
#define EE_UI_TOOLS_UIDIFFVIEW_HPP

#include <atomic>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uiselectbutton.hpp>
#include <eepp/ui/widgetcommandexecuter.hpp>
#include <memory>

namespace EE {

namespace Graphics {
class Sprite;
}

namespace UI {

class UIScrollView;
class UIPushButton;
class UITextView;

namespace Tools {

class UIImageViewer;
class UIDiffEditorPlugin;
class UIMultiDiffView;

class EE_API UIDiffView : public UIWidget, public WidgetCommandExecuter {
  public:
	class PreparedMultiFileDiff;

	enum class ViewMode { Unified, SideBySide };
	enum class SubLineDiffAlgorithm { LCS, SES };

	/** Default height limit in dp for wrap-content image diffs. Set max-height to override it. */
	static constexpr int DefaultImagePreviewMaxHeight = 400;

	static UIDiffView* New();

	static UIScrollView* NewMultiFileDiffViewer( const std::string& patchText,
												 const std::string& repoPath = "",
												 ViewMode viewMode = ViewMode::Unified,
												 bool interactiveFileHeaders = false );

	static UIScrollView*
	NewMultiFileDiffViewer( std::shared_ptr<PreparedMultiFileDiff> preparedDiff,
							const std::string& repoPath = "", ViewMode viewMode = ViewMode::Unified,
							bool interactiveFileHeaders = false );

	/**
	 * Parses patches and computes sub-line changes without touching UI, documents, or syntax
	 * definitions. This is safe to run on a worker thread. Returns null when cancelled.
	 */
	static std::shared_ptr<PreparedMultiFileDiff>
	prepareMultiFileDiff( const std::string& patchText,
						  const std::shared_ptr<std::atomic_bool>& cancelled = {} );

	static std::vector<std::string> splitDiff( const std::string& multiFileDiff );

	static bool isMultiFileDiff( const std::string& diff );

	static std::vector<UIDiffView*> multiFileDiffViews( UIScrollView* multiDiff );

	static void setMultiFileViewMode( UIScrollView* multiDiff, ViewMode mode );

	static void setMultiFileCollapsed( UIScrollView* multiDiff, bool collapsed );

	virtual ~UIDiffView();

	virtual Uint32 getType() const override;

	virtual bool isType( const Uint32& type ) const override;

	void loadFromPatch( const std::string& patchText, const std::string& originalFilePath = "",
						const std::string& oldFilePath = "", const std::string& repoPath = "" );

	void loadFromStrings( const std::string& oldText, const std::string& newText,
						  const std::string& originalFilePath = "" );

	void loadFromFile( const std::string& oldFilePath, const std::string& newFilePath );

	UICodeEditor* getEditor() const { return mEditor; }

	UICodeEditor* getLeftEditor() const { return mLeftEditor; }

	UICodeEditor* getRightEditor() const { return mRightEditor; }

	UIImageViewer* getLeftImageViewer() const { return mLeftImageViewer; }

	UIImageViewer* getRightImageViewer() const { return mRightImageViewer; }

	enum class DiffLineType { Common, Added, Removed, Header };

	struct DiffLine {
		DiffLineType type{ DiffLineType::Common };
		String text;
		Int64 oldLineNum{ 0 };
		Int64 newLineNum{ 0 };
		std::vector<TextRange> subLineChanges;
	};

	const std::vector<DiffLine>& getDiffLines() const { return mLines; }

	const std::vector<size_t>& getViewLines() const { return mViewLines; }

	void setViewMode( ViewMode mode );

	ViewMode getViewMode() const { return mViewMode; }

	void setViewModeToggleVisible( bool visible );

	bool isViewModeToggleVisible() const { return mViewModeToggleVisible; }

	void setCompleteView( bool complete );

	bool isCompleteView() const { return mShowCompleteView; }

	void setCompleteViewToggleVisible( bool visible );

	bool isCompleteViewToggleVisible() const { return mCompleteViewToggleVisible; }

	void setSubLineDiffAlgorithm( SubLineDiffAlgorithm algo );

	SubLineDiffAlgorithm getSubLineDiffAlgorithm() const { return mSubLineDiffAlgorithm; }

	void setSyntaxColorScheme( const SyntaxColorScheme& colorScheme );

	void setHeadersVisible( bool visible );

	void setInteractiveFileHeader( bool enabled );

	bool isInteractiveFileHeader() const { return mInteractiveFileHeader; }

	void setCollapsed( bool collapsed );

	bool isCollapsed() const { return mCollapsed; }

	bool areHeadersVisible() const { return mHeadersVisible; }

	const String& getFileName() const { return mFileName; }

	const String& getFileDisplayName() const { return mFileDisplayName; }

	const String& getFileDisplayPath() const { return mFileDisplayPath; }

	const String& getAddedLinesText() const { return mAddedLinesText; }

	const String& getRemovedLinesText() const { return mRemovedLinesText; }

	bool isImageDiff() const { return mIsImageDiff; }

	void setAutoDeleteOldTempImage( bool set ) { mAutoDeleteOldTempImage = set; }

  protected:
	struct PreparedPatch;

	UICodeEditor* mEditor{ nullptr };
	UICodeEditor* mLeftEditor{ nullptr };
	UICodeEditor* mRightEditor{ nullptr };
	UIImageViewer* mLeftImageViewer{ nullptr };
	UIImageViewer* mRightImageViewer{ nullptr };
	UIImageViewer* mDiffImageViewer{ nullptr };
	UISelectButton* mModeToggle{ nullptr };
	UISelectButton* mCompleteViewToggle{ nullptr };
	Sprite* mSprite{ nullptr };
	std::unique_ptr<UIDiffEditorPlugin> mPlugin;
	std::unique_ptr<UIDiffEditorPlugin> mLeftPlugin;
	std::unique_ptr<UIDiffEditorPlugin> mRightPlugin;
	std::vector<DiffLine> mLines;
	std::vector<size_t> mViewLines;
	ViewMode mViewMode{ ViewMode::Unified };
	SubLineDiffAlgorithm mSubLineDiffAlgorithm{ SubLineDiffAlgorithm::LCS };
	bool mViewModeToggleVisible{ true };
	bool mShowCompleteView{ false };
	bool mCompleteViewToggleVisible{ true };
	bool mHeadersVisible{ false };
	bool mIsImageDiff{ false };
	bool mAutoDeleteOldTempImage{ false };
	bool mCollapsed{ false };
	bool mInteractiveFileHeader{ false };
	std::shared_ptr<SyntaxDefinition> mSyntaxDef;
	String mFileName;
	String mFileDisplayName;
	String mFileDisplayPath;
	String mAddedLinesText;
	String mRemovedLinesText;
	std::string mImageDiffOldPath;
	std::string mImageDiffNewPath;

	friend class UIMultiDiffView;

	UIDiffView();

	virtual void onSizePolicyChange() override;

	virtual void onAutoSize() override;

	virtual void onSizeChange() override;

	virtual Uint32 onKeyDown( const KeyEvent& event ) override;

	void createEditor( UICodeEditor*& editor, std::unique_ptr<UIDiffEditorPlugin>& plugin );

	void syncScroll( UICodeEditor* source, UICodeEditor* target, bool emitEvent = false );

	void updateModeButton();

	void computeSubLineDiff( DiffLine& oldLine, DiffLine& newLine );

	static PreparedPatch preparePatch( const std::string& patchText,
									   const std::string& originalFilePath,
									   SubLineDiffAlgorithm algorithm,
									   const std::shared_ptr<std::atomic_bool>& cancelled );

	void loadPreparedPatch( PreparedPatch&& patch, const std::string& originalFilePath,
							const std::string& oldFilePath, const std::string& repoPath );

	void updateEditorsText();

	bool isViewLine( size_t line ) const;

	void appendEditorLine( String& text, const DiffLine& line, const UICodeEditor* editor ) const;

	void updateButtonsText();

	void updateButtonsVisibility();

	UIImageViewer* createImageViewer();

	void resetImageViewers();

	bool loadImageDiffFromPaths( const std::string& oldFilePath, const std::string& newFilePath );

	void updateImageDiffView();

	void resetToTextDiffView();

	void imageDisplayState( bool& displayDiffImage, bool& displayLeftImage );

	void updateImagesPosAndSize();

	void updateFileHeaderInfo();

  private:
	class MultiFileScrollView;
};

class EE_API UIMultiDiffView : public UILinearLayout {
  public:
	static UIMultiDiffView* New( const std::string& patchText, const std::string& repoPath = "",
								 UIDiffView::ViewMode viewMode = UIDiffView::ViewMode::Unified,
								 bool interactiveFileHeaders = false );

	static UIMultiDiffView* New( std::shared_ptr<UIDiffView::PreparedMultiFileDiff> preparedDiff,
								 const std::string& repoPath = "",
								 UIDiffView::ViewMode viewMode = UIDiffView::ViewMode::Unified,
								 bool interactiveFileHeaders = false );

	const std::vector<UIDiffView*>& getDiffViews() const { return mDiffViews; }

	UIScrollView* getScrollView() const { return mScrollView; }

	void showFindReplace();

	void setViewMode( UIDiffView::ViewMode mode );

	UIDiffView::ViewMode getViewMode() const { return mViewMode; }

	void setCollapsed( bool collapsed );

	bool isCollapsed() const { return mCollapsed; }

	void setToolbarVisible( bool visible );

	bool isToolbarVisible() const;

	size_t getFileCount() const { return mFileCount; }

	size_t getAddedLines() const { return mAddedLines; }

	size_t getRemovedLines() const { return mRemovedLines; }

  protected:
	UILinearLayout* mToolbar{ nullptr };
	UIPushButton* mFilesToggle{ nullptr };
	UIPushButton* mModeToggle{ nullptr };
	UITextView* mFilesStatus{ nullptr };
	UIScrollView* mScrollView{ nullptr };
	std::vector<UIDiffView*> mDiffViews;
	UIDiffView::ViewMode mViewMode{ UIDiffView::ViewMode::Unified };
	size_t mFileCount{ 0 };
	size_t mAddedLines{ 0 };
	size_t mRemovedLines{ 0 };
	bool mCollapsed{ false };

	UIMultiDiffView();

	void load( std::shared_ptr<UIDiffView::PreparedMultiFileDiff> preparedDiff,
			   const std::string& repoPath, UIDiffView::ViewMode viewMode,
			   bool interactiveFileHeaders );

	void updateFilesToggle();

	void updateModeToggle();

	void updateStatus();

	virtual Uint32 onKeyDown( const KeyEvent& event ) override;

	virtual void onThemeLoaded() override;
};

} // namespace Tools
} // namespace UI
} // namespace EE

#endif // EE_UI_TOOLS_UIDIFFVIEW_HPP
