#include <algorithm>
#include <eepp/graphics/drawable.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/renderer/clippingmask.hpp>
#include <eepp/graphics/renderer/openglext.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/window/engine.hpp>

using namespace EE::Window;

namespace EE { namespace Graphics {

void ClippingMask::clipEnable( const Int32& x, const Int32& y, const Int32& Width,
							   const Int32& Height ) {
	Rectf r( x, y, x + Width, y + Height );

	if ( !mScissorsClipped.empty() )
		r.shrink( mScissorsClipped.back() );

	mScissorsClipped.push_back( r );
	scissorChanged();
}

void ClippingMask::clipDisable() {
	if ( !mScissorsClipped.empty() ) // This should always be true
		mScissorsClipped.pop_back();

	scissorChanged();
}

void ClippingMask::scissorChanged() {
	GlobalBatchRenderer* batch = GlobalBatchRenderer::instance();
	batch->mScissorPending = true;
	if ( !batch->isMergingEnabled() )
		batch->draw();
}

void ClippingMask::applyScissor() {
	GlobalBatchRenderer::instance()->mScissorPending = false;

	const bool hasScissor = !mScissorsClipped.empty();
	if ( hasScissor == mHasAppliedScissor &&
		 ( !hasScissor || mScissorsClipped.back() == mAppliedScissor ) )
		return;

	mHasAppliedScissor = hasScissor;
	if ( !hasScissor ) {
		GLi->disable( GL_SCISSOR_TEST );
		return;
	}

	mAppliedScissor = mScissorsClipped.back();
	const EE::Window::Window* window = Engine::instance()->getCurrentWindow();
	GLi->scissor( mAppliedScissor.Left, window->getHeight() - mAppliedScissor.Bottom,
				  mAppliedScissor.getWidth(), mAppliedScissor.getHeight() );
	GLi->enable( GL_SCISSOR_TEST );
}

static bool containsRect( const Rectf& outer, const Rectf& inner ) {
	return inner.Left >= outer.Left && inner.Top >= outer.Top && inner.Right <= outer.Right &&
		   inner.Bottom <= outer.Bottom;
}

bool ClippingMask::scissorLeavesWhole( const Rectf& rect ) const {
	return ( mScissorsClipped.empty() || containsRect( mScissorsClipped.back(), rect ) ) &&
		   ( !mHasAppliedScissor || containsRect( mAppliedScissor, rect ) );
}

bool ClippingMask::isScissorsClipEnabled() const {
	return !mScissorsClipped.empty();
}

void ClippingMask::clipPlaneEnable( const Int32& x, const Int32& y, const Int32& Width,
									const Int32& Height ) {
	GlobalBatchRenderer::instance()->draw();

	Rectf r( x, y, x + Width, y + Height );

	if ( !mPlanesClipped.empty() ) {
		Rectf r2 = mPlanesClipped.back();
		r.shrink( r2 );
	}

	GLi->clip2DPlaneEnable( r.Left, r.Top, r.getWidth(), r.getHeight() );

	if ( mPushClip ) {
		mPlanesClipped.push_back( r );
	}
}

void ClippingMask::clipPlaneDisable() {
	GlobalBatchRenderer::instance()->draw();

	if ( !mPlanesClipped.empty() ) { // This should always be true
		mPlanesClipped.pop_back();
	}

	if ( mPlanesClipped.empty() ) {
		GLi->clip2DPlaneDisable();
	} else {
		Rectf R( mPlanesClipped.back() );
		mPushClip = false;
		clipPlaneEnable( R.Left, R.Top, R.getWidth(), R.getHeight() );
		mPushClip = true;
	}
}

ClippingMask::ClippingMask() : mPushClip( true ), mMode( Inclusive ) {}

std::size_t ClippingMask::getMaskCount() const {
	return mDrawables.size();
}

const Drawable*& ClippingMask::operator[]( std::size_t index ) {
	return mDrawables[index];
}

const Drawable* const& ClippingMask::operator[]( std::size_t index ) const {
	return mDrawables[index];
}

void ClippingMask::clearMasks() {
	mDrawables.clear();
}

void ClippingMask::appendMask( const Drawable& drawable ) {
	mDrawables.push_back( &drawable );
}

void ClippingMask::removeMask( const Drawable& drawable ) {
	mDrawables.erase( std::remove( mDrawables.begin(), mDrawables.end(), &drawable ),
					  mDrawables.end() );
}

ClippingMask::Mode ClippingMask::getMaskMode() const {
	return mMode;
}

void ClippingMask::setMaskMode( Mode theMode ) {
	mMode = theMode;
}

void ClippingMask::stencilMaskEnable() {
	GlobalBatchRenderer::instance()->draw();

	GLi->enable( GL_STENCIL_TEST );
	GLi->stencilMask( 0xFF );
	GLi->stencilFunc( GL_NEVER, 1, 0xFF );
	GLi->stencilOp( GL_REPLACE, GL_KEEP, GL_KEEP );
	GLi->clear( GL_STENCIL_BUFFER_BIT );

	drawMask();

	GLi->stencilFunc( GL_EQUAL, getMaskMode() == Inclusive ? 1 : 0, 0xFF );
}

void ClippingMask::stencilMaskDisable( bool clearMasks ) {
	// The pending batch was queued under the mask.
	GlobalBatchRenderer::instance()->draw();

	GLi->disable( GL_STENCIL_TEST );

	if ( clearMasks )
		this->clearMasks();
}

const std::vector<Rectf>& ClippingMask::getScissorsClipped() const {
	return mScissorsClipped;
}

void ClippingMask::setScissorsClipped( const std::vector<Rectf>& scissorsClipped ) {
	GlobalBatchRenderer::instance()->draw();

	mScissorsClipped = scissorsClipped;

	// The view may have changed since the scissor was set: set it even if it is the same one.
	mHasAppliedScissor = mScissorsClipped.empty();
	applyScissor();
}

const std::vector<Rectf>& ClippingMask::getPlanesClipped() const {
	return mPlanesClipped;
}

void ClippingMask::setPlanesClipped( const std::vector<Rectf>& planesClipped ) {
	mPlanesClipped = planesClipped;

	if ( !mPlanesClipped.empty() ) {
		Rectf r( mPlanesClipped.back() );

		GLi->clip2DPlaneEnable( r.Left, r.Top, r.getWidth(), r.getHeight() );
	}
}

void ClippingMask::drawMask() {
	for ( std::size_t i = 0; i < getMaskCount(); i++ )
		const_cast<Drawable*>( mDrawables[i] )->draw();
}

}} // namespace EE::Graphics
