#ifndef EECLIP_HISTORYSTORE_HPP
#define EECLIP_HISTORYSTORE_HPP

#include "history.hpp"
#include <eepp/system/threadpool.hpp>

namespace EEClip {

/** Keeps the history in a file only its owner can read. The text is not encrypted. */
class HistoryStore {
  public:
	/** Without a directory nothing is loaded or saved. */
	explicit HistoryStore( std::string directory );

	bool available() const { return !mFile.empty(); }

	/** Reads the saved history. A file that cannot be used is kept aside instead of being
	 * overwritten by the next save. */
	std::vector<HistoryEntry> load();

	/** Writes the entries on the worker. Operations complete in order, and the destructor waits for
	 * them. */
	void save( std::vector<HistoryEntry> entries );

	/** Deletes the saved history on the worker. */
	void erase();

  private:
	std::string mDirectory;
	std::string mFile;
	std::unique_ptr<EE::System::ThreadPool> mWorker;

	void run( Executor::Function function );
};

} // namespace EEClip

#endif
