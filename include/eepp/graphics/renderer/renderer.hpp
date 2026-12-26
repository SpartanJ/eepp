#ifndef EE_GRAPHICS_CGL_HPP
#define EE_GRAPHICS_CGL_HPP

#include <eepp/graphics/primitivetype.hpp>
#include <eepp/graphics/renderer/base.hpp>
#include <eepp/graphics/renderer/clippingmask.hpp>
#include <eepp/graphics/renderer/rendererhelper.hpp>
#include <eepp/graphics/shaderprogram.hpp>

namespace EE { namespace Graphics {

#ifndef EE_MAX_PLANES
#define EE_MAX_PLANES 6
#endif

class RendererGL;
class RendererGL3;
class RendererGL3CP;
class RendererGLES2;

/** @brief This class is an abstraction of some OpenGL functionality.
 *	eepp has 4 different rendering pipelines: OpenGL 2, OpenGL 3, OpenGL 3 Core Profile and OpenGL
 *ES 2. This abstraction is to encapsulate this pipelines. eepp implements its own state machine to
 *simulate fixed-pipeline commands with OpenGL 3 and OpenGL ES 2. Most of the commands can be found
 *in the OpenGL documentation. This is only useful for advanced users that want some control of the
 *OpenGL pipeline. It's mostly used internally by the engine.
 */
class EE_API Renderer {
  public:
	/** Pixel layouts supported by framebuffer readback operations. */
	enum class PixelFormat : Uint8 { RGB24, RGBA32 };
	/** @return The graphic library renderer version from a string. */
	static GraphicsLibraryVersion glVersionFromString( std::string glVersion );

	/** @return Converts GralphicsLibraryVersion to a string */
	static std::string graphicsLibraryVersionToString( const GraphicsLibraryVersion& glVersion );

	static GraphicsLibraryVersion getDefaultGraphicsLibraryVersion();

	static std::vector<GraphicsLibraryVersion> getAvailableGraphicsLibraryVersions();

	static Renderer* createSingleton( GraphicsLibraryVersion ver );

	static Renderer* createSingleton();

	static Renderer* existsSingleton();

	static Renderer* instance();

	static void destroySingleton();

	Renderer();

	virtual ~Renderer();

	virtual void init();

	/** @return The company responsible for this GL implementation. */
	std::string getVendor();

	/** @return The name of the renderer.\n This name is typically specific to a particular
	 * configuration of a hardware platform. */
	std::string getRenderer();

	/** @return A GL version or release number. */
	std::string getVersion();

	/** @return The shading language version */
	std::string getShadingLanguageVersion();

	/** @return If the extension passed is supported by the GPU */
	bool isExtension( const std::string& name );

	/** @return If the extension from the EEGL_extensions is present on the GPU. */
	bool isExtension( GraphicsLibraryExtension name );

	bool pointSpriteSupported();

	/** Configures point-sprite coordinate replacement when required by the active graphics API. */
	void configurePointSprite();

	bool shadersSupported();

	void clear( unsigned int mask );

	void clearColor( float red, float green, float blue, float alpha );

	void scissor( int x, int y, int width, int height );

	void polygonMode( unsigned int face, unsigned int mode );

	std::string getExtensions();

	const char* getString( unsigned int name );

	void drawArrays( unsigned int mode, int first, int count );

	/** Draws an LCD coverage range into RGB independently and updates destination alpha. */
	bool drawSubpixelArrays( unsigned int mode, int first, int count );

	/** Draws an LCD coverage range as neutral grayscale using its mean coverage. */
	bool drawSubpixelFallbackArrays( unsigned int mode, int first, int count );

	void drawElements( unsigned int mode, int count, unsigned int type, const void* indices );

	void bindTexture( unsigned int target, unsigned int texture );

	void activeTexture( unsigned int texture );

	void clientActiveTextureImpl( unsigned int texture );

	void blendFunc( unsigned int sfactor, unsigned int dfactor );

	void blendFuncSeparate( unsigned int sfactorRGB, unsigned int dfactorRGB,
							unsigned int sfactorAlpha, unsigned int dfactorAlpha );

	void blendEquationSeparate( unsigned int modeRGB, unsigned int modeAlpha );

	bool bindFragDataLocationIndexed( unsigned int program, unsigned int colorNumber,
									  unsigned int index, const char* name );

	void blitFrameBuffer( int srcX0, int srcY0, int srcX1, int srcY1, int dstX0, int dstY0,
						  int dstX1, int dstY1, unsigned int mask, unsigned int filter );

	void viewport( int x, int y, int width, int height );

	void lineSmooth( const bool& enable );

	void lineWidth( float width );

