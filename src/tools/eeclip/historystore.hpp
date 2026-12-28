#ifndef EECLIP_HISTORYSTORE_HPP
#define EECLIP_HISTORYSTORE_HPP

#include "history.hpp"
#include <eepp/system/threadpool.hpp>
#include <map>

namespace EEClip {

/** Keeps the history in files only their owner can read: a list with the texts, and the data of
 * each image, style and list of files in a file named after its contents. Nothing is encrypted. */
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
	/** The names of the files of each content. */
	using Keys = std::map<HistoryContentPtr, std::vector<std::string>>;

	std::string mDirectory;
	std::string mFile;
	std::string mDataDirectory;
	Keys mSaved; // Used by the worker. Contents do not change, so they are written once.
	std::unique_ptr<EE::System::ThreadPool> mWorker;

	void run( Executor::Function function );

	void write( const std::vector<HistoryEntry>& entries );

	/** Deletes the data that no saved content uses. */
	void removeUnused() const;
};

} // namespace EEClip

#endif
