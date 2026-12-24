#include <eepp/config.hpp>
#include <eepp/core/string.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/css/propertyspecification.hpp>
#include <string>
#include <string_view>

namespace EE { namespace UI { namespace CSS {

PropertyDefinition::PropertyDefinition( PropertyId propertyId, std::string_view name,
										std::string_view defaultValue, const bool& inherited ) :
	mName( name ),
	mId( String::hash( name ) ),
	mPropertyId( propertyId ),
	mDefaultValue( defaultValue ),
	mInherited( inherited ),
	mIndexed( false ),
	mRelativeTarget( PropertyRelativeTarget::None ),
	mPropertyType( PropertyType::Undefined ) {}

const std::string& PropertyDefinition::getName() const {
	return mName;
}

const String::HashType& PropertyDefinition::getId() const {
	return mId;
}

PropertyId PropertyDefinition::getPropertyId() const {
	return mPropertyId;
}

const std::string& PropertyDefinition::getDefaultValue() const {
	return mDefaultValue;
}

bool PropertyDefinition::isInherited() const {
	return mInherited;
}

const PropertyRelativeTarget& PropertyDefinition::getRelativeTarget() const {
	return mRelativeTarget;
}

PropertyDefinition&
PropertyDefinition::setRelativeTarget( const PropertyRelativeTarget& relativeTarget ) {
	mRelativeTarget = relativeTarget;
	return *this;
}

PropertyDefinition& PropertyDefinition::setType( const PropertyType& propertyType ) {
	mPropertyType = propertyType;
	return *this;
}

const PropertyType& PropertyDefinition::getType() const {
	return mPropertyType;
}

PropertyDefinition& PropertyDefinition::addAlias( const std::string& alias ) {
	String::HashType aliasId = String::hash( alias );
	mAliases.push_back( alias );
	mAliasesHash.push_back( aliasId );
	PropertySpecification::instance()->addPropertyAlias( alias, this );
	return *this;
}

bool PropertyDefinition::isAlias( const std::string& alias ) const {
	return isAlias( String::hash( alias ) );
}

bool PropertyDefinition::isAlias( const Uint32& id ) const {
	size_t size = mAliasesHash.size();
	for ( size_t i = 0; i < size; i++ ) {
		if ( mAliasesHash[i] == id )
			return true;
	}
	return false;
}

bool PropertyDefinition::isDefinition( const std::string& name ) const {
	return isDefinition( String::hash( name ) );
}

bool PropertyDefinition::isDefinition( const Uint32& id ) const {
	return mId == id || isAlias( id );
}

PropertyDefinition& PropertyDefinition::setIndexed() {
	mIndexed = true;
	return *this;
}

const bool& PropertyDefinition::isIndexed() const {
	return mIndexed;
}

}}} // namespace EE::UI::CSS
