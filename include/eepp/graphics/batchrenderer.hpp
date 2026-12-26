#ifndef EE_GRAPHICSCBATCHRENDERER_H
#define EE_GRAPHICSCBATCHRENDERER_H

#include <eepp/graphics/base.hpp>
#include <eepp/graphics/blendmode.hpp>
#include <eepp/graphics/primitivetype.hpp>
#include <eepp/math/originpoint.hpp>
#include <eepp/math/polygon2.hpp>

#include <eepp/system/color.hpp>
using namespace EE::System;

#include <eepp/graphics/texture.hpp>

namespace EE { namespace Graphics {

/// Holds the position texture UV and color of a vertex.
struct VertexData {
	Vector2f pos;
	Vector2f tex;
	Color color;
};

/** @brief A batch rendering class. */
class EE_API BatchRenderer {
  public:
	static BatchRenderer* New();

	static BatchRenderer* New( const unsigned int& Prealloc );

	BatchRenderer();

	virtual ~BatchRenderer();

	/** Construct with a defined number of vertices preallocated */
	BatchRenderer( const unsigned int& Prealloc );

	/** Merging lets draws that differ only in kind share a draw call, keeping their order. In any
	 * batch, small untextured quads join the glyph page of the text around them, sampling its white
	 * texels, instead of ending the batch.
	 * The setting of the global batch also decides how the engine draws through it:
	 * - Rectangles and primitives stay queued instead of being drawn one by one.
	 * - Short retained texts are queued as quads.
	 * - A scissor change ends the batch only when the scissor would cut a quad.
	 * Code that issues its own GL commands must draw the global batch before them.
	 * Enabled by default. Disabling it in the global batch helps to tell whether a rendering
	 * problem comes from merging. Changing it draws what this batch has queued. */
	void setMergingEnabled( bool enabled );

	bool isMergingEnabled() const { return mMergingEnabled; }

	/** Allocate space for vertices */
	void allocVertices( const unsigned int& size );

	/** Set the current texture to render on the batch ( if you change the texture and you have
	 * batched something, this will be renderer immediately ) */
	void setTexture( const Texture* texture,
					 Texture::CoordinateType coordinateType = Texture::CoordinateType::Normalized );

	/** Retains the texture until the currently queued batch has been rendered. */
	void setTexture( const TexturePtr& texture,
					 Texture::CoordinateType coordinateType = Texture::CoordinateType::Normalized );

	/** Set the predefined blending function to use on the batch */
	void setBlendMode( const BlendMode& blend );

	/** Selects RGB subpixel coverage compositing for subsequently queued textured quads. */
	void setSubpixelText( bool enabled );

	/** Set if every batch call have to be immediately rendered */
	void setBatchForceRendering( const bool& force ) { mForceRendering = force; }

	/** Get if the rendering is force on every batch call */
	bool getBatchForceRendering() const { return mForceRendering; }

	/** Force the batch rendering */
	void draw();

	/** Force the batch rendering only if BatchForceRendering is enable */
	void drawOpt();

	/** Set the rotation of the rendered vertex. */
	void setBatchRotation( const Float& Rotation ) { mRotation = Rotation; }

	/** Get the rotation of the rendered vertex. */
	Float getBatchRotation() const { return mRotation; }

	/** Set the scale of the rendered vertex. */
	void setBatchScale( const Vector2f& Scale ) { mScale = Scale; }

	/** Set the scale of the rendered vertex. */
	void setBatchScale( const Float& Scale ) { mScale = Vector2f( Scale, Scale ); }

	/** Get the scale of the rendered vertex. */
	Vector2f getBatchScale() const { return mScale; }

	/** The batch position */
	void setBatchPosition( const Vector2f Pos ) { mPosition = Pos; }

	/** @return The batch position */
	Vector2f getBatchPosition() const { return mPosition; }

	/** This will set a center position for rotating and scaling the batched vertex. */
	void setBatchCenter( const Vector2f Pos ) { mCenter = Pos; }

	/** @return The batch center position */
	Vector2f getBatchCenter() const { return mCenter; }

	/** Add to the batch a quad ( this will change your batch rendering method to PRIMITIVE_QUADS,
	 * so if you were using another one will Draw all the batched vertices first ) */
	void batchQuadEx( Float x, Float y, Float width, Float height, Float angle = 0.0f,
					  Vector2f scale = Vector2f::One,
					  OriginPoint originPoint = OriginPoint( OriginPoint::OriginCenter ) );

