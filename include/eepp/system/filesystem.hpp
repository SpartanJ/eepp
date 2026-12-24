#ifndef EE_SYSTEM_FILESYSTEM_HPP
#define EE_SYSTEM_FILESYSTEM_HPP

#include <eepp/config.hpp>
#include <eepp/core/string.hpp>
#include <eepp/system/fileinfo.hpp>
#include <eepp/system/scopedbuffer.hpp>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace EE { namespace System {

class EE_API FileSystem {
  public:
	/** @return The default slash path code of the current OS */
	static std::string getOSSlash();

	/** @return True if the file exists ( false if is a directory, to know if directory exists use
	 * isDirectory ) */
	static bool fileExists( const std::string& Filepath );

	/** Copy a file to memory
	 * @param path The file path
	 * @param data The vector to allocate the file in memory
	 * @return True if returned the file to the vector.
	 */
	static bool fileGet( const std::string& path, std::vector<Uint8>& data );

	/** Copy a file to memory
	 * @param path The file path
	 * @param data A ScopedBuffer to allocate the data to memory
	 * @return True if returned the file to the ScopedBuffer
	 */
	static bool fileGet( const std::string& path, ScopedBuffer& data );

	/** Copy a file to memory
	 * @param path The file path
	 * @param data The string to allocate the file in memory
	 * @return True if returned the file to the vector.
	 */
	static bool fileGet( const std::string& path, std::string& data );

	/** Read at most maxSize bytes from a private regular file. Validates the handle that is
	 * read, rejects links and shared permissions, and leaves data untouched on failure.
	 */
	static bool fileGetPrivate( const std::string& path, std::string& data, size_t maxSize );

	/** Check private file permissions and the containing directory. A missing file can be
	 * accepted for callers intending to create it.
	 */
	static bool isPrivateFile( const std::string& path, bool allowMissing = false );

	/** Copy a file or a directory (recursively) to location.
	 * @param src Source file / directory Path
	 * @param dst Destination file path
	 * @return If success.
	 */
	static bool fileCopy( const std::string& src, const std::string& dst );

	/** @return The file extension
	 * @param filepath The file path or name
	 * @param lowerExt Lowercase the extension obtained? ( true by default )
	 */
	static std::string fileExtension( const std::string& filepath, const bool& lowerExt = true );

	/** Splits a file name into its base and its extension, the dot included ("a.tar.gz" ->
	 * "a.tar", ".gz"). A name whose only dot is the first character (".bashrc") has no extension.
	 */
	static std::pair<std::string, std::string> fileNameSplitExtension( const std::string& name );

	/** @return The file name of a file path */
	static std::string fileNameFromPath( const std::string& filepath );

	/** @return Removes the file name from a path, and return the path. */
	static std::string fileRemoveFileName( const std::string& filepath );

	/** @return Removes the extension of a filepath */
	static std::string fileRemoveExtension( const std::string& filepath );

	/** Removes the process path to a file path */
	static void filePathRemoveProcessPath( std::string& path );

	/** Removes a base path from a file path */
	static void filePathRemoveBasePath( const std::string& basePath, std::string& path );

	/** Write a file in binary mode and close it. */
	static bool fileWrite( const std::string& filepath, const Uint8* data, const Uint32& dataSize );

	/** Write a file in binary mode and close it. */
	static bool fileWrite( const std::string& filepath, const std::vector<Uint8>& data );

	/** Write a file in binary mode and close it. */
	static bool fileWrite( const std::string& filepath, std::string_view data );

	/** Atomically replace a local file through an exclusively created sibling. Readers see the
	 * old or complete new file. New POSIX files are owner-only; existing POSIX permissions are
	 * retained. sync flushes file contents before rename; directory-entry durability after power
	 * loss is not guaranteed. */
	static bool fileWriteAtomic( const std::string& filepath, std::string_view data,
								 bool sync = false );

	/** As above, with owner-only access for the new file on POSIX and Windows. */
	static bool fileWriteAtomicPrivate( const std::string& filepath, std::string_view data );

	/** Create an exclusive, owner-only directory in the user's temporary directory. Returns its
	 * path, or empty on failure. The caller owns removal. Prefix must be a single path component.
	 */
	static std::string createTempDirectory( std::string_view prefix = "eepp-" );

	/** Deletes a file from the file system. */
	static bool fileRemove( const std::string& filepath );

	/** Recursively deletes a directory and all of its contents.
	 * @return True if the directory was removed or did not exist, false on error.
	 */
	static bool dirRemoveAll( const std::string& path );

	/** Moves a file or folder to the destination path
	 * @param fromPath The path of the file or folder to move
	 * @param toPath The folder / directory destination path
	 */
	static bool fileMove( const std::string& fromPath, const std::string& toPath );

