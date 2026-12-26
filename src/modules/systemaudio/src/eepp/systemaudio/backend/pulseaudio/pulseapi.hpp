#ifndef EE_SYSTEMAUDIO_PULSEAPI_HPP
#define EE_SYSTEMAUDIO_PULSEAPI_HPP

#include <pulse/error.h>
#include <pulse/introspect.h>
#include <pulse/rtclock.h>
#include <pulse/stream.h>
#include <pulse/subscribe.h>
#include <pulse/thread-mainloop.h>
#include <string>

#define EE_PULSE_CORE( X )                   \
	X( threaded_mainloop_new )               \
	X( threaded_mainloop_free )              \
	X( threaded_mainloop_start )             \
	X( threaded_mainloop_stop )              \
	X( threaded_mainloop_lock )              \
	X( threaded_mainloop_unlock )            \
	X( threaded_mainloop_get_api )           \
	X( context_new )                         \
	X( context_unref )                       \
	X( context_disconnect )                  \
	X( context_connect )                     \
	X( context_get_state )                   \
	X( context_get_index )                   \
	X( context_set_state_callback )          \
	X( context_errno )                       \
	X( strerror )                            \
	X( operation_cancel )                    \
	X( operation_unref )                     \
	X( context_subscribe )                   \
	X( context_set_subscribe_callback )      \
	X( context_get_server_info )             \
	X( context_get_card_info_list )          \
	X( context_get_card_info_by_index )      \
	X( context_get_sink_info_list )          \
	X( context_get_sink_info_by_index )      \
	X( context_get_source_info_list )        \
	X( context_get_source_info_by_index )    \
	X( context_get_sink_input_info_list )    \
	X( context_get_sink_input_info )         \
	X( context_get_source_output_info_list ) \
	X( context_get_source_output_info )      \
	X( context_set_default_sink )            \
	X( context_set_default_source )          \
	X( context_set_sink_volume_by_index )    \
	X( context_set_source_volume_by_index )  \
	X( context_set_sink_mute_by_index )      \
	X( context_set_source_mute_by_index )    \
	X( context_set_sink_input_volume )       \
	X( context_set_sink_input_mute )         \
	X( context_move_sink_input_by_index )    \
	X( context_move_source_output_by_index ) \
	X( context_set_sink_port_by_index )      \
	X( context_set_source_port_by_index )    \
	X( context_set_card_profile_by_index )   \
	X( proplist_gets )                       \
	X( cvolume_valid )                       \
	X( cvolume_scale )                       \
	X( cvolume_max )                         \
	X( cvolume_get_balance )                 \
	X( cvolume_set_balance )                 \
	X( channel_map_valid )                   \
	X( channel_map_can_balance )             \
	X( channel_position_to_string )          \
	X( rtclock_now )                         \
	X( context_rttime_new )                  \
	X( context_rttime_restart )

#define EE_PULSE_OPTIONAL( X )            \
	X( context_set_source_output_volume ) \
	X( context_set_source_output_mute )   \
	X( stream_set_monitor_stream )

#define EE_PULSE_METERS( X )       \
	X( stream_new )                \
	X( stream_unref )              \
	X( stream_disconnect )         \
	X( stream_get_state )          \
	X( stream_set_state_callback ) \
	X( stream_set_read_callback )  \
	X( stream_connect_record )     \
	X( stream_peek )               \
	X( stream_drop )

namespace EE::SystemAudio::Private {

class PulseApi {
  public:
	PulseApi() = default;
	PulseApi( const PulseApi& ) = delete;
	PulseApi& operator=( const PulseApi& ) = delete;
	~PulseApi();
	std::string load();
	bool canMeter{};

#define EE_PULSE_MEMBER( name ) decltype( &pa_##name ) name{};
	EE_PULSE_CORE( EE_PULSE_MEMBER )
	EE_PULSE_OPTIONAL( EE_PULSE_MEMBER )
	EE_PULSE_METERS( EE_PULSE_MEMBER )
#undef EE_PULSE_MEMBER

  private:
	void* mLibrary{};
};

} // namespace EE::SystemAudio::Private

#endif
