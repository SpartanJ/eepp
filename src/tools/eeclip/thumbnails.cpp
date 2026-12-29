#include "thumbnails.hpp"

#include <algorithm>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/system/iostreammemory.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <set>

namespace EEClip {

using namespace EE::Graphics;
using namespace EE::Math;
using namespace EE::System;

namespace {

/** A decoded image takes four bytes for each pixel. Larger ones are listed without a thumbnail. */
constexpr Int64 MaxPixels = 64 * 1024 * 1024;

std::shared_ptr<Image> decode( const HistoryContent& content, const Sizei& size ) {
	const auto& data = content.formats.front().data;
	IOStreamMemory stream( reinterpret_cast<const char*>( data.data() ), data.size() );
	auto image = std::make_shared<Image>( stream, size, 4 );
	if ( !image->getPixelsPtr() || !image->getWidth() || !image->getHeight() )
		return {};
	const auto scale = std::min( { static_cast<Float>( size.x ) / image->getWidth(),
								   static_cast<Float>( size.y ) / image->getHeight(), 1.f } );
	if ( scale < 1.f ) {
		image->resize( std::max<Uint32>( 1, image->getWidth() * scale ),
					   std::max<Uint32>( 1, image->getHeight() * scale ) );
	}
	return image;
}

} // namespace

Thumbnails::Thumbnails( UI::UISceneNode& scene, Executor& executor,
						std::function<void()> changed ) :
	mScene( scene ), mExecutor( executor ), mChanged( std::move( changed ) ) {}

Thumbnails::~Thumbnails() = default;

void Thumbnails::setSize( const Sizei& size ) {
	if ( mCurrent && *mCurrent == size )
		return;
	mCurrent = std::make_shared<Sizei>( size );
	mThumbnails.clear();
}

bool Thumbnails::supports( const HistoryContent& content ) {
	return content.kind == EntryKind::Image &&
		   Int64{ content.size.x } * content.size.y <= MaxPixels;
}

DrawablePtr Thumbnails::get( const HistoryContentPtr& content ) {
	if ( !mCurrent || !supports( *content ) )
		return {};
	const auto [thumbnail, added] = mThumbnails.try_emplace( content );
	if ( !added )
		return thumbnail->second;
	const auto pool = mScene.getThreadPool();
	if ( !pool )
		return {};
	pool->run( [this, content, size = *mCurrent, current = std::weak_ptr( mCurrent ),
				&executor = mExecutor] {
		if ( current.expired() )
			return;
		executor.execute( [this, content, current, image = decode( *content, size )] {
			// Nobody else owns the current size, so this object exists if it does.
			if ( current.expired() || !image )
				return;
			const auto thumbnail = mThumbnails.find( content );
			if ( thumbnail == mThumbnails.end() )
				return;
			thumbnail->second = TextureFactory::instance()->loadFromPixels(
				image->getPixelsPtr(), image->getWidth(), image->getHeight(),
				image->getChannels() );
			mChanged();
		} );
	} );
	return {};
}

void Thumbnails::keepOnly( const std::vector<HistoryEntry>& entries ) {
	std::set<HistoryContentPtr> kept;
	for ( const auto& entry : entries )
		kept.insert( entry.content );
	std::erase_if( mThumbnails,
				   [&kept]( const auto& item ) { return !kept.contains( item.first ); } );
}

} // namespace EEClip
