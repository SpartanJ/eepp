#ifndef EE_UI_CSS_PROPERTYIDSET_HPP
#define EE_UI_CSS_PROPERTYIDSET_HPP

#include <array>
#include <bit>
#include <eepp/core/debug.hpp>
#include <eepp/ui/css/propertyids.hpp>

namespace EE { namespace UI { namespace CSS {

class PropertyIdSetIterator;

/**
 * @brief Fixed-capacity set of dense PropertyId values.
 *
 * Backed by 512 bits in 64-bit words, so construction, clearing, copying, union,
 * intersection, and iteration perform zero heap allocations. Only successfully
 * registered property definitions occupy bits; unknown names never enter this
 * set. Iteration yields present IDs in ascending dense ID order.
 */
class EE_API PropertyIdSet {
  public:
	static constexpr std::size_t Capacity = 512;

	void insert( PropertyId id ) {
		const auto underlying = static_cast<std::size_t>( id );
		if ( underlying == 0 )
			return; // Invalid is a no-op
		if ( underlying >= Capacity ) {
			eeASSERTM( false, "PropertyId out of PropertyIdSet capacity" );
			return;
		}
		mWords[underlying / WordBits] |= bit( underlying );
	}

	void clear() { mWords.fill( 0 ); }

	void erase( PropertyId id ) {
		const auto underlying = static_cast<std::size_t>( id );
		if ( underlying == 0 )
			return; // Invalid is a no-op
		if ( underlying >= Capacity ) {
			eeASSERTM( false, "PropertyId out of PropertyIdSet capacity" );
			return;
		}
		mWords[underlying / WordBits] &= ~bit( underlying );
	}

	bool empty() const { return mWords == Words{}; }

	bool contains( PropertyId id ) const {
		const auto underlying = static_cast<std::size_t>( id );
		return underlying != 0 && underlying < Capacity &&
			   ( mWords[underlying / WordBits] & bit( underlying ) ) != 0;
	}

	size_t size() const {
		size_t count = 0;
		for ( Uint64 word : mWords )
			count += std::popcount( word );
		return count;
	}

	// Union with another set
	PropertyIdSet& operator|=( const PropertyIdSet& other ) {
		for ( std::size_t i = 0; i < mWords.size(); ++i )
			mWords[i] |= other.mWords[i];
		return *this;
	}

	PropertyIdSet operator|( const PropertyIdSet& other ) const {
		PropertyIdSet result = *this;
		result |= other;
		return result;
	}

	// Intersection with another set
	PropertyIdSet& operator&=( const PropertyIdSet& other ) {
		for ( std::size_t i = 0; i < mWords.size(); ++i )
			mWords[i] &= other.mWords[i];
		return *this;
	}

	PropertyIdSet operator&( const PropertyIdSet& other ) const {
		PropertyIdSet result = *this;
		result &= other;
		return result;
	}

	bool operator==( const PropertyIdSet& other ) const { return mWords == other.mWords; }

	bool operator!=( const PropertyIdSet& other ) const { return mWords != other.mWords; }

	// Iterator support. Iterates through all the PropertyIds that are set (contained).
	inline PropertyIdSetIterator begin() const;
	inline PropertyIdSetIterator end() const;

	// Erases the property id represented by a valid iterator. Invalidates any previous iterators.
	// @return A new valid iterator pointing to the next element or end().
	inline PropertyIdSetIterator erase( const PropertyIdSetIterator& it );

	friend class PropertyIdSetIterator;

  private:
	static constexpr std::size_t WordBits = 64;
	using Words = std::array<Uint64, Capacity / WordBits>;

	Words mWords{};

	static constexpr Uint64 bit( std::size_t index ) { return Uint64( 1 ) << ( index % WordBits ); }

	/** @return The first present index at or after @p from, or Capacity. */
	std::size_t findFrom( std::size_t from ) const {
		if ( from >= Capacity )
			return Capacity;
		std::size_t index = from / WordBits;
		Uint64 word = mWords[index] & ( ~Uint64( 0 ) << ( from % WordBits ) );
		while ( 0 == word ) {
			if ( ++index == mWords.size() )
				return Capacity;
			word = mWords[index];
		}
		return index * WordBits + std::countr_zero( word );
	}
};

class EE_API PropertyIdSetIterator {
  public:
	PropertyIdSetIterator() : container( nullptr ), bitIndex( 0 ) {}

	explicit PropertyIdSetIterator( const PropertyIdSet* container, std::size_t bitIndex ) :
		container( container ), bitIndex( bitIndex ) {}

	PropertyIdSetIterator& operator++() {
		if ( container )
			bitIndex = container->findFrom( bitIndex + 1 );
		return *this;
	}

	bool operator==( const PropertyIdSetIterator& other ) const {
		return container == other.container && bitIndex == other.bitIndex;
	}

	bool operator!=( const PropertyIdSetIterator& other ) const { return !( *this == other ); }

	PropertyId operator*() const { return static_cast<PropertyId>( bitIndex ); }

  private:
	const PropertyIdSet* container;
	std::size_t bitIndex;
	friend PropertyIdSetIterator PropertyIdSet::erase( const PropertyIdSetIterator& );
};

PropertyIdSetIterator PropertyIdSet::begin() const {
	return PropertyIdSetIterator( this, findFrom( 0 ) );
}

PropertyIdSetIterator PropertyIdSet::end() const {
	return PropertyIdSetIterator( this, Capacity );
}

PropertyIdSetIterator PropertyIdSet::erase( const PropertyIdSetIterator& it_in ) {
	PropertyIdSetIterator it = it_in;
	if ( it.container == this && it.bitIndex < Capacity ) {
		mWords[it.bitIndex / WordBits] &= ~bit( it.bitIndex );
		++it;
	}
	return it;
}

static_assert( sizeof( PropertyIdSet ) == 64, "PropertyIdSet must stay at 64 bytes" );

}}} // namespace EE::UI::CSS

#endif // EE_UI_CSS_PROPERTYIDSET_HPP
