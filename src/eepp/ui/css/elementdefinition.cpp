#include "cssfunctionbounds.hpp"
#include <algorithm>
#include <eepp/system/functionstring.hpp>
#include <eepp/ui/css/elementdefinition.hpp>

namespace EE { namespace UI { namespace CSS {

ElementDefinition::ElementDefinition( const StyleSheetStyleVector& styleSheetStyles ) :
	mStyles( styleSheetStyles ), mStructurallyVolatile( false ) {
	refresh();
}

StyleSheetProperty* ElementDefinition::getProperty( const PropertyId& id ) {
	const Uint16 slot = getPropertySlot( id );
	return slot != NoSlot ? mSlotProperties[slot] : nullptr;
}

StyleSheetProperty* ElementDefinition::getPropertyByNameHash( const String::HashType& id ) {
	auto it = mProperties.find( id );
	return it != mProperties.end() ? &it->second : nullptr;
}

const PropertyIdSet& ElementDefinition::getPropertyIds() const {
	return mPropertyIds;
}

void ElementDefinition::addFontRelativeIds( PropertyIdSet& ids ) const {
	for ( const StyleSheetProperty* property : mSlotProperties ) {
		if ( property->usesFontRelativeLength() )
			ids.insert( property->getPropertyId() );
	}
}

const StyleSheetProperties& ElementDefinition::getProperties() const {
	return mProperties;
}

const std::vector<const StyleSheetProperty*>& ElementDefinition::getTransitionProperties() const {
	return mTransitionProperties;
}

const ComputedTransitions& ElementDefinition::getTransitions() const {
	return mTransitions;
}

const std::vector<const StyleSheetProperty*>& ElementDefinition::getAnimationProperties() const {
	return mAnimationProperties;
}

const StyleSheetVariables& ElementDefinition::getVariables() const {
	return mVariables;
}

bool ElementDefinition::isStructurallyVolatile() const {
	return mStructurallyVolatile;
}

const StyleSheetStyleVector& ElementDefinition::getStyles() const {
	return mStyles;
}

void ElementDefinition::refresh() {
	mProperties.clear();
	mPropertySlots.clear();
	mSlotProperties.clear();
	mResolvedProperties.clear();
	mTransitionProperties.clear();
	mAnimationProperties.clear();
	mPropertyIds.clear();
	mStructurallyVolatile = false;
	mUsesDirection = false;
	for ( auto& styleSheetStyle : mStyles ) {
		const StyleSheetProperties& properties = styleSheetStyle->getProperties();
		const auto firstAnimation = mAnimationProperties.size();

		if ( styleSheetStyle->getSelector().isStructurallyVolatile() )
			mStructurallyVolatile = true;
		mUsesDirection |= styleSheetStyle->getSelector().mUsesDirection;

		for ( auto iterator = properties.begin(); iterator != properties.end(); ++iterator ) {
			const StyleSheetProperty& property = iterator->second;
			const auto& it = mProperties.find( property.getId() );

			if ( it == mProperties.end() ||
				 property.getSpecificity() >= it->second.getSpecificity() ) {
				mProperties[property.getId()] = property;
			}

			if ( String::startsWith( property.getName(), "transition" ) )
				mTransitionProperties.push_back( &property );
			else if ( String::startsWith( property.getName(), "animation" ) )
				mAnimationProperties.push_back( &property );
		}

		// Preserve matched-rule order, then recover the declaration order within each rule.
		if ( mAnimationProperties.size() - firstAnimation > 1 ) {
			std::sort( mAnimationProperties.begin() + firstAnimation, mAnimationProperties.end(),
					   StyleSheetStyle::declarationOrderLess );
		}

		findVariables( styleSheetStyle );
	}

	resolveVariables();
	mTransitions = ComputedTransitions::parse( mTransitionProperties );

	for ( auto& property : mProperties ) {
		// Only registered properties participate in the dense ID set. Unknown
		// and data-* properties stay keyed by their own name hash in
		// mProperties but never occupy a PropertyIdSet bit.
		const auto* definition = property.second.getPropertyDefinition();
		if ( nullptr == definition || definition->getPropertyId() == PropertyId::Invalid )
			continue;
		mPropertyIds.insert( definition->getPropertyId() );
		const auto index = static_cast<size_t>( definition->getPropertyId() );
		if ( index >= mPropertySlots.size() )
			mPropertySlots.resize( index + 1, NoSlot );
		mPropertySlots[index] = static_cast<Uint16>( mSlotProperties.size() );
		mSlotProperties.push_back( &property.second );
	}
	mResolvedProperties.resize( mSlotProperties.size() );
}

void ElementDefinition::findVariables( const StyleSheetStyle* style ) {
	for ( const auto& vars : style->getVariables() ) {
		const StyleSheetVariable& variable = vars.second;
		const auto& it = mVariables.find( variable.getNameHash() );
		if ( it == mVariables.end() || variable.getSpecificity() >= it->second.getSpecificity() ) {
			mVariables[variable.getNameHash()] = variable;
		}
	}
}

static void resolveVarValue( std::string& value, const StyleSheetVariables& variables,
							 UnorderedSet<String::HashType>& visited, int depth = 0 ) {
	static constexpr int maxDepth = 32;
	if ( depth > maxDepth )
		return;

	std::string::size_type tokenStart = 0;

	while ( true ) {
		tokenStart = CSSFunctionBounds::findFunction( value, "var(", tokenStart );
		if ( tokenStart == std::string::npos )
			return;

		std::string::size_type tokenEnd = CSSFunctionBounds::findFunctionEnd( value, tokenStart );
		if ( tokenEnd == std::string::npos )
			return;

		std::string varDef( value, tokenStart, tokenEnd + 1 - tokenStart );
		System::FunctionString functionType = System::FunctionString::parse( varDef );

		if ( functionType.getParameters().empty() ) {
			tokenStart = tokenEnd;
			continue;
		}

		bool resolved = false;
		for ( auto& param : functionType.getParameters() ) {
			if ( String::startsWith( param, "--" ) ) {
				auto it = variables.find( String::hash( param ) );
				if ( it != variables.end() &&
					 visited.find( it->second.getNameHash() ) == visited.end() ) {
					visited.insert( it->second.getNameHash() );
					std::string deepValue( it->second.getValue() );
					resolveVarValue( deepValue, variables, visited, depth + 1 );
					CSSFunctionBounds::replaceOutsideQuotes( value, varDef, deepValue );
					resolved = true;
					break;
				}
			}
		}

		if ( resolved )
			tokenStart = 0;
		else
			tokenStart = tokenEnd;
	}
}

void ElementDefinition::resolveVariables() {
	static UnorderedSet<String::HashType> visited;
	for ( auto& varPair : mVariables ) {
		std::string value( varPair.second.getValue() );
		visited.clear();
		resolveVarValue( value, mVariables, visited );
		varPair.second.setValue( value );
	}
}

}}} // namespace EE::UI::CSS
