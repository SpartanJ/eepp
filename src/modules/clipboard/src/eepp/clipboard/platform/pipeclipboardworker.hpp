#ifndef EE_CLIPBOARD_PIPECLIPBOARDWORKER_HPP
#define EE_CLIPBOARD_PIPECLIPBOARDWORKER_HPP

#include <eepp/clipboard/platform/clipboardworker.hpp>

namespace EE::System::Clipboard::Private {

/** A worker that waits on file descriptors. */
class PipeClipboardWorker : public ClipboardWorker {
  protected:
	int open() override;

	void close() override;

	void wake() override;

	/** Readable after wake(), until clearWake(). */
	int wakeDescriptor() const { return mWakeRead; }

	void clearWake() const;

  private:
	int mWakeRead{ -1 };
	int mWakeWrite{ -1 };
};

} // namespace EE::System::Clipboard::Private

#endif
