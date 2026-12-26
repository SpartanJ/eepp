#ifndef EE_SYSTEMAUDIO_AUDIOBACKEND_HPP
#define EE_SYSTEMAUDIO_AUDIOBACKEND_HPP

#include <atomic>
#include <eepp/systemaudio/audiomanager.hpp>
#include <map>
#include <mutex>
#include <variant>

namespace EE::SystemAudio::Private {

class Identity {
  public:
	static AudioObjectId allocate() {
		static std::atomic<Uint64> next{ 1 };
		AudioObjectId id;
		id.mValue = next.fetch_add( 1, std::memory_order_relaxed );
		return id;
	}
};

enum class Kind : Uint8 { Card, Output, Input, Playback, Recording, Server };
/** A relationship may arrive before the corresponding object. A numeric key is private to
 * one backend generation. Objects published to consumers always use incarnated IDs. */
struct ObjectKey {
	Uint32 index{};
	Kind kind{};
	auto operator<=>( const ObjectKey& ) const = default;
};

struct ObservedCard {
	ObjectKey key;
	AudioCard value;
};
struct ObservedEndpoint {
	ObjectKey key;
	AudioEndpoint value;
	std::optional<ObjectKey> card;
};
struct ObservedStream {
	ObjectKey key;
	AudioStream value;
	std::optional<ObjectKey> endpoint;
};
struct Server {
	std::string name, version, playback, capture;
};
struct State {
	Connection connection;
	std::string diagnostic;
	bool retry{};
};

using Observation = std::variant<State, ObservedCard, ObservedEndpoint, ObservedStream, ObjectKey,
								 Server, CommandResult>;

struct Command {
	enum class Type : Uint8 { Volume, Channels, Balance, Mute, Default, Move, Port, Profile };
	std::vector<float> channels;
	std::string choice;
	RequestId request{};
	Uint64 generation{};
	AudioObjectId target;
	AudioObjectId destination;
	float level{};
	Type type;
	bool muted{};
	bool currentDefault{};
};

/** Mailbox is bound to one attempt. stop() quiesces the backend before it can be reset.
 * On structural overflow the owner starts a new generation and resolves pending requests.
 * Sample storage is reserved by the owner per active meter and never grows on the worker. */
class Mailbox {
  public:
	explicit Mailbox( const std::function<void()>& wakeup ) : mWakeup( wakeup ) {}

	void push( Observation observation );
	void sample( AudioMeterSample sample );
	void track( AudioObjectId target, bool enabled );
	void discardSample( AudioObjectId target );
	bool drain( std::vector<Observation>& observations, std::vector<AudioMeterSample>& samples );
	void clear();
	void wake() const {
		if ( mWakeup )
			mWakeup();
	}

  private:
	struct SampleSlot {
		AudioMeterSample sample;
		bool dirty{};
	};
	const std::function<void()>& mWakeup;
	std::mutex mMutex;
	std::vector<Observation> mObservations;
	std::map<AudioObjectId, SampleSlot> mSamples;
	bool mOverflow{};
	bool mSignalled{};
};

class Backend {
  public:
	virtual ~Backend() = default;
	virtual void start( Mailbox& mailbox, Uint64 generation ) = 0;
	virtual void stop() = 0;
	virtual void submit( const Command& command ) = 0;
	virtual void cancel( RequestId request ) = 0;
	virtual void monitor( AudioObjectId target, bool enable ) = 0;
};

} // namespace EE::SystemAudio::Private

#endif
