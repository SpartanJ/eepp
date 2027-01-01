#include <algorithm>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/css/stylesheetstyle.hpp>

namespace EE { namespace UI { namespace CSS {

StyleSheetStyle::StyleSheetStyle() {}

StyleSheetStyle::StyleSheetStyle( const std::string& selector,
								  const StyleSheetProperties& properties,
								  const StyleSheetVariables& variables,
								  MediaQueryList::ptr mediaQueryList ) :
	mSelector( selector ),
	mProperties( properties ),
	mVariables( variables ),
	mMediaQueryList( mediaQueryList ),
	mAtRuleType( checkAtRule() ) {
	for ( auto& it : mProperties ) {
		it.second.setSpecificity( mSelector.getSpecificity() );
		it.second.setVolatile( !mSelector.isCacheable() );
	}
	for ( auto& it : mVariables ) {
		it.second.setSpecificity( mSelector.getSpecificity() );
	}
}

void StyleSheetStyle::setSelectorSpecificity( const Int64& specificity ) {
	const_cast<StyleSheetSelector&>( mSelector ).setSpecificity( specificity );
	for ( auto& it : mProperties )
		it.second.setSpecificity( specificity );
	for ( auto& it : mVariables )
		it.second.setSpecificity( specificity );
}

bool StyleSheetStyle::declarationOrderLess( const StyleSheetProperty* lhs,
											const StyleSheetProperty* rhs ) {
	if ( lhs->getDeclarationOrder() != rhs->getDeclarationOrder() )
		return lhs->getDeclarationOrder() < rhs->getDeclarationOrder();
	// Programmatic styles can omit declaration order. Let an animation longhand win ties.
	return lhs->getPropertyId() == PropertyId::Animation &&
		   rhs->getPropertyId() != PropertyId::Animation;
}

// Opens the blocks of the media queries, from the outermost one.
static void openMediaQueries( const MediaQueryList* query, std::string& css ) {
	if ( query == nullptr )
		return;
	openMediaQueries( query->getParent().get(), css );
	if ( !query->getQueryString().empty() )
		css += query->getQueryString() + " {\n\n";
}

std::string StyleSheetStyle::build( bool emitMediaQueryStart, bool emitMediaQueryEnd ) {
	std::string css;

	if ( emitMediaQueryStart )
		openMediaQueries( mMediaQueryList.get(), css );

	css += mSelector.getName() + " {\n";

	for ( auto& it : mVariables )
		css += "\t" + it.second.getName() + ": " + it.second.getValue() + ";\n";

	SmallVector<const StyleSheetProperty*, 16> declarations;
	declarations.reserve( mProperties.size() );
	for ( const auto& entry : mProperties )
		declarations.push_back( &entry.second );
	std::stable_sort( declarations.begin(), declarations.end(), declarationOrderLess );
	for ( const auto* property : declarations ) {
		css += "\t" + property->getName() + ": " + property->getValue();
		if ( property->mImportant )
			css += " !important";
		css += ";\n";
	}

	css += "}\n\n";

	if ( emitMediaQueryEnd ) {
		for ( const auto* query = mMediaQueryList.get(); query; query = query->getParent().get() ) {
			if ( !query->getQueryString().empty() )
				css += "}\n\n";
		}
	}

	return css;
}

bool StyleSheetStyle::updatePropertyValue( const std::string& name, const std::string& value ) {
	bool updated = false;
	for ( auto& prop : mProperties ) {
		if ( prop.second.getName() == name ) {
			prop.second.setValue( value, true );
			updated = true;
		}
	}
	return updated;
}

const StyleSheetVariables& StyleSheetStyle::getVariables() const {
	return mVariables;
}

StyleSheetProperty* StyleSheetStyle::getPropertyById( const PropertyId& id ) {
	const auto* def = StyleSheetSpecification::instance()->getProperty( id );
	if ( nullptr == def )
		return nullptr;
	auto it = mProperties.find( def->getId() );
	return it != mProperties.end() ? &it->second : nullptr;
}

const StyleSheetProperty* StyleSheetStyle::getPropertyById( const PropertyId& id ) const {
	const auto* def = StyleSheetSpecification::instance()->getProperty( id );
	if ( nullptr == def )
		return nullptr;
	auto it = mProperties.find( def->getId() );
	return it != mProperties.end() ? &it->second : nullptr;
}

const StyleSheetProperty*
StyleSheetStyle::getPropertyByDefinition( const PropertyDefinition* def ) const {
	for ( auto& prop : mProperties ) {
		if ( NULL != prop.second.getPropertyDefinition() &&
			 prop.second.getPropertyDefinition() == def ) {
			return &prop.second;
		}
	}

	return nullptr;
}

StyleSheetProperty* StyleSheetStyle::getPropertyByNameHash( const String::HashType& id ) {
	auto it = mProperties.find( id );

	if ( it != mProperties.end() )
		return &it->second;

	return nullptr;
}

void StyleSheetStyle::setProperty( const StyleSheetProperty& property ) {
	// A later index set on its own is merged into the list declared before it. A declaration,
	// at index 0, replaces the whole list, as a shorter one does.
	if ( NULL != property.getPropertyDefinition() &&
		 property.getPropertyDefinition()->isIndexed() && property.getIndex() > 0 ) {
		const StyleSheetProperty* currentProperty = getPropertyById( property.getPropertyId() );
		std::vector<std::string> values;
		if ( nullptr == currentProperty ) {
			if ( property.getIndex() > 0 ) {
				for ( size_t i = 0; i < property.getIndex(); i++ ) {
					values.emplace_back( property.getPropertyDefinition()->getDefaultValue() );
				}
			}
			values.emplace_back( property.getValue() );
		} else {
			size_t maxIndex =
				eemax( currentProperty->getPropertyIndexCount(), (size_t)property.getIndex() );
			for ( size_t i = 0; i < maxIndex; i++ ) {
				if ( property.getIndex() == i ) {
					values.emplace_back( property.getValue() );
				} else if ( i < currentProperty->getPropertyIndexCount() ) {
					values.emplace_back( currentProperty->getPropertyIndex( i ).getValue() );
				} else {
					values.emplace_back( property.getPropertyDefinition()->getDefaultValue() );
				}
			}
		}
		StyleSheetProperty merged( property.getPropertyDefinition(), String::join( values, ',' ) );
		// Declared where the index set is.
		merged.setSpecificity( property.getSpecificity() );
		merged.setDeclarationOrder( property.getDeclarationOrder() );
		mProperties[property.getId()] = std::move( merged );
	} else {
		mProperties[property.getId()] = property;
	}
}

void StyleSheetStyle::clearProperties() {
	mProperties.clear();
}

void StyleSheetStyle::clearCachedProperties() {
	std::erase_if( mProperties,
				   []( const auto& property ) { return property.second.isCachedProperty(); } );
}

bool StyleSheetStyle::hasProperties() const {
	return !mProperties.empty();
}

bool StyleSheetStyle::hasProperty( PropertyId id ) const {
	const auto* def = StyleSheetSpecification::instance()->getProperty( id );
	return def && mProperties.find( def->getId() ) != mProperties.end();
}

bool StyleSheetStyle::hasProperty( const std::string& name ) const {
	return std::find_if( mProperties.begin(), mProperties.end(), [&name]( const auto& prop ) {
			   return prop.second.getPropertyDefinition() &&
					  prop.second.getPropertyDefinition()->getName() == name;
		   } ) != mProperties.end();
}

bool StyleSheetStyle::hasVariables() const {
	return !mVariables.empty();
}

bool StyleSheetStyle::hasVariable( const std::string& name ) const {
	return !getVariableByName( name ).isEmpty();
}

StyleSheetVariable StyleSheetStyle::getVariableByName( const std::string& name ) const {
	auto it = mVariables.find( String::hash( name ) );

	if ( it != mVariables.end() )
		return it->second;

	return StyleSheetVariable();
}

void StyleSheetStyle::setVariable( const StyleSheetVariable& variable,
								   bool setSelectorSpecificity ) {
	mVariables[variable.getNameHash()] = variable;
	if ( setSelectorSpecificity )
		mVariables[variable.getNameHash()].setSpecificity( mSelector.getSpecificity() );
}

const MediaQueryList::ptr& StyleSheetStyle::getMediaQueryList() const {
	return mMediaQueryList;
}

bool StyleSheetStyle::isAtRule() const {
	return mAtRuleType != AtRuleType::None;
}

const AtRuleType& StyleSheetStyle::getAtRuleType() const {
	return mAtRuleType;
}

const Uint32& StyleSheetStyle::getMarker() const {
	return mMarker;
}

void StyleSheetStyle::setMarker( const Uint32& marker ) {
	mMarker = marker;
	if ( mMediaQueryList )
		mMediaQueryList->setMarker( marker );
}

AtRuleType StyleSheetStyle::checkAtRule() {
	if ( mSelector.getName() == "@font-face" ) {
		return AtRuleType::FontFace;
	} else if ( mSelector.getName() == "@glyph-icon" ) {
		return AtRuleType::GlyphIcon;
	}

	return AtRuleType::None;
}

}}} // namespace EE::UI::CSS