	float getLineWidth() const { return mLineWidth; }

	/** Reapply the line smooth state */
	void lineSmooth();

	bool isLineSmooth();

	void polygonSmooth( const bool& enable );

	/** Reapply the polygon smooth state */
	void polygonSmooth();

	bool isPolygonSmooth();

	/** Set the polygon fill mode ( wireframe or filled ) */
	void polygonMode( const PrimitiveFillMode& Mode );

	/** Reapply the polygon mode */
	void polygonMode();

	void pixelStorei( unsigned int pname, int param );

	void multisample( bool enable );

	bool isMultisample();

	RendererGL* getRendererGL();

	RendererGL3* getRendererGL3();

	RendererGL3CP* getRendererGL3CP();

	RendererGLES2* getRendererGLES2();

	virtual void pointSize( float size ) = 0;

	virtual float pointSize() = 0;

	virtual void clientActiveTexture( unsigned int texture ) = 0;

	virtual void disable( unsigned int cap );

	virtual void enable( unsigned int cap );

	/** Reapplies renderer state cached outside OpenGL after changing the current context. */
	virtual void onContextChanged();

	virtual GraphicsLibraryVersion version() = 0;

	virtual std::string versionStr() = 0;

	virtual void pushMatrix() = 0;

	virtual void popMatrix() = 0;

	virtual void loadIdentity() = 0;

	virtual void translatef( float x, float y, float z ) = 0;

	virtual void rotatef( float angle, float x, float y, float z ) = 0;

	virtual void scalef( float x, float y, float z ) = 0;

	virtual void matrixMode( unsigned int mode ) = 0;

	virtual void ortho( float left, float right, float bottom, float top, float zNear,
						float zFar ) = 0;

	virtual void lookAt( float eyeX, float eyeY, float eyeZ, float centerX, float centerY,
						 float centerZ, float upX, float upY, float upZ ) = 0;

	virtual void perspective( float fovy, float aspect, float zNear, float zFar ) = 0;

	virtual void enableClientState( unsigned int array ) = 0;

	virtual void disableClientState( unsigned int array ) = 0;

	virtual void vertexPointer( int size, unsigned int type, int stride, const void* pointer,
								unsigned int allocate ) = 0;

	virtual void colorPointer( int size, unsigned int type, int stride, const void* pointer,
							   unsigned int allocate ) = 0;

	virtual void texCoordPointer( int size, unsigned int type, int stride, const void* pointer,
								  unsigned int allocate ) = 0;

	virtual void setShader( ShaderProgram* Shader );

	/** Selects built-in texture sampling: normal RGBA (0), LCD R/G/B (1-3), or LCD mean (4). */
	virtual bool setTextureColorMode( Int32 mode );

	virtual void clip2DPlaneEnable( const Int32& x, const Int32& y, const Int32& Width,
									const Int32& Height ) = 0;

	virtual void clip2DPlaneDisable() = 0;

	virtual void multMatrixf( const float* m ) = 0;

	virtual void clipPlane( unsigned int plane, const double* equation ) = 0;

	virtual void loadMatrixf( const float* m ) = 0;

	virtual void frustum( float left, float right, float bottom, float top, float near_val,
						  float far_val ) = 0;

	virtual void getCurrentMatrix( unsigned int mode, float* m ) = 0;

	virtual unsigned int getCurrentMatrixMode() = 0;

	void getViewport( int* viewport );

	virtual int project( float objx, float objy, float objz, const float modelMatrix[16],
						 const float projMatrix[16], const int viewport[4], float* winx,
						 float* winy, float* winz ) = 0;

	virtual int unProject( float winx, float winy, float winz, const float modelMatrix[16],
						   const float projMatrix[16], const int viewport[4], float* objx,
						   float* objy, float* objz ) = 0;

	Vector3f projectCurrent( const Vector3f& point );

	Vector3f unProjectCurrent( const Vector3f& point );

	void stencilFunc( unsigned int func, int ref, unsigned int mask );

	void stencilOp( unsigned int fail, unsigned int zfail, unsigned int zpass );

	void stencilMask( unsigned int mask );

	void colorMask( Uint8 red, Uint8 green, Uint8 blue, Uint8 alpha );

	void getColorMask( Uint8 mask[4] ) const;

	void bindVertexArray( unsigned int array );

	void deleteVertexArrays( int n, const unsigned int* arrays );

	void genVertexArrays( int n, unsigned int* arrays );

	void genBuffers( int n, unsigned int* buffers );

	void deleteBuffers( int n, const unsigned int* buffers );

	void bindBuffer( unsigned int target, unsigned int buffer );

	void bufferData( unsigned int target, IntPtr size, const void* data, unsigned int usage );

