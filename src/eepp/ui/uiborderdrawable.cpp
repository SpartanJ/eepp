#include <cmath>
#include <eepp/config.hpp>
#include <eepp/core/memorymanager.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/vertexbuffer.hpp>
#include <eepp/ui/uiborderdrawable.hpp>
#include <eepp/ui/uinode.hpp>
#include <string>

#include <eepp/ui/roundedgeometry.hpp>

namespace EE { namespace UI {

UIBorderDrawable* UIBorderDrawable::New( const UINode* owner ) {
	return eeNew( UIBorderDrawable, ( owner ) );
}

UIBorderDrawable::UIBorderDrawable( const UINode* owner ) :
	Drawable( UIBORDERDRAWABLE ),
	mOwner( owner ),
	mVertexBuffer(
		VertexBuffer::NewVertexArray( VERTEX_FLAGS_PRIMITIVE, PRIMITIVE_TRIANGLE_STRIP ) ),
	mBorderType( BorderType::Inside ),
	mNeedsUpdate( false ),
	mColorNeedsUpdate( false ),
	mHasBorder( false ) {}

UIBorderDrawable::~UIBorderDrawable() = default;

void UIBorderDrawable::draw() {
	draw( mPosition, mSize );
}

void UIBorderDrawable::draw( const Vector2f& position ) {
	draw( position, mSize );
}

void UIBorderDrawable::draw( const Vector2f& position, const Sizef& size ) {
	mPosition = position;

	if ( mSize != size ) {
		mSize = size;
		mNeedsUpdate = true;
	}

	// TODO: Implement color update.
	if ( mNeedsUpdate || mColorNeedsUpdate ) {
		update();
	}

	if ( mHasBorder ) {
		if ( mRounded ) {
			// A rounded border carries its own coverage ramp: drawn without polygon smoothing,
			// even when the caller enabled it.
			RoundedGeometry::drawAt( mRoundedBuffer.get(), mPosition );
		} else {
			bool isPolySmooth = GLi->isPolygonSmooth();

			if ( mSmooth )
				GLi->polygonSmooth( true );

			mVertexBuffer->bind();
			GLi->translatef( mPosition.x, mPosition.y, 0 );
			mVertexBuffer->draw();
			GLi->translatef( -mPosition.x, -mPosition.y, 0 );
			mVertexBuffer->unbind();

			if ( mSmooth && !isPolySmooth )
				GLi->polygonSmooth( isPolySmooth );
		}

		// Patterned sides currently use axis-aligned primitives and therefore only render correctly
		// when all border radii are zero. Rounded dotted/dashed borders need path-aware segments.
		// CSS leaves the exact dash/gap algorithm to the user agent. Use one-border-width dot
		// segments or three-width dashes with an equal-sized gap, centered along each side so any
		// remainder is shared by both ends. Rectangular dot segments intentionally match browser
		// rasterization for thin borders, where a nominal round dot resolves to a square pixel.
		// TODO: Build and retain the segment geometry during update() instead of regenerating it
		// on every draw. A separate cached triangle-list buffer avoids joining disjoint segments
		// into the solid border's triangle strip.
		auto drawPatternedSide = [&]( const Border& border, bool horizontal, Float fixed,
									  Float start, Float length ) {
			if ( border.width <= 0 ||
				 ( border.style != BorderStyle::Dotted && border.style != BorderStyle::Dashed ) )
				return;
			// These are axis-aligned physical-pixel primitives. A centered odd-width pattern on an
			// even-length side otherwise starts at a half pixel, whose coverage is
			// driver-dependent. Snap the side bounds and choose the lower integer for an
			// unavoidable asymmetric remainder so every backend rasterizes the same pixels.
			const Float snappedStart = std::round( start );
			const Float snappedLimit = std::round( start + length );
			const Float snappedFixed = std::round( fixed );
			const Float snappedLength = snappedLimit - snappedStart;
			const Float segment =
				border.style == BorderStyle::Dotted ? border.width : border.width * 3.f;
			const Float step = segment * 2.f;
			if ( segment <= 0.f || snappedLength <= 0.f )
				return;
			const Uint32 count =
				eemax<Uint32>( 1, static_cast<Uint32>( std::ceil( snappedLength / step ) ) );
			const Float used = ( count - 1 ) * step + segment;
			Float cursor =
				std::floor( snappedStart + eemax( 0.f, ( snappedLength - used ) * 0.5f ) );
			Primitives primitive;
			primitive.setColor( border.color );
			for ( Uint32 i = 0; i < count && cursor < snappedLimit; ++i, cursor += step ) {
				const Float end = eemin( cursor + segment, snappedLimit );
				if ( horizontal ) {
					primitive.drawRectangle(
						Rectf( cursor, snappedFixed, end, snappedFixed + border.width ) );
				} else {
					primitive.drawRectangle(
						Rectf( snappedFixed, cursor, snappedFixed + border.width, end ) );
				}
			}
		};

		const Float left = mPosition.x;
		const Float top = mPosition.y;
		drawPatternedSide( mBorders.top, true, top, left, mSize.getWidth() );
		drawPatternedSide( mBorders.bottom, true, top + mSize.getHeight() - mBorders.bottom.width,
						   left, mSize.getWidth() );
		drawPatternedSide( mBorders.left, false, left, top, mSize.getHeight() );
		drawPatternedSide( mBorders.right, false, left + mSize.getWidth() - mBorders.right.width,
						   top, mSize.getHeight() );
	}
}

bool UIBorderDrawable::isStateful() {
	return false;
}

void UIBorderDrawable::setLineWidth( const Float& width ) {
	if ( mBorders.top.width != width || mBorders.left.width != width ||
		 mBorders.right.width != width || mBorders.bottom.width != width ) {
		mBorders.top.width = mBorders.left.width = mBorders.right.width = mBorders.bottom.width =
			width;
		// setLineWidth() is the legacy programmatic convenience API and historically creates a
		// visible solid border. CSS longhand widths use the per-side setters and therefore preserve
		// the CSS initial border-style of none until an explicit style is applied.
		if ( width > 0 )
			mBorders.top.style = mBorders.left.style = mBorders.right.style =
				mBorders.bottom.style = BorderStyle::Solid;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

Sizef UIBorderDrawable::getSize() {
	return mSize;
}

Sizef UIBorderDrawable::getPixelsSize() {
	return mSize;
}

Float UIBorderDrawable::getLineWidth() const {
	return mBorders.top.width;
}

Int32 UIBorderDrawable::getRadius() const {
	return mBorders.radius.topLeft.x;
}

void UIBorderDrawable::setRadius( const Int32& radius ) {
	if ( mBorders.radius.topLeft.x != radius ) {
		mBorders.radius.topLeft.x = radius;
		mBorders.radius.topLeft.y = radius;
		mBorders.radius.topRight.x = radius;
		mBorders.radius.topRight.y = radius;
		mBorders.radius.bottomLeft.x = radius;
		mBorders.radius.bottomLeft.y = radius;
		mBorders.radius.bottomRight.x = radius;
		mBorders.radius.bottomRight.y = radius;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

Color UIBorderDrawable::getColorLeft() const {
	return mBorders.left.realColor;
}

void UIBorderDrawable::setColorLeft( const Color& colorLeft ) {
	if ( mBorders.left.realColor != colorLeft ) {
		mBorders.left.color = Color( colorLeft ).blendAlpha( mColor.a );
		mBorders.left.realColor = colorLeft;
		mColorNeedsUpdate = true;
		invalidateOwner();
	}
}

Color UIBorderDrawable::getColorRight() const {
	return mBorders.right.realColor;
}

void UIBorderDrawable::setColorRight( const Color& colorRight ) {
	if ( mBorders.right.realColor != colorRight ) {
		mBorders.right.color = Color( colorRight ).blendAlpha( mColor.a );
		mBorders.right.realColor = colorRight;
		mColorNeedsUpdate = true;
		invalidateOwner();
	}
}

Color UIBorderDrawable::getColorTop() const {
	return mBorders.top.realColor;
}

void UIBorderDrawable::setColorTop( const Color& colorTop ) {
	if ( mBorders.top.realColor != colorTop ) {
		mBorders.top.color = Color( colorTop ).blendAlpha( mColor.a );
		mBorders.top.realColor = colorTop;
		mColorNeedsUpdate = true;
		invalidateOwner();
	}
}

Color UIBorderDrawable::getColorBottom() const {
	return mBorders.bottom.realColor;
}

void UIBorderDrawable::setColorBottom( const Color& colorBottom ) {
	if ( mBorders.bottom.realColor != colorBottom ) {
		mBorders.bottom.color = Color( colorBottom ).blendAlpha( mColor.a );
		mBorders.bottom.realColor = colorBottom;
		mColorNeedsUpdate = true;
		invalidateOwner();
	}
}

const BorderType& UIBorderDrawable::getBorderType() const {
	return mBorderType;
}

void UIBorderDrawable::setBorderType( const BorderType& borderType ) {
	if ( mBorderType != borderType ) {
		mBorderType = borderType;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::invalidate() {
	mNeedsUpdate = true;
}

void UIBorderDrawable::invalidateOwner() {
	if ( NULL != mOwner )
		const_cast<UINode*>( mOwner )->invalidateDraw();
}

void UIBorderDrawable::setLeftWidth( const std::string& leftWidth ) {
	if ( mBorderStr.width.left != leftWidth ) {
		mBorderStr.width.left = leftWidth;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setRightWidth( const std::string& rightWidth ) {
	if ( mBorderStr.width.right != rightWidth ) {
		mBorderStr.width.right = rightWidth;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setTopWidth( const std::string& topWidth ) {
	if ( mBorderStr.width.top != topWidth ) {
		mBorderStr.width.top = topWidth;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setBottomWidth( const std::string& bottomWidth ) {
	if ( mBorderStr.width.bottom != bottomWidth ) {
		mBorderStr.width.bottom = bottomWidth;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setLeftStyle( const std::string& style ) {
	BorderStyle value = Borders::toBorderStyle( style );
	if ( mBorders.left.style != value ) {
		mBorders.left.style = value;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setRightStyle( const std::string& style ) {
	BorderStyle value = Borders::toBorderStyle( style );
	if ( mBorders.right.style != value ) {
		mBorders.right.style = value;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setTopStyle( const std::string& style ) {
	BorderStyle value = Borders::toBorderStyle( style );
	if ( mBorders.top.style != value ) {
		mBorders.top.style = value;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setBottomStyle( const std::string& style ) {
	BorderStyle value = Borders::toBorderStyle( style );
	if ( mBorders.bottom.style != value ) {
		mBorders.bottom.style = value;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setTopLeftRadius( const std::string& radius ) {
	if ( mBorderStr.radius.topLeft != radius ) {
		mBorderStr.radius.topLeft = radius;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setTopRightRadius( const std::string& radius ) {
	if ( mBorderStr.radius.topRight != radius ) {
		mBorderStr.radius.topRight = radius;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setBottomLeftRadius( const std::string& radius ) {
	if ( mBorderStr.radius.bottomLeft != radius ) {
		mBorderStr.radius.bottomLeft = radius;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

void UIBorderDrawable::setBottomRightRadius( const std::string& radius ) {
	if ( mBorderStr.radius.bottomRight != radius ) {
		mBorderStr.radius.bottomRight = radius;
		mNeedsUpdate = true;
		invalidateOwner();
	}
}

const Borders& UIBorderDrawable::getBorders( Uint8 parts ) const {
	if ( mNeedsUpdate && parts )
		updateBorders( parts );
	return mBorders;
}

void UIBorderDrawable::onAlphaChange() {
	mBorders.left.color.a = static_cast<Uint8>( mBorders.left.realColor.a * mColor.a / 255.f );
	mBorders.right.color.a = static_cast<Uint8>( mBorders.right.realColor.a * mColor.a / 255.f );
	mBorders.top.color.a = static_cast<Uint8>( mBorders.top.realColor.a * mColor.a / 255.f );
	mBorders.bottom.color.a = static_cast<Uint8>( mBorders.bottom.realColor.a * mColor.a / 255.f );
	mColorNeedsUpdate = true;
}

void UIBorderDrawable::onColorFilterChange() {
	Drawable::onColorFilterChange();
	mBorders.left.color = mBorders.left.realColor = mBorders.right.color =
		mBorders.right.realColor = mBorders.top.color = mBorders.top.realColor =
			mBorders.bottom.color = mBorders.bottom.realColor = mColor;
	mColorNeedsUpdate = true;
}

void UIBorderDrawable::onPositionChange() {
	mNeedsUpdate = true;
}

Rectf UIBorderDrawable::getBorderBoxDiff() const {
	if ( mNeedsUpdate )
		updateBorders();

	Rectf bd;
	switch ( mBorderType ) {
		case BorderType::Outside: {
			bd.Left = -mBorders.left.width;
			bd.Right = mBorders.right.width;
			bd.Top = -mBorders.top.width;
			bd.Bottom = mBorders.bottom.width;
			break;
		}
		case BorderType::Outline: {
			bd.Left = -( mBorders.left.width * 0.5f );
			bd.Right = mBorders.right.width * 0.5f;
			bd.Top = -( mBorders.top.width * 0.5f );
			bd.Bottom = mBorders.bottom.width * 0.5f;
			break;
		}
		case BorderType::Inside: {
			break;
		}
	}
	return bd;
}

bool UIBorderDrawable::isSmooth() const {
	return mSmooth;
}

void UIBorderDrawable::setSmooth( bool smooth ) {
	mSmooth = smooth;
}

void UIBorderDrawable::update() {
	updateBorders();
	Borders solidBorders = mBorders;
	auto hidePatterned = []( Border& border ) {
		if ( border.style != BorderStyle::Solid )
			border.width = 0;
	};
	hidePatterned( solidBorders.top );
	hidePatterned( solidBorders.right );
	hidePatterned( solidBorders.bottom );
	hidePatterned( solidBorders.left );
	// Uniform rounded borders get antialiased geometry; every other border keeps the general
	// strip (square corners stay pixel exact).
	const BorderRadiuses& radius = solidBorders.radius;
	const bool rounded = radius.topLeft != Sizef::Zero || radius.topRight != Sizef::Zero ||
						 radius.bottomLeft != Sizef::Zero || radius.bottomRight != Sizef::Zero;
	const auto createBorders = [&]( const Vector2f& pos, const Sizef& size ) {
		if ( rounded && !mRoundedBuffer ) {
			mRoundedBuffer = VertexBuffer::NewVertexArray(
				VERTEX_FLAGS_PRIMITIVE | VERTEX_FLAG_GET( VERTEX_FLAG_USE_INDICES ),
				PRIMITIVE_TRIANGLES );
		}
		mRounded = rounded &&
				   RoundedGeometry::uniformBorder( mRoundedBuffer.get(), solidBorders, pos, size );
		if ( mRounded )
			mVertexBuffer->clear();
		else
			Borders::createBorders( mVertexBuffer.get(), solidBorders, pos, size );
	};

	switch ( mBorderType ) {
		case BorderType::Outside: {
			Vector2f pos( Vector2f::Zero );
			Sizef size( mSize );

			if ( mBorders.top.width > 0 ) {
				pos.y -= mBorders.top.width;
			}

			if ( mBorders.left.width > 0 ) {
				pos.x -= mBorders.left.width;
			}

			if ( mBorders.right.width > 0 ) {
				size.x += mBorders.right.width * 2;
			}

			if ( mBorders.bottom.width > 0 ) {
				size.y += mBorders.bottom.width * 2;
			}

			createBorders( pos, size );

			break;
		}
		case BorderType::Inside: {
			createBorders( Vector2f::Zero, mSize );
			break;
		}
		case BorderType::Outline: {
			Vector2f pos( Vector2f::Zero );
			Sizef size( mSize );

			if ( mBorders.top.width > 0 ) {
				pos.y -= mBorders.top.width * 0.5f;
			}

			if ( mBorders.left.width > 0 ) {
				pos.x -= mBorders.left.width * 0.5f;
			}

			if ( mBorders.right.width > 0 ) {
				size.x += mBorders.right.width;
			}

			if ( mBorders.bottom.width > 0 ) {
				size.y += mBorders.bottom.width;
			}

			createBorders( pos, size );

			break;
		}
	}

	mColorNeedsUpdate = false;
	mNeedsUpdate = false;
}

void UIBorderDrawable::updateBorders( Uint8 parts ) const {
	if ( ( parts & LeftWidth ) && !mBorderStr.width.left.empty() ) {
		mBorders.left.width = mOwner->lengthFromValue(
			mBorderStr.width.left, CSS::PropertyRelativeTarget::LocalBlockRadiusWidth );
	}

	if ( ( parts & RightWidth ) && !mBorderStr.width.right.empty() ) {
		mBorders.right.width = mOwner->lengthFromValue(
			mBorderStr.width.right, CSS::PropertyRelativeTarget::LocalBlockRadiusWidth );
	}

	if ( ( parts & TopWidth ) && !mBorderStr.width.top.empty() ) {
		mBorders.top.width = mOwner->lengthFromValue(
			mBorderStr.width.top, CSS::PropertyRelativeTarget::LocalBlockRadiusHeight );
	}

	if ( ( parts & BottomWidth ) && !mBorderStr.width.bottom.empty() ) {
		mBorders.bottom.width = mOwner->lengthFromValue(
			mBorderStr.width.bottom, CSS::PropertyRelativeTarget::LocalBlockRadiusHeight );
	}

	if ( ( parts & TopLeftRadius ) && !mBorderStr.radius.topLeft.empty() ) {
		mBorders.radius.topLeft = Borders::radiusFromString( mOwner, mBorderStr.radius.topLeft );
	}

	if ( ( parts & TopRightRadius ) && !mBorderStr.radius.topRight.empty() ) {
		mBorders.radius.topRight = Borders::radiusFromString( mOwner, mBorderStr.radius.topRight );
	}

	if ( ( parts & BottomLeftRadius ) && !mBorderStr.radius.bottomLeft.empty() ) {
		mBorders.radius.bottomLeft =
			Borders::radiusFromString( mOwner, mBorderStr.radius.bottomLeft );
	}

	if ( ( parts & BottomRightRadius ) && !mBorderStr.radius.bottomRight.empty() ) {
		mBorders.radius.bottomRight =
			Borders::radiusFromString( mOwner, mBorderStr.radius.bottomRight );
	}

	if ( parts != AllParts )
		return;

	auto visible = []( const Border& border ) {
		return border.width > 0 && border.style != BorderStyle::None &&
			   border.style != BorderStyle::Hidden;
	};
	mHasBorder = visible( mBorders.top ) || visible( mBorders.right ) ||
				 visible( mBorders.bottom ) || visible( mBorders.left );
}

}} // namespace EE::UI