	/** Add to the batch a quad ( this will change your batch rendering method to PRIMITIVE_QUADS,
	 * so if you were using another one will Draw all the batched vertices first ) */
	void batchQuad( const Float& x, const Float& y, const Float& width, const Float& height );

	/** Add to the batch a quad ( this will change your batch rendering method to PRIMITIVE_QUADS,
	 * so if you were using another one will Draw all the batched vertices first ) */
	void batchQuad( const Rectf& rect );

	/** Makes room for quads built by the caller, which writes numVertices vertices, in the vertex
	 * layout of Renderer::quadVertex(), and then calls commitQuadVertices(). Set the texture and
	 * the blend mode first. */
	VertexData* reserveQuadVertices( unsigned int numVertices );

	/** Queues the vertices written after reserveQuadVertices(). */
	void commitQuadVertices( unsigned int numVertices );

	/** Add to the batch a quad with the vertex freely seted ( this will change your batch rendering
	 * method to PRIMITIVE_QUADS, so if you were using another one will Draw all the batched
	 * vertices first ) */
	void batchQuadFree( const Float& x0, const Float& y0, const Float& x1, const Float& y1,
						const Float& x2, const Float& y2, const Float& x3, const Float& y3 );

	/** Add to the batch a quad with the vertex freely seted ( this will change your batch rendering
	 * method to PRIMITIVE_QUADS, so if you were using another one will Draw all the batched
	 * vertices first ) */
	void batchQuadFreeEx( const Float& x0, const Float& y0, const Float& x1, const Float& y1,
						  const Float& x2, const Float& y2, const Float& x3, const Float& y3,
						  const Float& Angle = 0.0f, const Float& Scale = 1.0f );

	/** This will set as the default batch rendering to GL_QUADS. WIll reset the texture TexCoord
	 * rendering to the whole texture. Will reset the default color rendering to
	 * ColorA(255,255,255,255). */
	void quadsBegin();

	/** Set the texture sector to be rendered */
	void quadsSetTexCoord( const Float& tl_u, const Float& tl_v, const Float& br_u,
						   const Float& br_v );

	/** Set the texture sector to be rendered */
	void quadsSetTexCoord( const Rectf& region );

	/** Set the texture sector to be rendered but freely seted */
	void quadsSetTexCoordFree( const Float& x0, const Float& y0, const Float& x1, const Float& y1,
							   const Float& x2, const Float& y2, const Float& x3, const Float& y3 );

	/** Set the quad color */
	void quadsSetColor( const Color& Color );

	/** Set the quad color per vertex */
	void quadsSetColorFree( const Color& Color0, const Color& Color1, const Color& Color2,
							const Color& Color3 );

	/** This will set as the default batch rendering to PRIMITIVE_POINTS. And will reset the point
	 * color to ColorA(255,255,255,255). */
	void pointsBegin();

	/** Set the point color */
	void pointSetColor( const Color& Color );

	/** Set the texture sector to be rendered */
	void pointSetTexCoord( const Float& x, const Float& y );

	/** Adds to the batch a point */
	void batchPoint( const Float& x, const Float& y,
					 const PrimitiveType& primitiveType = PRIMITIVE_POINTS );

	/** Adds to the batch a point list */
	void batchPointList( const std::vector<VertexData>& points,
						 const PrimitiveType& primitiveType = PRIMITIVE_POINTS );

	/** This will set as the default batch rendering to PRIMITIVE_LINES. And will reset the line
	 * color to ColorA(255,255,255,255). */
	void linesBegin();

	/** Set the line color */
	void linesSetColor( const Color& Color );

	/** Set the line color, per vertex */
	void linesSetColorFree( const Color& Color0, const Color& Color1 );

	/** Add to the batch a line ( this will change your batch rendering method to PRIMITIVE_LINES,
	 * so if you were using another one will Draw all the batched vertices first ) */
	void batchLine( const Float& x0, const Float& y0, const Float& x1, const Float& y1 );

	/** This will set as the default batch rendering to GL_LINE_LOOP. And will reset the line color
	 * to ColorA(255,255,255,255). */
	void lineLoopBegin();

