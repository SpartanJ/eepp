#ifndef EECLIP_THUMBNAILS_HPP
#define EECLIP_THUMBNAILS_HPP

#include "history.hpp"
#include <eepp/graphics/drawable.hpp>
#include <map>

namespace EE::UI {
class UISceneNode;
}

namespace EEClip {

/** Small versions of the copied images. They are decoded on the thread pool of the scene when they
 * are first needed. Use it on the application thread. */
class Thumbnails {
  public:
	/** The scene and the executor must outlive the thumbnails. */
	Thumbnails( UI::UISceneNode& scene, Executor& executor, std::function<void()> changed );

	~Thumbnails();

	/** Largest size in pixels. A new one discards the thumbnails. */
	void setSize( const Math::Sizei& size );

	/** Whether an entry is an image that is not too large to decode. */
	static bool supports( const HistoryContent& content );

	/** Returns null if the thumbnail is not ready, or the image cannot be decoded. */
	Graphics::DrawablePtr get( const HistoryContentPtr& content );

	/** Forgets the images that are no longer in the history. */
	void keepOnly( const std::vector<HistoryEntry>& entries );

  private:
	UI::UISceneNode& mScene;
	Executor& mExecutor;
	std::function<void()> mChanged;
	std::map<HistoryContentPtr, Graphics::DrawablePtr> mThumbnails;
	/** Changes with the size, and expires with this object. */
	std::shared_ptr<Math::Sizei> mCurrent;
};

} // namespace EEClip

#endif