	/** Hides the file in the file system */
	static bool fileHide( const std::string& filepath );

	/** @return The modification date of the file */
	static Uint32 fileGetModificationDate( const std::string& filepath );

	/** @return The number of lines in a file.
	 * @param path The file path.
	 * @param isBinary If provided, it will be set to true if the file is binary.
	 */
	static size_t fileCountLines( const std::string& path, bool* isBinary = nullptr );

	/** @return If a file path is writeable */
	static bool fileCanWrite( const std::string& filepath );

	/** @return If the file is hidden (hidden attribute in Windows, files starting with '.' in other
	 * systems */
	static bool fileIsHidden( const std::string& filepath );

	/** If the directory path not end with a slash, it will add it. */
	static void dirAddSlashAtEnd( std::string& path );

	/** If the directory path ends with a slash, it will remove it. */
	static void dirRemoveSlashAtEnd( std::string& dir );

	/** Move up from directory tree */
	static std::string removeLastFolderFromPath( std::string path );

	/** @return The files and sub directories contained by a directory */
	static std::vector<std::string> filesGetInPath( const std::string& path,
													const bool& sortByName = false,
													const bool& foldersFirst = false,
													const bool& ignoreHidden = false,
													const std::function<bool()> shouldAbort = {} );

	/** @return The files and sub directories contained by a directory */
	static std::vector<String> filesGetInPath( const String& path, const bool& sortByName = false,
											   const bool& foldersFirst = false,
											   const bool& ignoreHidden = false,
											   const std::function<bool()> shouldAbort = {} );

	/** @return The file info of the files and sub directories contained in the directory path. */
	static std::vector<FileInfo> filesInfoGetInPath( std::string path, bool linkInfo = false,
													 const bool& sortByName = false,
													 const bool& foldersFirst = false,
													 const bool& ignoreHidden = false,
													 const std::function<bool()> shouldAbort = {} );

	/** @return The size of a file */
	static Uint64 fileSize( const std::string& Filepath );

	/** @return If directory exists, and is a directory */
	static bool isDirectory( const std::string& path );

	/** @return If directory exists, and is a directory */
	static bool isDirectory( const String& path );

	/** Creates a new directory */
	static bool makeDir( const std::string& path, bool recursive = false,
						 const Uint16& mode = 0770 );

	/** @return The absolute path of a relative path, or the path itself on failure.
	 * @param resolveSymlinks Also resolve symbolic links and junctions on Windows. POSIX
	 * always resolves them. */
	static std::string getRealPath( const std::string& path, bool resolveSymlinks = false );

	/** Returns the absolute path with symbolic links and junctions resolved, or empty on failure.
	 */
	static std::string getCanonicalPath( const std::string& path );

	/** Convert a size represented in bytes, to a string converted in byes/kb/mb/tb.
	 * For example 10485760 -> "10 MiB"
	 * @param fixedDecimals Keep the decimals of whole numbers ("10.00 MiB"), so the text of a size
	 * that changes does not keep changing its width. Sizes in bytes never have decimals.
	 */
	static std::string sizeToString( const Int64& Size, bool fixedDecimals = false );

	/** Change the process current working directory */
	static bool changeWorkingDirectory( const std::string& path );

	/** Gets the current working directory */
	static std::string getCurrentWorkingDirectory();

	/** Removes the current working directory from a path */
	static void filePathRemoveCurrentWorkingDirectory( std::string& path );

	/** @return Returns free disk space for a given path in bytes */
	static Int64 getDiskFreeSpace( const std::string& path );

	/** Creates a file name available for the directory path.
	 * For file name "file-name-" will search the first available name
	 * in the file system starting from file-name-1, file-name-2, and so on.
	 * @return The file name found, otherwise empty string if error.
	 */
	static std::string fileGetNumberedFileNameFromPath( std::string directoryPath,
														const std::string& fileName,
														const std::string& separator = ".",
														const std::string& fileExtension = "" );

	/** @returns True if the path provided is relative. */
	static bool isRelativePath( const std::string& path );

	/** True for local paths independent of the working directory or current drive. */
	static bool isAbsoluteLocalPath( std::string_view path );

	/** Opens a file path with a path and mode encoded in UTF-8 */
	static FILE* fopenUtf8( const char* path, const char* mode );

	/** Opens a file path with a path and mode encoded in UTF-8 */
	static FILE* fopenUtf8( const std::string& path, const std::string& mode );

	/** Expands tildes (~) in paths */
	static std::string expandTilde( const std::string& path );
};

}} // namespace EE::System

#endif
