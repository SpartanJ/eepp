#include "pulseconversion.hpp"
#include <algorithm>
#include <cmath>

namespace EE::SystemAudio::Private {

namespace {

const char* safe( const char* text ) {
	return text ? text : "";
}

const char* property( const PulseApi& api, const pa_proplist* properties, const char* key ) {
	return properties ? safe( api.proplist_gets( properties, key ) ) : "";
}

std::optional<ObjectKey> key( Kind kind, Uint32 index ) {
	return index == PA_INVALID_INDEX ? std::nullopt : std::optional<ObjectKey>( { index, kind } );
}

Availability availability( int value ) {
	switch ( value ) {
		case PA_PORT_AVAILABLE_YES:
			return Availability::Available;
		case PA_PORT_AVAILABLE_NO:
			return Availability::Unavailable;
		default:
			return Availability::Unknown;
	}
}

template <typename Info> void ports( AudioEndpoint& value, const Info& info ) {
	if ( info.active_port )
		value.activePort = safe( info.active_port->name );
	value.ports.reserve( info.n_ports );
	for ( Uint32 i = 0; i < info.n_ports; ++i ) {
		const auto& port = *info.ports[i];
		value.ports.push_back( { safe( port.name ), safe( port.description ), port.priority,
								 availability( port.available ) } );
	}
}

template <typename Info>
void endpointName( AudioEndpoint& value, const Info& info, const PulseApi& api ) {
	value.name = safe( info.name );
	value.description = safe( info.description );
	value.icon = property( api, info.proplist, PA_PROP_DEVICE_ICON_NAME );
	value.canSelectDefault = !value.name.empty();
}

} // namespace

AudioControl PulseConversion::control( PulseObject& object, const pa_channel_map& map,
									   const pa_cvolume& volume, bool readable, bool writable,
									   bool muted, bool writableMute ) const {
	AudioControl value;
	value.muted = muted;
	value.muteAccess = writableMute ? Access::Writable : Access::ReadOnly;
	object.writableMute = writableMute;
	if ( !readable || !mApi.cvolume_valid( &volume ) )
		return value;

	object.volume = volume;
	object.channels = map;
	object.writableVolume = writable;
	value.volume.access = writable ? Access::Writable : Access::ReadOnly;
	value.volume.level = float( mApi.cvolume_max( &volume ) ) / PA_VOLUME_NORM;
	value.volume.maximum = float( PA_VOLUME_MAX ) / PA_VOLUME_NORM;
	bool knownChannels = map.channels == volume.channels && mApi.channel_map_valid( &map );
	value.volume.channels.reserve( volume.channels );
	for ( unsigned i = 0; i < volume.channels; ++i ) {
		value.volume.channels.push_back(
			{ knownChannels ? safe( mApi.channel_position_to_string( map.map[i] ) ) : "",
			  float( volume.values[i] ) / PA_VOLUME_NORM } );
	}
	if ( knownChannels && mApi.channel_map_can_balance( &map ) )
		value.volume.balance = mApi.cvolume_get_balance( &volume, &map );
	return value;
}

AudioMetadata PulseConversion::metadata( const pa_proplist* list ) const {
	return { property( mApi, list, PA_PROP_APPLICATION_NAME ),
			 property( mApi, list, PA_PROP_APPLICATION_ID ),
			 property( mApi, list, PA_PROP_APPLICATION_ICON_NAME ),
			 property( mApi, list, PA_PROP_APPLICATION_PROCESS_ID ),
			 property( mApi, list, PA_PROP_APPLICATION_PROCESS_BINARY ),
			 property( mApi, list, PA_PROP_MEDIA_NAME ),
			 property( mApi, list, PA_PROP_MEDIA_ROLE ) };
}

PulseObservation PulseConversion::read( const pa_card_info& info ) const {
	ObservedCard observed{ { info.index, Kind::Card }, {} };
	auto& value = observed.value;
	value.name = safe( info.name );
	value.description = property( mApi, info.proplist, PA_PROP_DEVICE_DESCRIPTION );
	value.icon = property( mApi, info.proplist, PA_PROP_DEVICE_ICON_NAME );
	value.profiles.reserve( info.n_profiles );
	if ( info.profiles2 ) {
		for ( auto p = info.profiles2; *p; ++p )
			value.profiles.push_back(
				{ safe( ( *p )->name ), safe( ( *p )->description ), ( *p )->priority,
				  ( *p )->available ? Availability::Available : Availability::Unavailable } );
	} else if ( info.profiles ) {
		for ( Uint32 i = 0; i < info.n_profiles; ++i ) {
			const auto& profile = info.profiles[i];
			value.profiles.push_back( { safe( profile.name ), safe( profile.description ),
										profile.priority, Availability::Unknown } );
		}
	}
	if ( info.active_profile2 )
		value.activeProfile = safe( info.active_profile2->name );
	else if ( info.active_profile )
		value.activeProfile = safe( info.active_profile->name );
	return { {}, std::move( observed ) };
}

PulseObservation PulseConversion::read( const pa_sink_info& info ) const {
	PulseObject object;
	ObservedEndpoint observed{ { info.index, Kind::Output }, {}, key( Kind::Card, info.card ) };
	auto& value = observed.value;
	endpointName( value, info, mApi );
	ports( value, info );
	object.name = value.name;
	object.monitor = safe( info.monitor_source_name );
	value.control = control( object, info.channel_map, info.volume, true, true, info.mute, true );
	value.control.canMonitorPeak = mApi.canMeter && !object.monitor.empty();
	switch ( info.state ) {
		case PA_SINK_RUNNING:
			value.activity = Activity::Running;
			break;
		case PA_SINK_IDLE:
			value.activity = Activity::Idle;
			break;
		case PA_SINK_SUSPENDED:
			value.activity = Activity::Suspended;
			break;
		default:
			break;
	}
	return { std::move( object ), std::move( observed ) };
}

PulseObservation PulseConversion::read( const pa_source_info& info ) const {
	PulseObject object;
	ObservedEndpoint observed{ { info.index, Kind::Input }, {}, key( Kind::Card, info.card ) };
	auto& value = observed.value;
	endpointName( value, info, mApi );
	ports( value, info );
	object.name = value.name;
	object.monitor = value.name;
	value.direction = Direction::Capture;
	value.control = control( object, info.channel_map, info.volume, true, true, info.mute, true );
	value.control.canMonitorPeak = mApi.canMeter && !object.monitor.empty();
	value.monitor = info.monitor_of_sink != PA_INVALID_INDEX;
	switch ( info.state ) {
		case PA_SOURCE_RUNNING:
			value.activity = Activity::Running;
			break;
		case PA_SOURCE_IDLE:
			value.activity = Activity::Idle;
			break;
		case PA_SOURCE_SUSPENDED:
			value.activity = Activity::Suspended;
			break;
		default:
			break;
	}
	return { std::move( object ), std::move( observed ) };
}

PulseObservation PulseConversion::read( const pa_sink_input_info& info ) const {
	PulseObject object;
	object.route = key( Kind::Output, info.sink );
	ObservedStream observed{ { info.index, Kind::Playback }, {}, object.route };
	auto& value = observed.value;
	value.name = safe( info.name );
	value.metadata = metadata( info.proplist );
	value.control = control( object, info.channel_map, info.volume, info.has_volume,
							 info.volume_writable, info.mute, true );
	value.control.canMonitorPeak = mApi.canMeter && mApi.stream_set_monitor_stream;
	value.activity = info.corked ? Activity::Idle : Activity::Running;
	value.canMove = true;
	return { std::move( object ), std::move( observed ) };
}

PulseObservation PulseConversion::read( const pa_source_output_info& info ) const {
	PulseObject object;
	object.route = key( Kind::Input, info.source );
	ObservedStream observed{ { info.index, Kind::Recording }, {}, object.route };
	auto& value = observed.value;
	value.direction = Direction::Capture;
	value.name = safe( info.name );
	value.metadata = metadata( info.proplist );
	value.control = control( object, info.channel_map, info.volume, info.has_volume,
							 info.volume_writable && mApi.context_set_source_output_volume,
							 info.mute, mApi.context_set_source_output_mute != nullptr );
	value.activity = info.corked ? Activity::Idle : Activity::Running;
	value.canMove = true;
	return { std::move( object ), std::move( observed ) };
}

bool PulseConversion::writeVolume( const PulseObject& object, const Command& command,
								   pa_cvolume& result ) const {
	if ( !object.writableVolume )
		return false;
	result = object.volume;
	const auto native = []( float level ) {
		return static_cast<pa_volume_t>(
			std::clamp( std::llround( double( level ) * PA_VOLUME_NORM ), 0LL,
						static_cast<long long>( PA_VOLUME_MAX ) ) );
	};
	switch ( command.type ) {
		case Command::Type::Volume:
			return mApi.cvolume_scale( &result, native( command.level ) ) != nullptr;
		case Command::Type::Balance:
			return mApi.cvolume_set_balance( &result, &object.channels, command.level ) != nullptr;
		case Command::Type::Channels:
			if ( command.channels.size() != result.channels )
				return false;
			for ( unsigned i = 0; i < result.channels; ++i )
				result.values[i] = native( command.channels[i] );
			return true;
		default:
			return false;
	}
}

} // namespace EE::SystemAudio::Private