	/** Set the line color */
	void lineLoopSetColor( const Color& Color );

	/** Set the line color, per vertex */
	void lineLoopSetColorFree( const Color& Color0, const Color& Color1 );

	/** Add to the batch a line ( this will change your batch rendering method to
	 * PRIMITIVE_LINE_LOOP, so if you were using another one will Draw all the batched vertices
	 * first
	 * ) */
	void batchLineLoop( const Float& x0, const Float& y0, const Float& x1, const Float& y1 );

	/** Add to the batch a point to the line loop batch ( this will change your batch rendering
	 * method to PRIMITIVE_LINE_LOOP, so if you were using another one will Draw all the batched
	 * vertices first ) */
	void batchLineLoop( const Float& x0, const Float& y0 );

	/** Add to the batch a line ( this will change your batch rendering method to
	 * PRIMITIVE_LINE_LOOP, so if you were using another one will Draw all the batched vertices
	 * first
	 * ) */
	void batchLineLoop( const Vector2f& vector1, const Vector2f& vector2 );

	/** Add to the batch a point to the line loop batch ( this will change your batch rendering
	 * method to PRIMITIVE_LINE_LOOP, so if you were using another one will Draw all the batched
	 * vertices first ) */
	void batchLineLoop( const Vector2f& vector1 );

	/** This will set as the default batch rendering to PRIMITIVE_LINE_STRIP. And will reset the
	 * line color to ColorA(255,255,255,255). */
	void lineStripBegin();

	/** Set the line color */
	void lineStripSetColor( const Color& Color );

	/** Set the line color, per vertex */
	void lineStripSetColorFree( const Color& Color0, const Color& Color1 );

	/** Add to the batch a line ( this will change your batch rendering method to
	 * PRIMITIVE_LINE_STRIP, so if you were using another one will Draw all the batched vertices
	 * first ) */
	void batchLineStrip( const Float& x0, const Float& y0, const Float& x1, const Float& y1 );

	/** Add to the batch a point to the line strip batch ( this will change your batch rendering
	 * method to PRIMITIVE_LINE_STRIP, so if you were using another one will Draw all the batched
	 * vertices first ) */
	void batchLineStrip( const Float& x0, const Float& y0 );

	/** Add to the batch a line ( this will change your batch rendering method to
	 * PRIMITIVE_LINE_STRIP, so if you were using another one will Draw all the batched vertices
	 * first ) */
	void batchLineStrip( const Vector2f& vector1, const Vector2f& vector2 );

	/** Add to the batch a point to the line strip batch ( this will change your batch rendering
	 * method to PRIMITIVE_LINE_STRIP, so if you were using another one will Draw all the batched
	 * vertices first ) */
	void batchLineStrip( const Vector2f& vector1 );

	/** This will set as the default batch rendering to PRIMITIVE_TRIANGLE_FAN. And will reset the
	 * line color to ColorA(255,255,255,255). */
	void triangleFanBegin();

	/** Set the triangle fan color */
	void triangleFanSetColor( const Color& Color );

	/** Set the triangle fan color, per vertex */
	void triangleFanSetColorFree( const Color& Color0, const Color& Color1, const Color& Color2 );

	/** Set the texture sector to be rendered but freely seted */
	void triangleFanSetTexCoord( const Float& x0, const Float& y0, const Float& x1, const Float& y1,
								 const Float& x2, const Float& y2 );

	/** Add to the batch a triangle fan ( this will change your batch rendering method to
	 * PRIMITIVE_TRIANGLE_FAN, so if you were using another one will Draw all the batched vertices
	 * first ) */
	void batchTriangleFan( const Float& x0, const Float& y0, const Float& x1, const Float& y1,
						   const Float& x2, const Float& y2 );

	/** Add to the batch a triangle fan ( this will change your batch rendering method to
	 * PRIMITIVE_TRIANGLE_FAN, so if you were using another one will Draw all the batched vertices
	 * first ) */
	void batchTriangleFan( const Float& x0, const Float& y0 );

	/** This will set as the default batch rendering to PRIMITIVE_TRIANGLES. And will reset the line
	 * color to ColorA(255,255,255,255). */
	void trianglesBegin();

	/** Set the triangles color */
	void trianglesSetColor( const Color& Color );

