#include <algorithm>
#include <eepp/config.hpp>
#include <eepp/core/memorymanager.hpp>
#include <eepp/core/string.hpp>
#include <eepp/system/color.hpp>
#include <eepp/ui/css/propertyspecification.hpp>
#include <eepp/ui/css/shorthanddefinition.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <string>
#include <vector>

using namespace EE::System;

namespace EE { namespace UI { namespace CSS {

ShorthandDefinition* ShorthandDefinition::New( ShorthandId shorthandId, const std::string& name,
											   const std::vector<std::string>& properties,
											   const std::string& shorthandParserName ) {
	return eeNew( ShorthandDefinition, ( shorthandId, name, properties, shorthandParserName ) );
}

ShorthandDefinition::ShorthandDefinition( ShorthandId shorthandId, const std::string& name,
										  const std::vector<std::string>& properties,
										  const std::string& shorthandParserName ) :
	mName( name ),
	mFuncName( shorthandParserName ),
	mId( String::hash( name ) ),
	mShorthandId( shorthandId ),
	mProperties( properties ) {
	for ( auto& sep : { "-", "_" } ) {
		if ( mName.find( sep ) != std::string::npos ) {
			std::string alias( name );
			String::replaceAll( alias, sep, "" );
			addAlias( alias );
		}
	}
}

std::vector<StyleSheetProperty> ShorthandDefinition::parse( std::string value ) const {
	return StyleSheetSpecification::instance()->getShorthandParser( mFuncName )( this, value );
}

const std::string& ShorthandDefinition::getName() const {
	return mName;
}

const String::HashType& ShorthandDefinition::getId() const {
	return mId;
}

ShorthandId ShorthandDefinition::getShorthandId() const {
	return mShorthandId;
}

const std::vector<std::string>& ShorthandDefinition::getProperties() const {
	return mProperties;
}

ShorthandDefinition& ShorthandDefinition::addAlias( const std::string& alias ) {
	mAliases.push_back( alias );
	mAliasesHash.push_back( String::hash( alias ) );
	PropertySpecification::instance()->addShorthandAlias( alias, this );
	return *this;
}

bool ShorthandDefinition::isAlias( const std::string& alias ) const {
	return isAlias( String::hash( alias ) );
}

bool ShorthandDefinition::isAlias( const String::HashType& id ) const {
	return std::find( mAliasesHash.begin(), mAliasesHash.end(), id ) != mAliasesHash.end();
}

bool ShorthandDefinition::isDefinition( const std::string& name ) const {
	return isDefinition( String::hash( name ) );
}

bool ShorthandDefinition::isDefinition( const String::HashType& id ) const {
	return mId == id || isAlias( id );
}

}}} // namespace EE::UI::CSS
