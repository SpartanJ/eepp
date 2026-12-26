#ifndef EE_SYSTEMAUDIO_PULSEBACKEND_HPP
#define EE_SYSTEMAUDIO_PULSEBACKEND_HPP

#include "../audiobackend.hpp"

namespace EE::SystemAudio::Private {

class PulseBackend final : public Backend {
  public:
	PulseBackend();
	~PulseBackend() override;

	void start( Mailbox&, Uint64 generation ) override;
	void stop() override;
	void submit( const Command& ) override;
	void cancel( RequestId ) override;
	void monitor( AudioObjectId, bool ) override;

  private:
	class Session;
	std::unique_ptr<Session> mSession;
};

} // namespace EE::SystemAudio::Private

#endif