	/** Set the triangles color, per vertex */
	void trianglesSetColorFree( const Color& Color0, const Color& Color1, const Color& Color2 );

	/** Set the texture sector to be rendered but freely seted */
	void trianglesSetTexCoord( const Float& x0, const Float& y0, const Float& x1, const Float& y1,
							   const Float& x2, const Float& y2 );

	/** Add to the batch a triangle ( this will change your batch rendering method to
	 * PRIMITIVE_TRIANGLES, so if you were using another one will Draw all the batched vertices
	 * first
	 * ) */
	void batchTriangle( const Float& x0, const Float& y0, const Float& x1, const Float& y1,
						const Float& x2, const Float& y2 );

	/** Set the polygon color */
	void polygonSetColor( const Color& Color );

	/** Add to the batch a polygon ( this will change your batch rendering method to
	 * PRIMITIVE_POLYGON, so if you were using another one will Draw all the batched vertices first
	 * )
	 */
	void batchPolygon( const Polygon2f& Polygon );

	/** Set the line width */
	void setLineWidth( const Float& lineWidth );

	/** @return The current line width */
	Float getLineWidth();

	/** Set the point size */
	void setPointSize( const Float& pointSize );

	/** @return The current point size */
	Float getPointSize();

	/** Batch a polygon adding one by one vector */
	void batchPolygonByPoint( const Float& x, const Float& y );

	/** Batch a polygon adding one by one vector */
	void batchPolygonByPoint( const Vector2f& Vector );

	/** Foce the blending mode change, ignoring if it's the same that before ( so you can change the
	 * blend mode and restore it without problems ) */
	void setForceBlendModeChange( const bool& Force );

	/** @return If the blending mode switch is forced */
	const bool& getForceBlendModeChange() const;

  protected:
	VertexData* mVertex{ nullptr };
	unsigned int mVertexSize{ 0 };
	VertexData* mTVertex{ nullptr };
	unsigned int mNumVertex{ 0 };

	// Borrowed draw view. Handle-aware submissions retain mTextureOwner; Texture::draw() borrows
	// under the contract that released textures are collected only after this batch is flushed.
	const Texture* mTexture{ nullptr };
	TexturePtr mTextureOwner;
	BlendMode mBlend{ BlendMode::Alpha() };

	Vector2f mTexCoord[4]{ Vector2f::Zero, Vector2f::Zero, Vector2f::Zero, Vector2f::Zero };
	Color mVerColor[4]{ Color::White, Color::White, Color::White, Color::White };

	PrimitiveType mCurrentMode{ PRIMITIVE_QUADS };

	Float mRotation{ 0.f };
	Vector2f mScale{ 1.f, 1.f };
	Vector2f mPosition{ 0.f, 0.f };
	Vector2f mCenter{ 0.f, 0.f };

	Texture::CoordinateType mCoordinateType{ Texture::CoordinateType::Normalized };

	bool mForceRendering{ false };
	bool mForceBlendMode{ true };
	bool mSubpixelText{ false };
	bool mMergingEnabled{ true };
	/** No texture is selected. mTexture can still hold the glyph page of the pending batch, which
	 * the solid quads join. */
	bool mSolid{ true };
	/** The clipping mask wants another scissor than the one set. Only for the global batch. */
	bool mScissorPending{ false };
	/** Pixels covered by the pending solid quads. */
	Float mSolidArea{ 0.f };

	friend class ClippingMask;

	void flush();

	/** Draws the queued vertices, keeping the added ones written after them for a new batch. */
	void flushBefore( unsigned int added );

	/** Makes the solid quads written after the queued vertices share the batch, or start one. */
	void mergeSolidQuads( unsigned int added );

	/** Starts a new batch for the vertices written after the queued ones if the scissor that they
	 * need would cut them, or the one set does. */
	void resolveScissor( unsigned int added );

	Rectf getAddedBounds( unsigned int added ) const;

	void growVertices( unsigned int size );

	/** Discard queued vertices and borrowed draw state without issuing graphics commands. */
	void discard();

	void init();

	void addVertices( const unsigned int& num );

	void rotate( const Vector2f& center, Vector2f* point, const Float& angle );

	void setDrawMode( const PrimitiveType& Mode, const bool& Force );
};

}} // namespace EE::Graphics

#endif
