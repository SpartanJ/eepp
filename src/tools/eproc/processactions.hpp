#ifndef EPROC_PROCESS_ACTIONS_HPP
#define EPROC_PROCESS_ACTIONS_HPP

#include <eepp/core/core.hpp>

namespace eproc {

/** Sends a process signal (e.g. SIGTERM 15, SIGKILL 9) to @p pid. Returns true on success. */
bool sendProcessSignal( EE::Int64 pid, int signal );

/** Sends SIGKILL to @p pid. Returns true on success. */
bool killProcess( EE::Int64 pid );

} // namespace eproc

#endif // EPROC_PROCESS_ACTIONS_HPP
