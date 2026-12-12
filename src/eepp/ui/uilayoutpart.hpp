#ifndef EE_UI_UILAYOUTPART_HPP
#define EE_UI_UILAYOUTPART_HPP

#include <eepp/ui/uiwidget.hpp>
#include <functional>

namespace EE { namespace UI {

/** A part of a composite widget, such as a slider's thumb or a spin box's button, that its owner
 * sizes and places from the part's style: its minimum size, margins and size policies. The owner
 * is told when the style changes any of them, as when a theme replaces another. A minimum size
 * only ever grows a widget and a margin or policy moves nothing by itself, so without this the
 * part would keep the previous theme's geometry. */
class EE_API UILayoutPart : public UIWidget {
  public:
	static UILayoutPart* NewWithTag( const std::string& tag,
									 std::function<void()> onLayoutChange ) {
		return eeNew( UILayoutPart, ( tag, std::move( onLayoutChange ) ) );
	}

	/** The minimum size in pixels, from the style or given from code, whichever is larger. */
	Sizef getLayoutMinSizePx() const {
		const Sizef style( getMinSizePx() );
		const Sizef code( PixelDensity::dpToPx( getCurMinSize() ) );
		return { eemax( style.getWidth(), code.getWidth() ),
				 eemax( style.getHeight(), code.getHeight() ) };
	}

	bool applyProperty( const StyleSheetProperty& attribute ) override {
		// In pixels, which the owner places the part in: lengths in px can differ by a pixel and
		// still round to the same dp.
		const Sizef minSize( getLayoutMinSizePx() );
		const Rectf margin( getLayoutPixelsMargin() );
		const SizePolicy widthPolicy( getLayoutWidthPolicy() );
		const SizePolicy heightPolicy( getLayoutHeightPolicy() );
		const bool applied = UIWidget::applyProperty( attribute );
		if ( mOnLayoutChange &&
			 ( minSize != getLayoutMinSizePx() || margin != getLayoutPixelsMargin() ||
			   widthPolicy != getLayoutWidthPolicy() ||
			   heightPolicy != getLayoutHeightPolicy() ) ) {
			mNotifiedMinSize = getLayoutMinSizePx();
			mOnLayoutChange();
		}
		return applied;
	}

  protected:
	std::function<void()> mOnLayoutChange;
	// The minimum size the owner last heard of.
	Sizef mNotifiedMinSize;

	void onSizeChange() override {
		UIWidget::onSizeChange();
		// A minimum given from code, rather than by the style, shows when it grows the part.
		if ( mOnLayoutChange && getLayoutMinSizePx() != mNotifiedMinSize ) {
			mNotifiedMinSize = getLayoutMinSizePx();
			mOnLayoutChange();
		}
	}

	UILayoutPart( const std::string& tag, std::function<void()> onLayoutChange ) :
		UIWidget( tag ), mOnLayoutChange( std::move( onLayoutChange ) ) {}
};

}} // namespace EE::UI

#endif
