#include <eepp/core/string.hpp>
#include <eepp/system/time.hpp>

namespace EE { namespace System {

const Time Time::Zero;

bool Time::isValid( const std::string& str ) {
	if ( String::endsWith( str, "s" ) || String::endsWith( str, "ms" ) ) {
		size_t to = str.find_last_of( "sm" );
		for ( size_t pos = 0; pos < to; pos++ ) {
			if ( !String::isNumber( str[pos], true ) ) {
				return false;
			}
		}
		return true;
	}

	return false;
}

Time Time::fromString( const std::string& str ) {
	// Parts as toString() writes them ("250ms", "1.5s", "2m", "1h 2m 3s"); a bare number is
	// seconds.
	auto timePart = String::split( str, " " );
	Time time = Time::Zero;
	for ( auto& part : timePart ) {
		String::trimInPlace( part );
		if ( part.empty() )
			continue;
		enum class Unit { Milliseconds, Seconds, Minutes, Hours } unit;
		size_t suffix = 0;
		if ( String::endsWith( part, "ms" ) ) {
			unit = Unit::Milliseconds;
			suffix = 2;
		} else if ( String::endsWith( part, "s" ) ) {
			unit = Unit::Seconds;
			suffix = 1;
		} else if ( String::endsWith( part, "m" ) ) {
			unit = Unit::Minutes;
			suffix = 1;
		} else if ( String::endsWith( part, "h" ) ) {
			unit = Unit::Hours;
			suffix = 1;
		} else if ( String::isNumber( part, true ) ) {
			unit = Unit::Seconds;
		} else {
			continue;
		}
		const std::string number = part.substr( 0, part.size() - suffix );
		for ( char c : number ) {
			if ( !String::isNumber( c, true ) )
				return Time::Zero;
		}
		double val;
		if ( !String::fromString( val, number ) )
			continue;
		switch ( unit ) {
			case Unit::Milliseconds:
				time += Milliseconds( val );
				break;
			case Unit::Seconds:
				time += Seconds( val );
				break;
			case Unit::Minutes:
				time += Minutes( val );
				break;
			case Unit::Hours:
				time += Minutes( val * 60 );
				break;
		}
	}
	return time;
}

std::string Time::toString() const {
	double totalSeconds = asSeconds();

	if ( totalSeconds < 1 ) {
		return String::fromFloat( asMilliseconds(), "ms" );
	} else if ( totalSeconds < 60 ) {
		return String::fromFloat( totalSeconds, "s" );
	}

	long minutesLeft = totalSeconds / 60;
	long secondsLeft = totalSeconds - minutesLeft * 60;

	if ( minutesLeft < 60 ) {
		if ( secondsLeft == 0 )
			return String::format( "%ldm", minutesLeft );
		return String::format( "%ldm %lds", minutesLeft, secondsLeft );
	} else {
		long hoursLeft = minutesLeft / 60;
		minutesLeft = minutesLeft - hoursLeft * 60;
		if ( secondsLeft == 0 )
			return String::format( "%ldh %ldm", hoursLeft, minutesLeft );
		return String::format( "%ldh %ldm %lds", hoursLeft, minutesLeft, secondsLeft );
	}
}

}} // namespace EE::System
