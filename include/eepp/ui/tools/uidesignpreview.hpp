#ifndef EE_UI_TOOLS_UIDESIGNPREVIEW_HPP
#define EE_UI_TOOLS_UIDESIGNPREVIEW_HPP

#include <eepp/network/uri.hpp>
#include <eepp/ui/tools/designproject.hpp>
#include <eepp/ui/uitheme.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <memory>

namespace EE { namespace UI { namespace Tools {

class DesignPreviewController;

/** Live preview of a native layout. Owns a nested scene with its resources, and the session that
 * decides what it shows: destroying the view ends the session. Never owns editor documents.
 * Create and configure it on the UI thread with its host scene current. */
class EE_API UIDesignPreview : public UIWidget {
  public:
	struct StyleSource {
		Network::URI uri;
		std::string contents;
	};

	static UIDesignPreview* New();

	virtual ~UIDesignPreview();

	virtual Uint32 getType() const override;

	virtual bool isType( const Uint32& type ) const override;

	/** The session of this view. Use it to open sources and to change any setting. */
	DesignPreviewController& getController() const;

	/** Borrowed access for inspection and preview interaction. */
	UISceneNode* getPreviewScene() const;

  protected:
	explicit UIDesignPreview();

	virtual void scheduledUpdate( const Time& time ) override;

	virtual void onSizeChange() override;

  private:
	friend class DesignPreviewController;
	struct Impl;
	std::unique_ptr<Impl> mImpl;

	/** Validates XML before retiring the previous document. Resources, when supplied, replace
	 * project assets after retiring widgets that borrow them. All relative URLs retain source URIs.
	 * The stylesheet of the base theme, when used, is applied before the other styles.
	 */
	bool loadDocument( const Network::URI& layoutURI, const std::string& xml,
					   const SmallVector<StyleSource, 4>& styles, std::string& error,
					   bool useThemeStyleSheet, const DesignProject::Resources* resources );

	void setBaseTheme( UIThemePtr theme );

	/** Positive dimensions select a fixed logical viewport, scaled down and centered to fit.
	 * Other dimensions use the view's available size without scaling. */
	void setViewportSize( Sizef size );

	void clear();

	void updateViewport();

	void clearDocument();

	void clearResources();

	void loadResources( const DesignProject::Resources& resources );
};

}}} // namespace EE::UI::Tools

#endif
