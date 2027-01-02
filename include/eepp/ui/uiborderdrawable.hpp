#ifndef EE_UI_UIBORDERDRAWABLE_HPP
#define EE_UI_UIBORDERDRAWABLE_HPP

#include <eepp/graphics/drawable.hpp>
#include <eepp/graphics/vertexbuffer.hpp>
#include <eepp/math/rect.hpp>
#include <eepp/ui/border.hpp>

namespace EE { namespace UI {

class UINode;

class EE_API UIBorderDrawable : public Drawable {
  public:
	static UIBorderDrawable* New( const UINode* owner );

	UIBorderDrawable( const UINode* owner );

	virtual ~UIBorderDrawable();

	virtual Sizef getSize();

	virtual Sizef getPixelsSize();

	virtual void draw();

	virtual void draw( const Vector2f& position );

	virtual void draw( const Vector2f& position, const Sizef& size );

	virtual bool isStateful();

	/** Set the line width to draw primitives */
	virtual void setLineWidth( const Float& width );

	/** @return The line with to draw primitives */
	Float getLineWidth() const;

	Int32 getRadius() const;

	void setRadius( const Int32& radius );

	/** The color set to each side, without the alpha of the widget that it's drawn with. */
	Color getColorLeft() const;

	void setColorLeft( const Color& colorLeft );

	Color getColorRight() const;

	void setColorRight( const Color& colorRight );

	Color getColorTop() const;

	void setColorTop( const Color& colorTop );

	Color getColorBottom() const;

	void setColorBottom( const Color& colorBottom );

	const BorderType& getBorderType() const;

	void setBorderType( const BorderType& borderType );

	void invalidate();

	void setLeftWidth( const std::string& leftWidth );

	void setRightWidth( const std::string& rightWidth );

	void setTopWidth( const std::string& topWidth );

	void setBottomWidth( const std::string& bottomWidth );

	void setLeftStyle( const std::string& style );

	void setRightStyle( const std::string& style );

	void setTopStyle( const std::string& style );

	void setBottomStyle( const std::string& style );

	void setTopLeftRadius( const std::string& radius );

	void setTopRightRadius( const std::string& radius );

	void setBottomLeftRadius( const std::string& radius );

	void setBottomRightRadius( const std::string& radius );

	/** The lengths of a border, each held as text and resolved against the owner. */
	enum BorderPart : Uint8 {
		LeftWidth = 1 << 0,
		RightWidth = 1 << 1,
		TopWidth = 1 << 2,
		BottomWidth = 1 << 3,
		TopLeftRadius = 1 << 4,
		TopRightRadius = 1 << 5,
		BottomLeftRadius = 1 << 6,
		BottomRightRadius = 1 << 7,
		AllParts = 0xFF
	};

	/**
	 * @param parts The BorderPart lengths to bring up to date. Until the border is drawn each one
	 * is parsed and resolved on every call, so ask only for what is read: 0 for the styles and
	 * colors.
	 */
	const Borders& getBorders( Uint8 parts = AllParts ) const;

	Rectf getBorderBoxDiff() const;

	bool isSmooth() const;

	void setSmooth( bool smooth );

  protected:
	/** Redraws the owner. Only for style changes: drawing also updates this drawable. */
	void invalidateOwner();

	const UINode* mOwner;
	Graphics::VertexBufferUniquePtr mVertexBuffer;
	//! Antialiased rounded border (indexed triangles), used instead of mVertexBuffer when set.
	Graphics::VertexBufferUniquePtr mRoundedBuffer;
	mutable Borders mBorders;
	BorderStr mBorderStr;
	BorderType mBorderType;
	Sizef mSize;
	bool mNeedsUpdate : 1;
	bool mColorNeedsUpdate : 1;
	mutable bool mHasBorder : 1;
	bool mSmooth : 1 { false };
	bool mRounded : 1 { false };

	virtual void onAlphaChange();

	virtual void onColorFilterChange();

	virtual void onPositionChange();

	void update();

	void updateBorders( Uint8 parts = AllParts ) const;
};

}} // namespace EE::UI

#endif // EE_UI_UIBORDERDRAWABLE_HPP
