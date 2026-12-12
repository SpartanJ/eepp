#include <array>
#include <eepp/ui/css/animationdefinition.hpp>
#include <eepp/ui/css/declarationparser.hpp>
#include <eepp/ui/css/timingfunction.hpp>

namespace EE { namespace UI { namespace CSS {

namespace {

bool isTime( std::string_view value ) {
	value = String::trim( value, " \t\n\r\f\v" );
	if ( value.empty() )
		return false;
	auto lower = []( char character ) {
		return character >= 'A' && character <= 'Z' ? character + ( 'a' - 'A' ) : character;
	};
	std::size_t suffixSize = 0;
	if ( value.size() >= 2 && lower( value[value.size() - 2] ) == 'm' &&
		 lower( value.back() ) == 's' )
		suffixSize = 2;
	else if ( lower( value.back() ) == 's' || lower( value.back() ) == 'm' )
		suffixSize = 1;
	if ( 0 == suffixSize || value.size() == suffixSize )
		return false;
	double number = 0;
	std::string_view numberView = value.substr( 0, value.size() - suffixSize );
	if ( !numberView.empty() && numberView.front() == '+' )
		numberView.remove_prefix( 1 );
	return String::fromString( number, numberView );
}

} // namespace

UnorderedMap<std::string, AnimationDefinition> AnimationDefinition::parseAnimationProperties(
	const std::vector<const StyleSheetProperty*>& stylesheetProperties ) {
	constexpr auto firstId = static_cast<size_t>( PropertyId::Animation );
	constexpr auto lastId = static_cast<size_t>( PropertyId::AnimationTimingFunction );
	std::array<const StyleSheetProperty*, lastId - firstId + 1> winners{};

	// The shorthand sets every field, including those omitted from its value. Visit
	// declarations in cascade order so an equal-specificity declaration replaces an earlier one.
	for ( const auto* property : stylesheetProperties ) {
		const auto id = static_cast<size_t>( property->getPropertyId() );
		if ( id == firstId ) {
			for ( auto& winner : winners ) {
				if ( !winner || property->getSpecificity() >= winner->getSpecificity() )
					winner = property;
			}
		} else if ( id > firstId && id <= lastId ) {
			auto& winner = winners[id - firstId];
			if ( !winner || property->getSpecificity() >= winner->getSpecificity() )
				winner = property;
		}
	}

	const auto* shorthand = winners.front();
	const auto* names = winners[static_cast<size_t>( PropertyId::AnimationName ) - firstId];
	if ( names == shorthand )
		names = nullptr;

	SmallVector<AnimationDefinition, 4> definitions;
	if ( shorthand ) {
		for ( size_t i = 0; i < shorthand->getPropertyIndexCount(); ++i ) {
			auto parts = DeclarationParser::splitWhitespaceTokens<8>(
				shorthand->getPropertyIndex( i ).getValue() );
			auto& definition = definitions.emplace_back();
			bool durationSet = false;
			std::string_view name;

			for ( std::string_view part : parts ) {
				const auto hash = DeclarationParser::lowerHash( part );
				if ( isDirectionStringView( part ) ) {
					definition.setDirection( directionFromStringView( part ) );
				} else if ( isAnimationFillModeStringView( part ) ) {
					definition.setFillMode( fillModeFromStringView( part ) );
				} else if ( hash == String::hash( "infinite" ) ) {
					definition.setIterations( -1 );
				} else if ( hash == String::hash( "paused" ) ) {
					definition.setPaused( true );
				} else if ( hash == String::hash( "running" ) ) {
					definition.setPaused( false );
				} else if ( TimingFunction tf = TimingFunction::parse( part );
							Ease::Interpolation::None != tf.interpolation ) {
					definition.setTimingFunction( tf.interpolation );
					definition.setTimingFunctionParameters( tf.parameters );
				} else if ( isTime( part ) ) {
					if ( durationSet ) {
						definition.setDelay( DeclarationParser::parseTime( part ) );
					} else {
						definition.setDuration( DeclarationParser::parseTime( part ) );
						durationSet = true;
					}
				} else if ( int iterations = 1; String::fromString( iterations, part ) ) {
					definition.setIterations( iterations );
				} else {
					name = part;
				}
			}
			definition.setNameView( names ? std::string_view{} : name );
		}
	}

	if ( names ) {
		const size_t nameCount = names->getPropertyIndexCount();
		const size_t shorthandCount = definitions.size();
		// The winning name list sets the number of animations. Repeat the shorthand's
		// other values if there are more names, and discard excess values if there are fewer.
		if ( shorthandCount != 0 && nameCount > shorthandCount ) {
			definitions.reserve( nameCount );
			for ( size_t i = shorthandCount; i < nameCount; ++i )
				definitions.push_back( definitions[i % shorthandCount] );
		} else {
			definitions.resize( nameCount );
		}
		for ( size_t i = 0; i < nameCount; ++i )
			definitions[i].setNameView( names->getPropertyIndex( i ).getValue() );
	}

	SmallVector<Time, 4> durations;
	SmallVector<Time, 4> delays;
	SmallVector<Int32, 4> iterations;
	SmallVector<TimingFunction, 4> timingFunctions;
	SmallVector<AnimationDirection, 4> directions;
	SmallVector<AnimationFillMode, 4> fillModes;
	SmallVector<Uint8, 4> pausedStates;

	for ( const auto* property : winners ) {
		if ( !property || property == shorthand || property == names )
			continue;

		const auto id = property->getPropertyId();
		for ( size_t i = 0; i < property->getPropertyIndexCount(); ++i ) {
			const auto value = String::trim(
				std::string_view{ property->getPropertyIndex( i ).getValue() }, " \t\n\r\f\v" );
			switch ( id ) {
				case PropertyId::AnimationDelay:
					delays.emplace_back( DeclarationParser::parseTime( value ) );
					break;
				case PropertyId::AnimationDuration:
					durations.emplace_back( DeclarationParser::parseTime( value ) );
					break;
				case PropertyId::AnimationFillMode:
					fillModes.emplace_back( fillModeFromStringView( value ) );
					break;
				case PropertyId::AnimationPlayState:
					pausedStates.emplace_back( DeclarationParser::lowerHash( value ) ==
											   String::hash( "paused" ) );
					break;
				case PropertyId::AnimationDirection:
					directions.emplace_back( directionFromStringView( value ) );
					break;
				case PropertyId::AnimationIterationCount: {
					int count;
					if ( DeclarationParser::lowerHash( value ) == String::hash( "infinite" ) ) {
						iterations.emplace_back( -1 );
					} else if ( String::fromString( count, value ) && count >= -1 ) {
						iterations.emplace_back( count );
					}
					break;
				}
				case PropertyId::AnimationTimingFunction:
					timingFunctions.emplace_back( TimingFunction::parse( value ) );
					break;
				default:
					break;
			}
		}
	}

	AnimationsMap animations;
	for ( size_t i = 0; i < definitions.size(); ++i ) {
		auto& definition = definitions[i];
		if ( definition.getName().empty() ||
			 DeclarationParser::lowerHash( definition.getName() ) == String::hash( "none" ) )
			continue;
		if ( !delays.empty() )
			definition.setDelay( delays[i % delays.size()] );
		if ( !durations.empty() )
			definition.setDuration( durations[i % durations.size()] );
		if ( !fillModes.empty() )
			definition.setFillMode( fillModes[i % fillModes.size()] );
		if ( !directions.empty() )
			definition.setDirection( directions[i % directions.size()] );
		if ( !pausedStates.empty() )
			definition.setPaused( pausedStates[i % pausedStates.size()] );
		if ( !iterations.empty() )
			definition.setIterations( iterations[i % iterations.size()] );
		if ( !timingFunctions.empty() ) {
			const auto& timing = timingFunctions[i % timingFunctions.size()];
			definition.setTimingFunction( timing.interpolation );
			definition.setTimingFunctionParameters( timing.parameters );
		}
		animations.insert_or_assign( definition.getName(), std::move( definition ) );
	}

	return animations;
}

bool AnimationDefinition::isDirectionString( const std::string str ) {
	return isDirectionStringView( str );
}

bool AnimationDefinition::isDirectionStringView( std::string_view str ) {
	String::HashType id = DeclarationParser::lowerHash( str );
	return id == AlternateReverse || id == Alternate || id == Reverse || id == Normal;
}

AnimationDefinition::AnimationDirection
AnimationDefinition::directionFromString( std::string str ) {
	return directionFromStringView( str );
}

AnimationDefinition::AnimationDirection
AnimationDefinition::directionFromStringView( std::string_view str ) {
	str = String::trim( str, " \t\n\r\f\v" );
	switch ( DeclarationParser::lowerHash( str ) ) {
		case AlternateReverse:
			return AlternateReverse;
		case Alternate:
			return Alternate;
		case Reverse:
			return Reverse;
		case Normal:
		default:
			return Normal;
	}
}

bool AnimationDefinition::isAnimationFillModeString( const std::string& str ) {
	return isAnimationFillModeStringView( str );
}

bool AnimationDefinition::isAnimationFillModeStringView( std::string_view str ) {
	Uint32 id = DeclarationParser::lowerHash( str );
	return id == None || id == Forwards || id == Backwards || id == Both;
}

AnimationDefinition::AnimationFillMode AnimationDefinition::fillModeFromString( std::string str ) {
	return fillModeFromStringView( str );
}

AnimationDefinition::AnimationFillMode
AnimationDefinition::fillModeFromStringView( std::string_view str ) {
	str = String::trim( str, " \t\n\r\f\v" );
	switch ( DeclarationParser::lowerHash( str ) ) {
		case None:
			return None;
		case Forwards:
			return Forwards;
		case Backwards:
			return Backwards;
		case Both:
		default:
			return Both;
	}
}

AnimationDefinition::AnimationDefinition() {}

const AnimationDefinition::AnimationDirection& AnimationDefinition::getDirection() const {
	return mDirection;
}

const bool& AnimationDefinition::isPaused() const {
	return mPaused;
}

const Int32& AnimationDefinition::getIterations() const {
	return mIterations;
}

const std::string& AnimationDefinition::getName() const {
	return mName;
}

const Time& AnimationDefinition::getDelay() const {
	return mDelay;
}

const Time& AnimationDefinition::getDuration() const {
	return mDuration;
}

const Ease::Interpolation& AnimationDefinition::getTimingFunction() const {
	return mTimingFunction;
}

void AnimationDefinition::setName( const std::string& value ) {
	setNameView( value );
}

void AnimationDefinition::setNameView( std::string_view value ) {
	mName.assign( value );
	mId = String::hash( mName );
}

void AnimationDefinition::setFillMode( const AnimationFillMode& value ) {
	mFillMode = value;
}

void AnimationDefinition::setPaused( bool value ) {
	mPaused = value;
}

const String::HashType& AnimationDefinition::getId() const {
	return mId;
}

const std::vector<double>& AnimationDefinition::getTimingFunctionParameters() const {
	if ( !mTimingFunctionParametersVectorValid ) {
		mTimingFunctionParametersVector.assign( mTimingFunctionParameters.begin(),
												mTimingFunctionParameters.end() );
		mTimingFunctionParametersVectorValid = true;
	}
	return mTimingFunctionParametersVector;
}

const TimingFunction::Parameters& AnimationDefinition::getTimingFunctionParametersInline() const {
	return mTimingFunctionParameters;
}

void AnimationDefinition::setTimingFunctionParameters(
	const std::vector<double>& timingFunctionParameters ) {
	mTimingFunctionParameters.assign( timingFunctionParameters.begin(),
									  timingFunctionParameters.end() );
	mTimingFunctionParametersVectorValid = false;
}

void AnimationDefinition::setTimingFunctionParameters(
	const TimingFunction::Parameters& timingFunctionParameters ) {
	mTimingFunctionParameters = timingFunctionParameters;
	mTimingFunctionParametersVectorValid = false;
}

const AnimationDefinition::AnimationFillMode& AnimationDefinition::getFillMode() const {
	return mFillMode;
}

void AnimationDefinition::setDirection( const AnimationDirection& value ) {
	mDirection = value;
}

void AnimationDefinition::setTimingFunction( const Ease::Interpolation& value ) {
	mTimingFunction = value;
}

void AnimationDefinition::setIterations( const Int32& value ) {
	mIterations = value;
}

void AnimationDefinition::setDuration( const Time& value ) {
	mDuration = value;
}

void AnimationDefinition::setDelay( const Time& value ) {
	mDelay = value;
}

}}} // namespace EE::UI::CSS
