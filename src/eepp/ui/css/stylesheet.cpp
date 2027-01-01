#include <algorithm>
#include <array>
#include <eepp/system/functionstring.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/css/stylesheet.hpp>
#include <eepp/ui/css/stylesheetproperty.hpp>
#include <eepp/ui/css/stylesheetselector.hpp>
#include <eepp/ui/uiwidget.hpp>

namespace EE { namespace UI { namespace CSS {

StyleSheet::StyleSheet() {}

void StyleSheet::clear() {
	mVersion = 1;
	mMarker = 0;
	mNodes.clear();
	mNodeIndex.clear();
	mClassNodeIndex.clear();
	mStyleSourceOrder.clear();
	mNextStyleSourceOrder = 0;
	mMediaQueryList.clear();
	mActiveMediaQueries.clear();
	mKeyframesMap.clear();
	mNodeCache.clear();
}

template <class T> inline void HashCombine( std::size_t& seed, const T& v ) {
	std::hash<T> hasher;
	seed ^= hasher( v ) + 0x9e3779b9 + ( seed << 6 ) + ( seed >> 2 );
}

size_t StyleSheet::nodeHash( const std::string& tag, const std::string& id ) {
	size_t seed = 0;
	if ( !tag.empty() )
		seed = std::hash<std::string>()( tag );
	if ( !id.empty() )
		HashCombine( seed, id );
	return seed;
}

void StyleSheet::invalidateCache() {
	mNodeCache.clear();
	mVersion++;
}

const Uint32& StyleSheet::getMarker() const {
	return mMarker;
}

void StyleSheet::setMarker( const Uint32& marker ) {
	if ( marker == mMarker )
		return;

	mMarker = marker;

	for ( auto& node : mNodes )
		node->setMarker( marker );

	for ( auto& keyframes : mKeyframesMap )
		keyframes.second.setMarker( marker );
}

void StyleSheet::removeAllWithMarker( const Uint32& marker ) {
	std::erase_if( mStyleSourceOrder,
				   [marker]( const auto& pair ) { return pair.first->getMarker() == marker; } );
	std::erase_if( mNodeIndex, [marker]( auto& pair ) {
		std::erase_if( pair.second,
					   [marker]( const auto& node ) { return node->getMarker() == marker; } );
		return pair.second.empty(); // If true, the map entry is erased
	} );
	std::erase_if( mClassNodeIndex, [marker]( auto& pair ) {
		std::erase_if( pair.second,
					   [marker]( const auto& node ) { return node->getMarker() == marker; } );
		return pair.second.empty();
	} );

	std::erase_if( mNodes, [marker]( const auto& node ) { return node->getMarker() == marker; } );

	std::erase_if( mMediaQueryList, [this, marker]( const auto& mediaQueryList ) {
		if ( mediaQueryList->getMarker() != marker )
			return false;
		mActiveMediaQueries.erase( mediaQueryList.get() );
		return true;
	} );

	std::erase_if( mKeyframesMap,
				   [marker]( const auto& pair ) { return pair.second.getMarker() == marker; } );

	invalidateCache();
}

void StyleSheet::removeAllWithoutMarker( const Uint32& marker ) {
	std::erase_if( mStyleSourceOrder,
				   [marker]( const auto& pair ) { return pair.first->getMarker() != marker; } );
	std::erase_if( mNodeIndex, [marker]( auto& pair ) {
		std::erase_if( pair.second, [marker]( const auto& node ) {
			return node->getMarker() != marker; // Notice the !=
		} );
		return pair.second.empty();
	} );
	std::erase_if( mClassNodeIndex, [marker]( auto& pair ) {
		std::erase_if( pair.second,
					   [marker]( const auto& node ) { return node->getMarker() != marker; } );
		return pair.second.empty();
	} );

	std::erase_if( mNodes, [marker]( const auto& node ) { return node->getMarker() != marker; } );

	std::erase_if( mMediaQueryList, [this, marker]( const auto& mediaQueryList ) {
		if ( mediaQueryList->getMarker() == marker )
			return false;
		mActiveMediaQueries.erase( mediaQueryList.get() );
		return true;
	} );

	std::erase_if( mKeyframesMap,
				   [marker]( const auto& pair ) { return pair.second.getMarker() != marker; } );

	invalidateCache();
}

void StyleSheet::setSelectorSpecificity( const Int64& specificity ) {
	for ( auto& node : mNodes )
		node->setSelectorSpecificity( specificity );
	invalidateCache();
}

StyleSheet StyleSheet::getAllWithMarker( const Uint32& marker ) const {
	StyleSheet style;
	for ( auto node : mNodes ) {
		if ( node->getMarker() == marker ) {
			const SourcePosition& position = mStyleSourceOrder.at( node.get() );
			style.addStyle( node, position.styleSheet, position.rule );
		}
	}
	style.mNextStyleSourceOrder = mNextStyleSourceOrder;
	return style;
}

StyleSheet StyleSheet::getAllWithMarkers() const {
	StyleSheet style;
	for ( auto node : mNodes ) {
		if ( node->getMarker() != 0 ) {
			const SourcePosition& position = mStyleSourceOrder.at( node.get() );
			style.addStyle( node, position.styleSheet, position.rule );
		}
	}
	style.mNextStyleSourceOrder = mNextStyleSourceOrder;
	return style;
}

bool StyleSheet::markerExists( const Uint32& marker ) const {
	for ( auto node : mNodes ) {
		if ( node->getMarker() == marker )
			return true;
	}
	return false;
}

std::vector<std::shared_ptr<StyleSheetStyle>>
StyleSheet::findStyleFromSelectorName( const std::string& selector ) const {
	std::vector<std::shared_ptr<StyleSheetStyle>> found;
	for ( const auto& node : mNodes ) {
		if ( selector == node->getSelector().getName() )
			found.push_back( node );
	}
	return found;
}

bool StyleSheet::refreshCacheFromStyles(
	const std::vector<std::shared_ptr<StyleSheetStyle>>& styles ) {
	bool refreshed = false;
	for ( const auto& style : styles ) {
		for ( auto& node : mNodeCache ) {
			for ( const auto& nodeStyle : node.second->getStyles() ) {
				if ( nodeStyle == style.get() ) {
					node.second->refresh();
					refreshed = true;
					mVersion++;
				}
			}
		}
	}
	return refreshed;
}

const Uint64& StyleSheet::getVersion() const {
	return mVersion;
}

StyleSheet& StyleSheet::operator=( const StyleSheet& other ) {
	mVersion += other.mVersion; // Increase version since the original stylesheet changed
	mMarker = other.mMarker;
	mNodes = other.mNodes;
	mNodeIndex = other.mNodeIndex;
	mClassNodeIndex = other.mClassNodeIndex;
	mStyleSourceOrder = other.mStyleSourceOrder;
	mNextStyleSourceOrder = other.mNextStyleSourceOrder;
	mMediaQueryList = other.mMediaQueryList;
	mActiveMediaQueries = other.mActiveMediaQueries;
	mKeyframesMap = other.mKeyframesMap;
	mNodeCache = other.mNodeCache;
	return *this;
}

bool StyleSheet::addStyleToNodeIndex( StyleSheetStyle* style ) {
	if ( style->hasProperties() || style->hasVariables() ) {
		const auto& selector = style->getSelector();
		const std::string& id = selector.getSelectorId();
		const std::string& tag = selector.getSelectorTagName();
		if ( id.empty() ) {
			const auto& rule = selector.getRule( 0 );
			if ( rule.hasClasses() ) {
				// Use one mandatory class as the candidate anchor. Indexing every required class
				// would duplicate the rule for elements that have several of them. The normal
				// selector match below still validates the tag, all classes, and other constraints.
				auto& nodes = mClassNodeIndex[rule.getBestClassHash()];
				if ( std::find( nodes.begin(), nodes.end(), style ) == nodes.end() ) {
					nodes.push_back( style );
					return true;
				}
				Log::debug( "Ignored style %s", selector.getName().c_str() );
				return false;
			}
		}
		size_t nodeHash = this->nodeHash( "*" == tag ? "" : tag, id );
		StyleSheetStyleVector& nodes = mNodeIndex[nodeHash];
		auto it = std::find( nodes.begin(), nodes.end(), style );
		if ( it == nodes.end() ) {
			nodes.push_back( style );
			return true;
		} else {
			Log::debug( "Ignored style %s", style->getSelector().getName().c_str() );
		}
	}
	return false;
}

void StyleSheet::addStyle( std::shared_ptr<StyleSheetStyle> node ) {
	addStyle( std::move( node ), reserveSourceOrder(), 0 );
}

void StyleSheet::addStyle( std::shared_ptr<StyleSheetStyle> node, SourceOrder sourceOrder,
						   Uint32 ruleOrder ) {
	if ( addStyleToNodeIndex( node.get() ) ) {
		mStyleSourceOrder[node.get()] = { sourceOrder, ruleOrder };
		mNodes.push_back( node );
	}
	addMediaQueryList( node->getMediaQueryList() );
	mVersion++;
}

StyleSheet::SourceOrder StyleSheet::reserveSourceOrder() {
	return mNextStyleSourceOrder++;
}

bool StyleSheet::isEmpty() const {
	return mNodes.empty();
}

std::string StyleSheet::print() {
	std::string str;
	std::map<MediaQueryList::ptr, std::vector<StyleSheetStyle*>> byMQ;

	for ( size_t i = 0; i < mNodes.size(); ++i ) {
		auto node = mNodes[i];
		byMQ[node->getMediaQueryList()].emplace_back( node.get() );
	}

	for ( const auto& mq : byMQ ) {
		bool first = true;
		for ( size_t q = 0; q < mq.second.size(); ++q ) {
			const auto& style = mq.second[q];
			str += style->build( first, q == mq.second.size() - 1 );
			first = false;
		}
	}

	return str;
}

void StyleSheet::combineStyleSheet( const StyleSheet& styleSheet ) {
	combineStyleSheet( styleSheet, reserveSourceOrder() );
}

void StyleSheet::combineStyleSheet( const StyleSheet& styleSheet, SourceOrder sourceOrder ) {
	Uint32 ruleOrder = 0;
	for ( auto& style : styleSheet.getStyles() )
		addStyle( style, sourceOrder, ruleOrder++ );

	addKeyframes( styleSheet.getKeyframes() );
}

// This is based on the RmlUi implementation.
std::shared_ptr<ElementDefinition> StyleSheet::getElementStyles( UIWidget* element,
																 const bool& applyPseudo ) const {
	// Raw text inherits its element parent's text style; it is not an element targeted by CSS.
	// Giving it a widget background would paint over glyphs drawn by the parent rich-text stream.
	if ( element->isTextNode() )
		return nullptr;

	static StyleSheetStyleVector applicableNodes;
	applicableNodes.clear();

	const std::string& tag = element->getElementTag();
	const std::string& id = element->getId();
	// Anonymous HTML control content ignores author CSS but retains the existing UA defaults,
	// which loadHTMLDefaults marks with negative specificity in the document stylesheet.
	const bool privateDefaults = element->getFlags() & UI_IGNORE_GLOBAL_CSS;
	const bool applyPseudoClasses = applyPseudo;

	std::array<size_t, 4> nodeHash;
	int numHashes = 2;

	nodeHash[0] = 0;
	nodeHash[1] = this->nodeHash( tag, "" );

	if ( !id.empty() ) {
		numHashes = 4;
		nodeHash[2] = this->nodeHash( "", id );
		nodeHash[3] = this->nodeHash( tag, id );
	}

	for ( int i = 0; i < numHashes; i++ ) {
		auto itNodes = mNodeIndex.find( nodeHash[i] );
		if ( itNodes != mNodeIndex.end() ) {
			const StyleSheetStyleVector& nodes = itNodes->second;
			for ( StyleSheetStyle* node : nodes ) {
				if ( ( !privateDefaults || node->getSelector().getSpecificity() < 0 ) &&
					 isMediaValid( node->getMediaQueryList() ) &&
					 node->getSelector().select( element, applyPseudoClasses ) ) {
					applicableNodes.push_back( node );
				}
			}
		}
	}

	for ( auto classHash : element->getClassHashes() ) {
		auto itNodes = mClassNodeIndex.find( classHash );
		if ( itNodes == mClassNodeIndex.end() )
			continue;
		for ( StyleSheetStyle* node : itNodes->second ) {
			if ( ( !privateDefaults || node->getSelector().getSpecificity() < 0 ) &&
				 isMediaValid( node->getMediaQueryList() ) &&
				 node->getSelector().select( element, applyPseudoClasses ) )
				applicableNodes.push_back( node );
		}
	}

	std::sort( applicableNodes.begin(), applicableNodes.end(),
			   [this]( const auto* lhs, const auto* rhs ) {
				   const auto lhsSpecificity = lhs->getSelector().getSpecificity();
				   const auto rhsSpecificity = rhs->getSelector().getSpecificity();
				   if ( lhsSpecificity != rhsSpecificity )
					   return lhsSpecificity < rhsSpecificity;
				   return mStyleSourceOrder.at( lhs ) < mStyleSourceOrder.at( rhs );
			   } );

	if ( applicableNodes.empty() )
		return nullptr;

	size_t seed = 0;
	for ( const StyleSheetStyle* node : applicableNodes )
		HashCombine( seed, node );

	auto cacheIterator = mNodeCache.find( seed );
	if ( cacheIterator != mNodeCache.end() )
		return cacheIterator->second;

	auto newDefinition = std::make_shared<ElementDefinition>( applicableNodes );
	mNodeCache[seed] = newDefinition;

	return newDefinition;
}

static void resolvePropertyValueURLs( StyleSheetProperty& prop, const URI& baseURI ) {
	const std::string& value = prop.getValue();
	if ( value.find( "url(" ) == std::string::npos )
		return;

	FunctionString func = FunctionString::parse( value );
	if ( func.getName() != "url" || func.getParameters().empty() )
		return;

	std::string param = func.getParameters()[0];
	if ( !param.empty() && param.front() == '\'' && param.back() == '\'' )
		param = param.substr( 1, param.size() - 2 );
	else if ( !param.empty() && param.front() == '"' && param.back() == '"' )
		param = param.substr( 1, param.size() - 2 );

	if ( param.empty() || param[0] == '@' || String::startsWith( param, "data:image/" ) )
		return;

	URI resolved( baseURI );
	resolved.resolve( URI( param ) );
	if ( resolved.getScheme().empty() )
		resolved.setScheme( resolved.getAuthority().empty() ? "file" : "https" );
	if ( resolved != URI( param ) )
		prop.setValue( "url(" + resolved.toString() + ")", true );
}

static void resolvePropertyRelativeURLs( StyleSheetProperty& prop, const URI& baseURI ) {
	size_t indexCount = prop.getPropertyIndexCount();
	if ( indexCount > 0 ) {
		std::string newValue;
		for ( size_t i = 0; i < indexCount; i++ ) {
			auto* indexed = prop.getPropertyIndexRef( i );
			if ( indexed ) {
				resolvePropertyValueURLs( *indexed, baseURI );
				if ( i > 0 )
					newValue += ", ";
				newValue += indexed->getValue();
			}
		}
		prop.setValue( newValue, true );
	} else {
		resolvePropertyValueURLs( prop, baseURI );
	}
}

void StyleSheet::resolveRelativeURLs( const URI& baseURI, size_t firstStyle ) {
	if ( baseURI.empty() )
		return;
	for ( size_t i = firstStyle; i < mNodes.size(); ++i ) {
		for ( auto& property : mNodes[i]->getPropertiesRef() )
			resolvePropertyRelativeURLs( property.second, baseURI );
	}
}

const std::vector<std::shared_ptr<StyleSheetStyle>>& StyleSheet::getStyles() const {
	return mNodes;
}

std::vector<std::shared_ptr<StyleSheetStyle>>
StyleSheet::getStylesFromSelector( const std::string& selector ) const {
	std::vector<std::shared_ptr<StyleSheetStyle>> found;
	for ( const auto& node : mNodes )
		if ( isMediaValid( node->getMediaQueryList() ) &&
			 node->getSelector().getName() == selector )
			found.push_back( node );
	return found;
}

std::shared_ptr<StyleSheetStyle>
StyleSheet::getStyleFromSelector( const std::string& selector, bool searchBySpecificity ) const {
	if ( !searchBySpecificity ) {
		for ( const auto& node : mNodes )
			if ( node->getSelector().getName() == selector )
				return node;
	} else {
		std::vector<std::shared_ptr<StyleSheetStyle>> found;
		for ( const auto& node : mNodes )
			if ( isMediaValid( node->getMediaQueryList() ) &&
				 node->getSelector().getName() == selector )
				found.push_back( node );
		if ( !found.empty() ) {
			std::stable_sort( found.begin(), found.end(),
							  []( const std::shared_ptr<StyleSheetStyle>& lhs,
								  const std::shared_ptr<StyleSheetStyle>& rhs ) {
								  if ( ( lhs->getMediaQueryList() == nullptr ) !=
									   ( rhs->getMediaQueryList() == nullptr ) ) {
									  return ( lhs->getMediaQueryList() == nullptr ) >
											 ( rhs->getMediaQueryList() == nullptr );
								  }
								  return lhs->getSelector().getSpecificity() <
										 rhs->getSelector().getSpecificity();
							  } );
			return found.back();
		}
	}
	return {};
}

bool StyleSheet::updateMediaLists( const MediaFeatures& features ) {
	if ( mMediaQueryList.empty() )
		return false;

	bool updateStyles = false;

	for ( auto iter = mMediaQueryList.begin(); iter != mMediaQueryList.end(); iter++ ) {
		const auto* query = iter->get();
		if ( ( *iter )->matches( features ) ) {
			if ( mActiveMediaQueries.insert( query ).second )
				updateStyles = true;
		} else if ( mActiveMediaQueries.erase( query ) ) {
			updateStyles = true;
		}
	}

	if ( updateStyles )
		mVersion++;

	return updateStyles;
}

bool StyleSheet::isMediaQueryListEmpty() const {
	return mMediaQueryList.empty();
}

void StyleSheet::addMediaQueryList( MediaQueryList::ptr list ) {
	if ( list ) {
		if ( std::find( mMediaQueryList.begin(), mMediaQueryList.end(), list ) ==
			 mMediaQueryList.end() ) {
			mMediaQueryList.push_back( list );
		}
	}
}

StyleSheetStyleVector StyleSheet::getStyleSheetStyleByAtRule( const AtRuleType& atRuleType ) const {
	StyleSheetStyleVector vector;
	for ( auto& node : mNodes )
		if ( node->getAtRuleType() == atRuleType )
			vector.push_back( node.get() );

	std::sort( vector.begin(), vector.end(), []( const auto& left, const auto& right ) {
		bool leftHasIt = left->hasProperty( PropertyId::FontStyle );
		bool rightHasIt = right->hasProperty( PropertyId::FontStyle );
		return leftHasIt < rightHasIt;
	} );

	return vector;
}

bool StyleSheet::isKeyframesDefined( const std::string& keyframesName ) const {
	return mKeyframesMap.find( keyframesName ) != mKeyframesMap.end();
}

const KeyframesDefinition&
StyleSheet::getKeyframesDefinition( const std::string& keyframesName ) const {
	static KeyframesDefinition EMPTY;
	const auto& it = mKeyframesMap.find( keyframesName );
	if ( it != mKeyframesMap.end() ) {
		return it->second;
	}
	return EMPTY;
}

void StyleSheet::addKeyframes( const KeyframesDefinition& keyframes ) {
	// "none" is a reserved keyword
	if ( keyframes.getName() != "none" )
		mKeyframesMap[keyframes.getName()] = keyframes;

	mVersion++;
}

void StyleSheet::addKeyframes( const KeyframesDefinitionMap& keyframesMap ) {
	for ( auto& keyframes : keyframesMap ) {
		addKeyframes( keyframes.second );
	}
}

const KeyframesDefinitionMap& StyleSheet::getKeyframes() const {
	return mKeyframesMap;
}

}}} // namespace EE::UI::CSS