	void bufferSubData( unsigned int target, IntPtr offset, IntPtr size, const void* data );

	void vertexAttribPointer( unsigned int index, int size, unsigned int type, bool normalized,
							  int stride, const void* pointer );

	void enableVertexAttribArray( unsigned int index );

	void disableVertexAttribArray( unsigned int index );

	unsigned int createShader( unsigned int type );

	void deleteShader( unsigned int shader );

	void shaderSource( unsigned int shader, int count, const char* const* strings,
					   const int* lengths );

	void compileShader( unsigned int shader );

	void getShaderiv( unsigned int shader, unsigned int pname, int* params );

	void getShaderInfoLog( unsigned int shader, int maxLength, int* length, char* infoLog );

	unsigned int createProgram();

	void deleteProgram( unsigned int program );

	void attachShader( unsigned int program, unsigned int shader );

	void linkProgram( unsigned int program );

	void useProgram( unsigned int program );

	void getProgramiv( unsigned int program, unsigned int pname, int* params );

	void getProgramInfoLog( unsigned int program, int maxLength, int* length, char* infoLog );

	int getUniformLocation( unsigned int program, const char* name );

	int getAttribLocation( unsigned int program, const char* name );

	void uniform1i( int location, int value );

	void uniform1f( int location, float value );

	void uniform2fv( int location, int count, const float* value );

	void uniform3fv( int location, int count, const float* value );

	void uniform4f( int location, float x, float y, float z, float w );

	void uniform4fv( int location, int count, const float* value );

	void uniformMatrix4fv( int location, int count, bool transpose, const float* value );

	void compressedTexImage2D( unsigned int target, int level, unsigned int internalFormat,
							   int width, int height, int border, int imageSize, const void* data );

	void getCompressedTexImage( unsigned int target, int level, void* pixels );

	inline bool quadsSupported() const { return mQuadsSupported; }

	inline int quadVertex() const { return mQuadVertex; }

	ClippingMask* getClippingMask() const;

	void genFramebuffers( int n, unsigned int* framebuffers );

	void deleteFramebuffers( int n, const unsigned int* framebuffers );

	void bindFramebuffer( unsigned int target, unsigned int framebuffer );

	void framebufferTexture2D( unsigned int target, unsigned int attachment, unsigned int textarget,
							   unsigned int texture, int level );

	void genRenderbuffers( int n, unsigned int* renderbuffers );

	void deleteRenderbuffers( int n, const unsigned int* renderbuffers );

	void bindRenderbuffer( unsigned int target, unsigned int renderbuffer );

	void renderbufferStorage( unsigned int target, unsigned int internalformat, int width,
							  int height );

	void framebufferRenderbuffer( unsigned int target, unsigned int attachment,
								  unsigned int renderbuffertarget, unsigned int renderbuffer );

	unsigned int checkFramebufferStatus( unsigned int target );

	void discardFramebuffer( unsigned int target, int numAttachments,
							 const unsigned int* attachments );

	void* getProcAddress( std::string proc );

	void readPixels( int x, int y, unsigned int width, unsigned int height, void* pixels );

	/** Reads a framebuffer rectangle into caller-owned storage.
	 * @param x Left coordinate of the rectangle.
	 * @param y Bottom coordinate of the rectangle.
	 * @param width Rectangle width in pixels.
	 * @param height Rectangle height in pixels.
	 * @param format Destination pixel format.
	 * @param pixels Destination storage.
	 * @param stride Destination row stride in bytes.
	 * @return True if the arguments are valid and the pixels were read.
	 */
	bool readPixels( int x, int y, unsigned int width, unsigned int height, PixelFormat format,
					 void* pixels, size_t stride );

	Color readPixel( int x, int y );

	void waitForIdle();

  protected:
	virtual bool drawSubpixelDualSourceArrays( unsigned int mode, int first, int count );

	static const Vector3ff& textureColorChannel( Int32 mode );

	static Renderer* sSingleton;

	enum RendererStateFlags {
		RSF_LINE_SMOOTH = 0,
		RSF_POLYGON_MODE,
		RSF_POLYGON_SMOOTH,
		RSF_MULTISAMPLE
	};

	Uint32 mExtensions;
	Uint32 mStateFlags;
	bool mQuadsSupported;
	int mQuadVertex;
	float mLineWidth;
	unsigned int mCurVAO;
	Uint8 mColorMask[4]{ 1, 1, 1, 1 };

	ClippingMask* mClippingMask;

  private:
	void writeExtension( Uint8 Pos, Uint32 BitWrite );
};

extern EE_API Renderer* GLi;

}} // namespace EE::Graphics

#endif
