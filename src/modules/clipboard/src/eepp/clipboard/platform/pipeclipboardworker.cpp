#include <eepp/config.hpp>

#if defined( EE_CLIPBOARD_X11 ) || defined( EE_CLIPBOARD_WAYLAND )

#include <eepp/clipboard/platform/pipeclipboardworker.hpp>

#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

namespace EE::System::Clipboard::Private {

int PipeClipboardWorker::open() {
	int ends[2];
	if ( pipe2( ends, O_CLOEXEC | O_NONBLOCK ) < 0 )
		return errno;
	mWakeRead = ends[0];
	mWakeWrite = ends[1];
	return 0;
}

void PipeClipboardWorker::close() {
	::close( std::exchange( mWakeRead, -1 ) );
	::close( std::exchange( mWakeWrite, -1 ) );
}

void PipeClipboardWorker::wake() {
	const char byte = 1;
	while ( ::write( mWakeWrite, &byte, 1 ) < 0 && errno == EINTR ) {
	}
}

void PipeClipboardWorker::clearWake() const {
	char bytes[64];
	while ( ::read( mWakeRead, bytes, sizeof( bytes ) ) < 0 && errno == EINTR ) {
	}
}

} // namespace EE::System::Clipboard::Private

#endif
