#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/triangledrawable.hpp>

namespace EE { namespace Graphics {

TriangleDrawable* TriangleDrawable::New() {
	return eeNew( TriangleDrawable, () );
}

TriangleDrawable* TriangleDrawable::New( const Vector2f& position, const Sizef& size ) {
	return eeNew( TriangleDrawable, ( position, size ) );
}

TriangleDrawable::TriangleDrawable() : PrimitiveDrawable( Drawable::TRIANGLE ) {}

TriangleDrawable::TriangleDrawable( const Vector2f& position, const Sizef& size ) :
	PrimitiveDrawable( Drawable::TRIANGLE ), mSize( size ), mCustomColors( false ) {
	mPosition = position;
}

DrawablePtr TriangleDrawable::clone() const {
	auto instance = makeResource<TriangleDrawable>( mPosition, mSize );
	instance->mTriangle = mTriangle;
	instance->mComputedTriangle = mComputedTriangle;
	instance->mColors[0] = mColors[0];
	instance->mColors[1] = mColors[1];
	instance->mColors[2] = mColors[2];
	instance->mCustomColors = mCustomColors;
	instance->mFillMode = mFillMode;
	instance->mBlendMode = mBlendMode;
	instance->mLineWidth = mLineWidth;
	instance->mSmooth = mSmooth;
	instance->mColor = mColor;
	return instance;
}

Sizef TriangleDrawable::getSize() {
	return mTriangle.getSize();
}

Sizef TriangleDrawable::getPixelsSize() {
	return mTriangle.getSize();
}

void TriangleDrawable::draw() {
	draw( mPosition );
}

void TriangleDrawable::draw( const Vector2f& ) {
	draw( mPosition, mSize );
}

void TriangleDrawable::draw( const Vector2f& position, const Sizef& size ) {
	setSize( size );

	if ( position != mPosition ) {
		mPosition = position;
		mNeedsUpdate = true;
	}

	if ( mNeedsUpdate )
		updateVertex();

	Primitives p;
	p.setFillMode( mFillMode );
	// A triangle drawable is a shape on its own (arrows, markers): smooth its edges.
	p.setFillAntialiasing( true );

	if ( mCustomColors ) {
		p.drawTriangle( mComputedTriangle, mColors[0], mColors[1], mColors[2] );
	} else {
		p.drawTriangle( mComputedTriangle, mColor, mColor, mColor );
	}
}

void TriangleDrawable::setSize( const Sizef& size ) {
	if ( mSize != size ) {
		mSize = size;
		mNeedsUpdate = true;
	}
}

const Triangle2f& TriangleDrawable::getTriangle() const {
	return mTriangle;
}

void TriangleDrawable::setTriangle( const Triangle2f& triangle ) {
	mTriangle = triangle;
	mNeedsUpdate = true;
}

void TriangleDrawable::setTriangleColors( const Color& color1, const Color& color2,
										  const Color& color3 ) {
	mCustomColors = true;
	mColors[0] = color1;
	mColors[1] = color2;
	mColors[2] = color3;
}

void TriangleDrawable::onColorFilterChange() {
	PrimitiveDrawable::onColorFilterChange();
	mCustomColors = false;
}

void TriangleDrawable::updateVertex() {
	Sizef size( mTriangle.getSize() );

	if ( size != Sizef::Zero ) {
		Vector2f scale( mSize / size );
		for ( size_t i = 0; i < 3; i++ ) {
			mComputedTriangle.V[i] = mPosition + mTriangle.V[i] * scale;
		}
	}
}

}} // namespace EE::Graphics
