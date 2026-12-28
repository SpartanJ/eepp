#ifndef EECLIP_HISTORYSTORE_HPP
#define EECLIP_HISTORYSTORE_HPP

#include "history.hpp"

#include <eepp/system/encryptionkey.hpp>
#include <eepp/system/threadpool.hpp>
#include <map>

namespace EEClip {

/** Keeps the history in files only their owner can read: a list with the texts, and the data of
 * each image, style and list of files in a file of its own. With a password, all of them are
 * encrypted.
 *
 * The operations complete in order on a worker, which also calls their callbacks. */
class HistoryStore {
  public:
	enum class Unlock : Uint8 { Done, WrongPassword, Unreadable };

	/** Without a directory nothing is loaded or saved. */
	explicit HistoryStore( std::string directory );

	bool available() const { return !mFile.empty(); }

	/** Whether there is a history without encryption. */
	bool hasPlain() const;

	/** Whether there is an encrypted history. Until it is unlocked or erased, nothing is saved. */
	bool hasEncrypted() const;

	/** Reads the history without encryption. A file that cannot be used is kept aside instead of
	 * being overwritten by the next save. */
	std::vector<HistoryEntry> load();

	/** Reads the encrypted history, and keeps its key to save it. */
	void unlock( std::string password,
				 std::function<void( Unlock, std::vector<HistoryEntry> )> done );

	/** Saves the entries encrypted with a new password, or without encryption if there is none, and
	 * deletes the previous files. After a failure, everything remains as it was. */
	void protect( std::optional<std::string> password, std::vector<HistoryEntry> entries,
				  std::function<void( bool )> done );

	/** Saves the entries, encrypted if the last saved ones were. */
	void save( std::vector<HistoryEntry> entries );

	/** Deletes the saved history, encrypted or not. */
	void erase();

	/** Waits for the operations and their callbacks. */
	void finish() { mWorker.reset(); }

  private:
	/** The names of the files of each content. */
	using Keys = std::map<HistoryContentPtr, std::vector<std::string>>;

	std::string mDirectory;
	std::string mFile;
	std::string mEncryptedFile;
	std::string mDataDirectory;
	// Used by the worker.
	Keys mSaved; // Contents do not change, so they are written once.
	std::optional<EE::System::EncryptionKey> mKey;
	std::unique_ptr<EE::System::ThreadPool> mWorker;

	void run( Executor::Function function );

	/** Whether the encrypted history is there but its key is not. */
	bool locked() const { return !mKey && hasEncrypted(); }

	std::optional<std::vector<HistoryEntry>> parse( std::string_view list,
													const EE::System::EncryptionKey* key ) const;

	bool write( const std::vector<HistoryEntry>& entries );

	/** Deletes the data that no saved content uses. */
	void removeUnused() const;
};

} // namespace EEClip

#endif
