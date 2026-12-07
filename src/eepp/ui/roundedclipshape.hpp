#ifndef EE_UI_ROUNDEDCLIPSHAPE_HPP
#define EE_UI_ROUNDEDCLIPSHAPE_HPP

#include <eepp/graphics/drawable.hpp>
#include <eepp/graphics/texture.hpp>
#include <eepp/graphics/vertexbuffer.hpp>
#include <eepp/ui/border.hpp>

namespace EE { namespace UI {

/** Rounded rectangle that shows a region of a texture, clipped to the shape with the same
 * antialiased edge the visible background has. UINodeDrawable renders the background layers that
 * would spill past rounded corners into an offscreen buffer and composites them through this
 * shape, so no stencil buffer is needed. The texture holds premultiplied alpha, as blending into a
 * transparent buffer leaves it. The geometry is cached: it is rebuilt when the radii or the size
 * change, and its texture coordinates when the region moves within the texture. */
class RoundedClipShape : public Drawable {
  public:
	RoundedClipShape();

	/** Sets the shape; @p radius as UIBackgroundDrawable resolves it (not normalized yet). */
	void set( const BorderRadiuses& radius, const Vector2f& position, const Sizef& size );

	/** Sets the texture to show and the texel where the shape's top-left corner falls. */
	void setTexture( Texture* texture, const Vector2f& textureOffset );

	Sizef getSize() override;

	Sizef getPixelsSize() override;

	void draw() override;

	void draw( const Vector2f& position ) override;

	void draw( const Vector2f& position, const Sizef& size ) override;

	bool isStateful() override;

  protected:
	VertexBufferUniquePtr mVertexBuffer;
	BorderRadiuses mRadius;
	Sizef mSize;
	Texture* mTexture{ nullptr };
	Vector2f mTextureOffset;
	Sizef mTextureSize;
	bool mNeedsUpdate{ true };
	bool mNeedsTextureCoords{ true };

	void updateTextureCoords();
};

}} // namespace EE::UI

#endif
