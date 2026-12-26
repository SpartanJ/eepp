#ifndef EE_SYSTEMAUDIO_PULSECONVERSION_HPP
#define EE_SYSTEMAUDIO_PULSECONVERSION_HPP

#include "../audiobackend.hpp"
#include "pulseapi.hpp"

namespace EE::SystemAudio::Private {

struct PulseObject {
	std::string name;
	std::string monitor;
	std::optional<ObjectKey> route;
	pa_channel_map channels{};
	pa_cvolume volume{};
	AudioObjectId id;
	bool writableVolume{};
	bool writableMute{};
};

struct PulseObservation {
	PulseObject object;
	std::variant<ObservedCard, ObservedEndpoint, ObservedStream> value;
};

class PulseConversion {
  public:
	explicit PulseConversion( const PulseApi& api ) : mApi( api ) {}
	PulseObservation read( const pa_card_info& info ) const;
	PulseObservation read( const pa_sink_info& info ) const;
	PulseObservation read( const pa_source_info& info ) const;
	PulseObservation read( const pa_sink_input_info& info ) const;
	PulseObservation read( const pa_source_output_info& info ) const;
	bool writeVolume( const PulseObject& object, const Command& command, pa_cvolume& result ) const;

  private:
	const PulseApi& mApi;

	AudioControl control( PulseObject& native, const pa_channel_map&, const pa_cvolume&,
						  bool readable, bool writable, bool muted, bool writableMute ) const;
	AudioMetadata metadata( const pa_proplist* ) const;
};

} // namespace EE::SystemAudio::Private

#endif
